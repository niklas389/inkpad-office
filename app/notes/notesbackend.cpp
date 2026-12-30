#include "notesbackend.h"

#include <algorithm>
#include <functional>

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QUrl>
#include <QSettings>
#include <QtDebug>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include "inkbridge.h"
#include "inkcore/render.h"
#include <cstring>
#include <QDate>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonArray>

#include "inkcore/export.h"
#include "inkcore/storage.h"

using namespace inkcore;

static const char *kToolNames[] = {"ballpoint", "fineliner", "marker", "highlighter", "pencil", "calligraphy"};
static const float kBaseWidth[] = {3.5f, 3.0f, 10.0f, 28.0f, 4.0f, 10.0f};
static const float kSizeFactor[] = {0.6f, 1.0f, 1.8f};
static const float kSpacings[3] = {45, 60, 80};  // template line spacing: small, medium, large

static const double kVaultSpacings[3] = {0.75, 1, 1.33};  // of the FineNotes template's own spacing

NotesBackend::NotesBackend(QObject *parent)
    : QObject(parent), m_vault(QDir::cleanPath(qEnvironmentVariable("INKNOTES_VAULT", QStringLiteral("/mnt/ext1/Vault")))) {
    m_poll.setInterval(qEnvironmentVariableIntValue("INKNOTES_POLL_MS") > 0 ? qEnvironmentVariableIntValue("INKNOTES_POLL_MS") : 4000);
    connect(&m_poll, &QTimer::timeout, this, [this] { reloadVault(); });
    m_root = qEnvironmentVariable("INKNOTES_DIR", QStringLiteral("/mnt/ext1/Notes"));
    QDir().mkpath(m_root);
    loadSettings();
    refresh();
}

// Remembered between runs: tool, size per tool, last eraser, and the template
// last picked (used for new notebooks).
QString NotesBackend::settingsFile() const {
    if (qEnvironmentVariableIsSet("INKNOTES_SETTINGS")) return qEnvironmentVariable("INKNOTES_SETTINGS");
    return qEnvironmentVariable("INKNOTES_LOG_DIR", QStringLiteral("/mnt/ext1/inkpad-office")) + QStringLiteral("/notes.ini");
}

void NotesBackend::loadSettings() {
    QSettings st(settingsFile(), QSettings::IniFormat);
    const QString tool = st.value(QStringLiteral("pen/tool")).toString();
    for (int i = 0; i < kToolCount; i++)
        if (tool == QLatin1String(kToolNames[i])) m_tool = tool;
    for (int i = 0; i < kToolCount; i++) {
        const QString k = QStringLiteral("pen/size_") + QLatin1String(kToolNames[i]);
        if (st.contains(k)) m_sizes[QLatin1String(kToolNames[i])] = std::clamp(st.value(k).toInt(), 0, 2);
    }
    m_size = m_sizes.value(m_tool, 1);
    const QString er = st.value(QStringLiteral("pen/eraser")).toString();
    if (er == QLatin1String("erase") || er == QLatin1String("eraseArea")) m_lastEraser = er;
    Template t;
    const QString tn = st.value(QStringLiteral("template/name")).toString();
    if (template_from_name(tn.toStdString(), t)) m_newTemplate = tn;
    m_newSpacing = std::clamp(st.value(QStringLiteral("template/spacing"), 1).toInt(), 0, 2);
    m_vaultKind = st.value(QStringLiteral("template/vault_kind"), m_vaultKind).toString();
    m_vaultSpacing = std::clamp(st.value(QStringLiteral("template/vault_spacing"), 1).toInt(), 0, 2);
}

NotesBackend::~NotesBackend() = default;

void NotesBackend::saveSettings() const {
    QSettings st(settingsFile(), QSettings::IniFormat);
    st.setValue(QStringLiteral("pen/tool"), m_tool);
    for (auto it = m_sizes.constBegin(); it != m_sizes.constEnd(); ++it) st.setValue(QStringLiteral("pen/size_") + it.key(), it.value());
    st.setValue(QStringLiteral("pen/eraser"), m_lastEraser);
    st.setValue(QStringLiteral("template/name"), m_newTemplate);
    st.setValue(QStringLiteral("template/spacing"), m_newSpacing);
    st.setValue(QStringLiteral("template/vault_kind"), m_vaultKind);
    st.setValue(QStringLiteral("template/vault_spacing"), m_vaultSpacing);
}

void NotesBackend::setStatus(const QString &s) {
    m_status = s;
    emit statusChanged();
}

// Library: the folder tree under m_root. A directory with notebook.json is a
// notebook; any other directory is a folder (except Export/ at the top).
QString NotesBackend::currentDir() const {
    return m_dir.isEmpty() ? libraryRoot() : libraryRoot() + '/' + m_dir;
}

bool NotesBackend::isNotebookDir(const QString &path) {
    return QFile::exists(path + QStringLiteral("/notebook.json"));
}

void NotesBackend::refresh() {
    if (!m_dir.isEmpty() && !QFileInfo(currentDir()).isDir()) m_dir.clear();
    if (m_inVault) return refreshVault();
    QVariantList folders, list;
    QDir dir(currentDir());
    for (const QFileInfo &fi : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase)) {
        if (!isNotebookDir(fi.filePath())) {
            if (m_dir.isEmpty() && fi.fileName() == QLatin1String("Export")) continue;
            QVariantMap m;
            m[QStringLiteral("kind")] = QStringLiteral("folder");
            m[QStringLiteral("folder")] = fi.filePath();
            m[QStringLiteral("title")] = fi.fileName();
            m[QStringLiteral("count")] = (int)QDir(fi.filePath()).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size();
            folders.push_back(m);
            continue;
        }
        Notebook nb;
        std::string err;
        if (!load_notebook(fi.filePath().toStdString(), nb, &err)) {
            qWarning() << "skip" << fi.filePath() << QString::fromStdString(err);
            continue;
        }
        QVariantMap m;
        m[QStringLiteral("kind")] = QStringLiteral("notebook");
        m[QStringLiteral("folder")] = fi.filePath();
        m[QStringLiteral("title")] = QString::fromStdString(nb.title);
        m[QStringLiteral("pages")] = (int)nb.pages.size();
        m[QStringLiteral("modified")] = QDateTime::fromMSecsSinceEpoch(nb.modified_ms).toString(QStringLiteral("yyyy-MM-dd HH:mm"));
        m[QStringLiteral("modifiedMs")] = (qlonglong)nb.modified_ms;
        list.push_back(m);
    }
    std::sort(list.begin(), list.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap()[QStringLiteral("modifiedMs")].toLongLong() > b.toMap()[QStringLiteral("modifiedMs")].toLongLong();
    });
    m_list = folders + list;
    emit notebooksChanged();
}

void NotesBackend::openFolder(const QString &path) {
    const bool vault = path == m_vault.root() || path.startsWith(m_vault.root() + '/');
    const QString root = vault ? m_vault.root() : m_root;
    if (path != root && !path.startsWith(root + '/')) return;
    m_inVault = vault;
    m_dir = path == root ? QString() : path.mid(root.size() + 1);
    refresh();
}

void NotesBackend::upFolder() {
    if (m_dir.isEmpty()) {
        if (m_inVault) openFolder(m_root);
        return;
    }
    int i = m_dir.lastIndexOf('/');
    m_dir = i < 0 ? QString() : m_dir.left(i);
    refresh();
}

static QString cleanName(QString name, const QString &fallback) {
    name = name.trimmed();
    // also the characters Obsidian allows in no link
    name.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|#^\\[\\]\\x00-\\x1f]")), QStringLiteral("_"));
    if (name.isEmpty() || name.startsWith('.')) name = fallback;
    return name;
}

static QString uniquePath(const QString &parent, const QString &base) {
    QString path = parent + '/' + base;
    for (int i = 2; QFileInfo::exists(path); i++) path = parent + '/' + base + QStringLiteral(" (%1)").arg(i);
    return path;
}

void NotesBackend::createFolder(const QString &name) {
    QString path = uniquePath(currentDir(), cleanName(name, QStringLiteral("New folder")));
    if (!QDir().mkpath(path)) setStatus(QStringLiteral("Cannot create folder"));
    refresh();
}

void NotesBackend::renameItem(const QString &path, const QString &name) {
    if (!path.startsWith(m_root + '/')) return;
    if (isNotebookDir(path)) {
        // a notebook's name is its title; the directory keeps its name
        Notebook nb;
        std::string err;
        if (!load_notebook(path.toStdString(), nb, &err)) return;
        nb.title = cleanName(name, QString::fromStdString(nb.title)).toStdString();
        if (!save_notebook(nb, path.toStdString(), &err)) setStatus(QStringLiteral("Cannot rename: %1").arg(QString::fromStdString(err)));
    } else {
        QFileInfo fi(path);
        QString target = cleanName(name, fi.fileName());
        if (target != fi.fileName() && !QDir(fi.path()).rename(fi.fileName(), QFileInfo(uniquePath(fi.path(), target)).fileName()))
            setStatus(QStringLiteral("Cannot rename folder"));
    }
    refresh();
}

bool NotesBackend::deleteFolder(const QString &path) {
    if (!path.startsWith(m_root + '/') || isNotebookDir(path)) return false;
    // only empty folders: notebooks are never deleted as a side effect
    if (!QDir(path).isEmpty()) {
        setStatus(QStringLiteral("Folder is not empty"));
        return false;
    }
    bool ok = QDir().rmdir(path);
    refresh();
    return ok;
}

QVariantList NotesBackend::allFolders() const {
    // every folder (not notebook) under the root, depth first, for "Move to"
    QVariantList out;
    QVariantMap top;
    top[QStringLiteral("folder")] = m_root;
    top[QStringLiteral("title")] = QStringLiteral("Notebooks (top level)");
    top[QStringLiteral("depth")] = 0;
    out.push_back(top);
    std::function<void(const QString &, int)> walk = [&](const QString &dir, int depth) {
        for (const QFileInfo &fi : QDir(dir).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase)) {
            if (isNotebookDir(fi.filePath())) continue;
            if (dir == m_root && fi.fileName() == QLatin1String("Export")) continue;
            QVariantMap m;
            m[QStringLiteral("folder")] = fi.filePath();
            m[QStringLiteral("title")] = fi.fileName();
            m[QStringLiteral("depth")] = depth;
            out.push_back(m);
            walk(fi.filePath(), depth + 1);
        }
    };
    walk(m_root, 1);
    return out;
}

void NotesBackend::moveItem(const QString &path, const QString &targetDir) {
    if (!path.startsWith(m_root + '/')) return;
    if (targetDir != m_root && !targetDir.startsWith(m_root + '/')) return;
    if (targetDir == path || targetDir.startsWith(path + '/')) {
        setStatus(QStringLiteral("Cannot move a folder into itself"));
        return;
    }
    QFileInfo fi(path);
    if (fi.path() == targetDir) return;
    QString dest = uniquePath(targetDir, fi.fileName());
    if (!QDir().rename(path, dest)) setStatus(QStringLiteral("Cannot move"));
    refresh();
}

QString NotesBackend::folderFor(const QString &title) const {
    return uniquePath(currentDir(), cleanName(title, QStringLiteral("Notebook")));
}

void NotesBackend::createNotebook(const QString &title) {
    QString t = title.trimmed().isEmpty()
                    ? QStringLiteral("Notes %1").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm")))
                    : title.trimmed();
    if (m_inVault) {
        t = cleanName(t, QStringLiteral("Notebook"));
        QString file = currentDir() + '/' + t + QStringLiteral(".notebook.md");
        for (int i = 2; QFileInfo::exists(file); i++) file = currentDir() + '/' + t + QStringLiteral(" %1.notebook.md").arg(i);
        const QJsonObject r = fineNotes()->call("create", {{QStringLiteral("title"), Vault::titleOf(file)}, {QStringLiteral("iso"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                                           {QStringLiteral("kind"), m_vaultKind}, {QStringLiteral("spacing"), kVaultSpacings[m_vaultSpacing]}});
        if (r[QStringLiteral("text")].toString().isEmpty() || !VaultNotebook::writeFile(file, r[QStringLiteral("text")].toString().toUtf8())) {
            setStatus(QStringLiteral("Cannot create the notebook"));
            return;
        }
        emit vaultWritten();
        m_vault.forget();
        refresh();
        openNotebook(file);
        return;
    }
    Notebook nb = new_notebook(t.toStdString());
    Template tmpl = Template::Lined;
    template_from_name(m_newTemplate.toStdString(), tmpl);
    nb.pages[0].tmpl = tmpl;
    nb.pages[0].tmpl_spacing = kSpacings[std::clamp(m_newSpacing, 0, 2)];
    QString folder = folderFor(t);
    std::string err;
    if (!save_notebook(nb, folder.toStdString(), &err)) {
        setStatus(QStringLiteral("Cannot create notebook: %1").arg(QString::fromStdString(err)));
        return;
    }
    refresh();
    openNotebook(folder);
}

void NotesBackend::openSoon(const QString &folder) {
    if (m_opening) return;
    m_opening = true;
    setStatus(QStringLiteral("Opening ..."));
    QTimer::singleShot(120, this, [this, folder] {
        openNotebook(folder);
        m_opening = false;
    });
}

void NotesBackend::openNotebook(const QString &folder) {
    if (m_nb) closeNotebook();
    if (folder.startsWith(m_vault.root() + '/')) return openVaultNotebook(folder);
    auto nb = std::make_unique<Notebook>();
    std::string err;
    if (!load_notebook(folder.toStdString(), *nb, &err)) {
        setStatus(QStringLiteral("Cannot open: %1").arg(QString::fromStdString(err)));
        return;
    }
    m_folder = folder;
    m_nb = std::move(nb);
    m_ed = std::make_unique<Editor>(*m_nb);
    m_page = 0;
    m_sel = {};
    setStatus(QString());
    emit documentChanged();
    emit pageChanged();
    emit historyChanged();
    emit selectionChanged();
}

void NotesBackend::goHome() {
    QSettings st(settingsFile(), QSettings::IniFormat);
    st.setValue(QStringLiteral("state/last_notebook"), m_nb ? m_folder : QString());
    st.sync();
    if (m_nb) save();
    qInfo() << "home button";
    QCoreApplication::quit();  // the system shows the home screen when the app ends
}

QString NotesBackend::lastNotebook() const {
    QSettings st(settingsFile(), QSettings::IniFormat);
    const QString f = st.value(QStringLiteral("state/last_notebook")).toString();
    if (f.startsWith(m_vault.root() + '/') && QFile::exists(f)) return f;
    return !f.isEmpty() && QFile::exists(f + QStringLiteral("/notebook.json")) ? f : QString();
}

void NotesBackend::closeNotebook() {
    save();
    if (m_vn) {
        m_poll.stop();
        m_vn->finish();
        // the answers of the last saves are still in the event queue: ask directly
        if (m_vn->saveFailed()) {
            m_resave = true;
            save();
            m_vn->finish();
            if (m_vn->saveFailed()) setStatus(QStringLiteral("The last changes could not be saved"));
        }
        m_vn.reset();
        m_saving = 0;
        m_resave = false;
    }
    m_ed.reset();
    m_nb.reset();
    m_sel = {};
    // following a link puts its way back in place again
    while (!m_back.isEmpty() && m_back.back().docs >= m_docs.size()) m_back.pop_back();
    emit documentChanged();
    refresh();
}

void NotesBackend::deleteNotebook(const QString &folder) {
    if (!folder.startsWith(m_root + '/') || !isNotebookDir(folder)) return;
    QDir(folder).removeRecursively();
    refresh();
}

QString NotesBackend::exportPdfOf(const QString &folder) {
    Notebook nb;
    std::string err;
    if (m_vn && folder == m_folder) nb = *m_nb;
    else if (!load_notebook(folder.toStdString(), nb, &err)) return {};
    QString dir = m_root + QStringLiteral("/Export");
    QDir().mkpath(dir);
    QString name = (m_vn ? Vault::titleOf(folder) : QFileInfo(folder).fileName()) + QStringLiteral(".pdf");
    QFile f(dir + '/' + name);
    if (!f.open(QIODevice::WriteOnly)) {
        setStatus(QStringLiteral("Cannot write %1").arg(f.fileName()));
        return {};
    }
    bool hasBackground = m_vn && folder == m_folder;
    for (const Page &p : nb.pages) hasBackground |= !backgroundFile(p, folder).isEmpty();
    if (!hasBackground) {
        std::string pdf = export_pdf(nb);
        f.write(pdf.data(), (qint64)pdf.size());
        f.close();
    } else {
        // annotated PDF: each page as an image (PDF page + ink) at ~200 dpi
        f.close();
        QPdfWriter w(f.fileName());
        w.setResolution(200);
        w.setPageMargins(QMarginsF(0, 0, 0, 0));
        QPainter painter;
        for (size_t i = 0; i < nb.pages.size(); i++) {
            const Page &p = nb.pages[i];
            QSizeF pt = backgroundFile(p, folder).isEmpty() ? QSizeF(595, 595 * p.height / p.width)
                                                             : m_pdf.pageSize(backgroundFile(p, folder), p.bg_page);
            w.setPageSize(QPageSize(pt, QPageSize::Point));
            if (i == 0) painter.begin(&w);
            else w.newPage();
            const int width = (int)(pt.width() / 72.0 * 200);
            QImage img = renderPage(p, folder, width);
            painter.drawImage(QRectF(0, 0, w.width(), w.height()), img);
        }
        painter.end();
    }
    setStatus(QStringLiteral("Exported to Notes/Export/%1").arg(name));
    return f.fileName();
}

QString NotesBackend::exportPdf() {
    if (!m_nb) return {};
    save();
    return exportPdfOf(m_folder);
}

QString NotesBackend::title() const { return m_nb ? QString::fromStdString(m_nb->title) : QString(); }
int NotesBackend::pageCount() const { return m_nb ? (int)m_nb->pages.size() : 0; }
QString NotesBackend::templateName() const {
    if (m_vn) return m_vn->paperKind(m_nb->pages[m_page]);
    return m_nb ? QString::fromLatin1(template_name(m_nb->pages[m_page].tmpl)) : QString();
}
Page *NotesBackend::page() { return m_nb ? &m_nb->pages[m_page] : nullptr; }

Tool NotesBackend::toolEnum() const {
    for (int i = 0; i < kToolCount; i++)
        if (m_tool == QLatin1String(kToolNames[i])) return Tool(i);
    return Tool::Ballpoint;
}
float NotesBackend::strokeWidth() const { return kBaseWidth[(int)toolEnum()] * kSizeFactor[std::clamp(m_size, 0, 2)]; }

void NotesBackend::setTool(const QString &t) {
    m_tool = t;
    m_size = m_sizes.value(t, 1);
    m_mode = QStringLiteral("draw");
    clearSelection();
    saveSettings();
    emit toolChanged();
}
void NotesBackend::setMode(const QString &m) {
    qInfo() << "mode" << m;
    m_mode = m;
    if (m == QLatin1String("erase") || m == QLatin1String("eraseArea")) {
        m_lastEraser = m;
        saveSettings();
    }
    if (m != QLatin1String("lasso")) clearSelection();
    emit toolChanged();
}
void NotesBackend::setSizeIndex(int s) {
    m_size = std::clamp(s, 0, 2);
    m_sizes[m_tool] = m_size;
    saveSettings();
    emit toolChanged();
}

void NotesBackend::save() {
    if (!m_nb || !m_ed) return;
    if (m_vn) return saveVault();
    std::string err;
    bool ok = true;
    for (const Page &p : m_nb->pages)
        if (m_ed->dirty_pages().count(p.id)) ok = save_page(p, m_folder.toStdString(), &err) && ok;
    if (m_ed->manifest_dirty() || !m_ed->dirty_pages().empty())
        ok = save_manifest(*m_nb, m_folder.toStdString(), &err) && ok;
    if (ok) m_ed->mark_saved();
    else setStatus(QStringLiteral("Save failed: %1").arg(QString::fromStdString(err)));
    m_thumbRev++;
    emit thumbsChanged();
    // preview for the launcher's Notes widget: the page last worked on
    QImage thumb = renderPageImage((int)m_page, 300);
    if (!thumb.isNull()) thumb.save(m_folder + QStringLiteral("/thumb.png"));
}

void NotesBackend::edited(bool full) {
    save();
    if (full) emit contentChanged();
    emit historyChanged();
}

void NotesBackend::nextPage() {
    if (!m_nb) return;
    if (m_page + 1 < m_nb->pages.size()) {
        m_page++;
        clearSelection();
        emit pageChanged();
    }
}
void NotesBackend::prevPage() {
    if (m_nb && m_page > 0) {
        m_page--;
        clearSelection();
        emit pageChanged();
    }
}
void NotesBackend::addPage() {
    insertPageAfter((int)m_page);
}
void NotesBackend::insertPageAfter(int i) {
    if (!m_ed || i < 0 || i >= pageCount() || !canEditPages()) return;
    m_page = m_vn ? m_ed->insert_page((size_t)i, m_vn->pageAfter(*m_nb, (size_t)i))
                  : m_ed->add_page((size_t)i, m_nb->pages[(size_t)i].tmpl);
    clearSelection();
    save();
    emit pageChanged();
    emit historyChanged();
}
void NotesBackend::deletePage() {
    if (!m_ed || !canEditPages()) return;
    m_ed->delete_page(m_page);
    if (m_page >= m_nb->pages.size()) m_page = m_nb->pages.size() - 1;
    clearSelection();
    save();
    emit pageChanged();
    emit historyChanged();
}

int NotesBackend::templateSpacing() const {
    if (!m_nb) return 1;
    if (m_vn) {
        const double f = m_vn->paperSpacing(m_nb->pages[m_page]);
        return f < 0.88 ? 0 : f < 1.17 ? 1 : 2;
    }
    float sp = m_nb->pages[m_page].tmpl_spacing;
    return sp < 52 ? 0 : sp < 70 ? 1 : 2;
}

void NotesBackend::setTemplate(const QString &name, int spacingIndex) {
    if (!m_ed || !canEdit()) return;
    if (m_vn) {
        m_vaultKind = name;
        m_vaultSpacing = std::clamp(spacingIndex, 0, 2);
        saveSettings();
        m_ed->set_paper(m_page, m_vn->withTemplate(m_nb->pages[m_page], name, kVaultSpacings[m_vaultSpacing]));
        save();
        emit pageChanged();
        emit historyChanged();
        return;
    }
    Template t;
    if (!template_from_name(name.toStdString(), t)) return;
    m_ed->set_template(m_page, t, kSpacings[std::clamp(spacingIndex, 0, 2)]);
    m_newTemplate = name;  // new notebooks start with the last template picked
    m_newSpacing = std::clamp(spacingIndex, 0, 2);
    saveSettings();
    save();
    emit pageChanged();
    emit historyChanged();
}

void NotesBackend::cycleTemplate() {
    if (!m_ed) return;
    Template t = Template(((int)m_nb->pages[m_page].tmpl + 1) % kTemplateCount);
    m_ed->set_template(m_page, t, 0);
    save();
    emit pageChanged();
    emit historyChanged();
}

void NotesBackend::undo() {
    if (!m_ed || (m_vn && !m_vn->why().isEmpty()) || !m_ed->undo()) return;
    if (m_page >= m_nb->pages.size()) m_page = m_nb->pages.size() - 1;
    clearSelection();
    save();
    emit pageChanged();
    emit historyChanged();
}
void NotesBackend::redo() {
    if (!m_ed || (m_vn && !m_vn->why().isEmpty()) || !m_ed->redo()) return;
    if (m_page >= m_nb->pages.size()) m_page = m_nb->pages.size() - 1;
    clearSelection();
    save();
    emit pageChanged();
    emit historyChanged();
}

void NotesBackend::setSelection(const Selection &s) {
    m_sel = s;
    emit selectionChanged();
}
void NotesBackend::clearSelection() {
    if (m_sel.empty()) return;
    m_sel = {};
    emit selectionChanged();
}
void NotesBackend::deleteSelection() {
    if (!m_ed || m_sel.empty() || !canEdit()) return;
    m_ed->delete_selection(m_sel);
    m_sel = {};
    emit selectionChanged();
    edited();
}
void NotesBackend::copySelection() {
    if (!m_ed || m_sel.empty()) return;
    m_clip = m_ed->copy_selection(m_sel);
    m_clipPageId = m_nb->pages[m_page].id;
    m_clipFrom = m_folder;
    setStatus(QStringLiteral("%1 strokes copied").arg(m_clip.size()));
    emit selectionChanged();
}
void NotesBackend::cutSelection() {
    if (!m_ed || m_sel.empty()) return;
    copySelection();
    deleteSelection();
    setStatus(QStringLiteral("%1 strokes cut: go to a page and tap Paste").arg(m_clip.size()));
}
void NotesBackend::paste() {
    if (!m_ed || m_clip.empty() || !canEdit()) return;
    if (m_clipFrom != m_folder) {  // from another notebook: that one's marks mean nothing here
        for (StrokePtr &s : m_clip) {
            auto c = std::make_shared<Stroke>(*s);
            if (m_vn) VaultNotebook::adapt(*c);
            else {
                c->src = 0;
                c->cut = c->wide_pressure = false;
            }
            s = c;
        }
        m_clipFrom = m_folder;
    }
    // same page: offset so the copy is visible; another page: same position
    const bool samePage = m_nb->pages[m_page].id == m_clipPageId;
    const float off = samePage ? 40.0f : 0.0f;
    m_sel = m_ed->paste(m_page, layer(), m_clip, off, off);
    emit selectionChanged();
    edited();
}
// Moves/scales the selection; links whose area lies inside the selection go
// along (one undo step).
void NotesBackend::transformSelection(const Affine &m) {
    if (!m_ed || m_sel.empty() || !canEdit()) return;
    RectF b = m_ed->selection_bounds(m_sel);
    std::vector<Link> links = m_nb->pages[m_page].links;
    bool moved = false;
    for (Link &l : links) {
        if (l.rect.x0 < b.x0 - 2 || l.rect.y0 < b.y0 - 2 || l.rect.x1 > b.x1 + 2 || l.rect.y1 > b.y1 + 2) continue;
        float x0 = m.a * l.rect.x0 + m.c * l.rect.y0 + m.e, y0 = m.b * l.rect.x0 + m.d * l.rect.y0 + m.f;
        float x1 = m.a * l.rect.x1 + m.c * l.rect.y1 + m.e, y1 = m.b * l.rect.x1 + m.d * l.rect.y1 + m.f;
        l.rect = RectF{std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1)};
        moved = true;
    }
    m_ed->begin_group();
    m_ed->transform_selection(m_sel, m);
    if (moved) m_ed->set_links(m_page, std::move(links));
    m_ed->end_group();
    emit selectionChanged();
    if (moved) emit pageChanged();
    edited();
}

void NotesBackend::scaleSelection(double f) {
    if (!m_ed || m_sel.empty()) return;
    RectF b = m_ed->selection_bounds(m_sel);
    transformSelection(Affine::scale((float)f, (b.x0 + b.x1) / 2, (b.y0 + b.y1) / 2));
}
void NotesBackend::rotateSelection(double degrees) {
    if (!m_ed || m_sel.empty()) return;
    RectF b = m_ed->selection_bounds(m_sel);
    transformSelection(Affine::rotate((float)(degrees * M_PI / 180.0), (b.x0 + b.x1) / 2, (b.y0 + b.y1) / 2));
}

// ---- page overview

void NotesBackend::goToPage(int i) {
    if (!m_nb || i < 0 || i >= (int)m_nb->pages.size() || i == (int)m_page) return;
    m_page = (size_t)i;
    clearSelection();
    emit pageChanged();
}

void NotesBackend::movePage(int from, int to) {
    if (!m_ed || from < 0 || to < 0 || from >= pageCount() || to >= pageCount() || from == to || !canEditPages()) return;
    const std::string current = m_nb->pages[m_page].id;
    m_ed->move_page((size_t)from, (size_t)to);
    for (size_t i = 0; i < m_nb->pages.size(); i++)
        if (m_nb->pages[i].id == current) m_page = i;
    clearSelection();
    save();
    emit pageChanged();
    emit historyChanged();
}

void NotesBackend::duplicatePageAt(int i) {
    if (!m_ed || i < 0 || i >= pageCount() || !canEditPages()) return;
    const std::string current = m_nb->pages[m_page].id;
    m_ed->duplicate_page((size_t)i);
    for (size_t k = 0; k < m_nb->pages.size(); k++)
        if (m_nb->pages[k].id == current) m_page = k;
    save();
    emit pageChanged();
    emit historyChanged();
}

void NotesBackend::deletePageAt(int i) {
    if (!m_ed || i < 0 || i >= pageCount() || !canEditPages()) return;
    if (pageCount() == 1) {
        setStatus(QStringLiteral("A notebook keeps at least one page"));
        return;
    }
    const std::string current = m_nb->pages[m_page].id;
    m_ed->delete_page((size_t)i);
    m_page = std::min(m_page, m_nb->pages.size() - 1);
    for (size_t k = 0; k < m_nb->pages.size(); k++)
        if (m_nb->pages[k].id == current) m_page = k;
    clearSelection();
    save();
    emit pageChanged();
    emit historyChanged();
}

// ---- rendering with PDF backgrounds

QString NotesBackend::backgroundFile(const Page &p, const QString &folder) const {
    if (p.bg_file.empty() || p.bg_page < 0) return {};
    return (folder.isEmpty() ? m_folder : folder) + '/' + QString::fromStdString(p.bg_file);
}

void NotesBackend::applyBackground(const Page &p, float scale, QRect clip, uchar *ink, int stride, const QString &folder) {
    if (m_vn && (folder.isEmpty() || folder == m_folder)) {
        m_vn->paint(p, scale, clip, ink, stride);
        return;
    }
    const QString file = backgroundFile(p, folder);
    if (file.isEmpty()) return;
    QSize scaled((int)std::lround(p.width * scale), (int)std::lround(p.height * scale));
    QImage bg = m_pdf.render(file, p.bg_page, scaled, clip);
    if (!bg.isNull()) multiplyInto(ink, stride, bg, clip.width(), clip.height());
}

QImage NotesBackend::renderPageImage(int index, int width) {
    if (!m_nb || index < 0 || index >= pageCount() || width < 8) return {};
    return renderPage(m_nb->pages[(size_t)index], m_folder, width);
}

QImage NotesBackend::renderPage(const Page &p, const QString &folder, int width) {
    const float scale = width / p.width;
    GrayImage g(width, std::max(1, (int)std::lround(p.height * scale)));
    render_page(p, g, RectF{0, 0, p.width, p.height}, scale);
    applyBackground(p, scale, QRect(0, 0, g.width, g.height), g.px.data(), g.width, folder);
    QImage img(g.width, g.height, QImage::Format_Grayscale8);
    for (int y = 0; y < g.height; y++) memcpy(img.scanLine(y), &g.px[(size_t)y * g.width], (size_t)g.width);
    return img;
}

// ---- PDF import

QVariantList NotesBackend::pdfFiles() const {
    // PDFs on the device storage, newest first (skips the notes folder itself)
    QVariantList out;
    const QString base = qEnvironmentVariable("INKNOTES_PDF_ROOT", QStringLiteral("/mnt/ext1"));
    QList<QFileInfo> found;
    std::function<void(const QString &, int)> walk = [&](const QString &dir, int depth) {
        if (depth > 5 || found.size() > 500) return;
        for (const QFileInfo &fi : QDir(dir).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot)) {
            if (fi.isDir()) {
                if (fi.fileName().startsWith('.') || fi.filePath() == m_root || fi.fileName() == QLatin1String("system")) continue;
                walk(fi.filePath(), depth + 1);
            } else if (fi.suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) == 0) {
                found.push_back(fi);
            }
        }
    };
    walk(base, 0);
    std::sort(found.begin(), found.end(), [](const QFileInfo &a, const QFileInfo &b) { return a.lastModified() > b.lastModified(); });
    for (const QFileInfo &fi : found) {
        QVariantMap m;
        m[QStringLiteral("path")] = fi.filePath();
        m[QStringLiteral("name")] = fi.completeBaseName();
        m[QStringLiteral("where")] = QDir(base).relativeFilePath(fi.path());
        out.push_back(m);
    }
    return out;
}

void NotesBackend::importPdf(const QString &path) {
    const int n = m_pdf.pageCount(path);
    if (n <= 0) {
        setStatus(QStringLiteral("Cannot read %1").arg(QFileInfo(path).fileName()));
        return;
    }
    const QString title = QFileInfo(path).completeBaseName();
    Notebook nb = new_notebook(title.toStdString());
    nb.pages.clear();
    for (int i = 0; i < n; i++) {
        Page p = new_page(Template::Blank);
        QSizeF pt = m_pdf.pageSize(path, i);
        p.width = 1404;
        p.height = pt.width() > 0 ? (float)(1404.0 * pt.height() / pt.width()) : 1872;
        p.bg_file = "source.pdf";
        p.bg_page = i;
        nb.pages.push_back(std::move(p));
    }
    const QString folder = folderFor(title);
    std::string err;
    if (!QDir().mkpath(folder) || !QFile::copy(path, folder + QStringLiteral("/source.pdf")) ||
        !save_notebook(nb, folder.toStdString(), &err)) {
        setStatus(QStringLiteral("Import failed %1").arg(QString::fromStdString(err)));
        QDir(folder).removeRecursively();
        return;
    }
    qInfo() << "imported" << path << n << "pages into" << folder;
    refresh();
    openNotebook(folder);
}

// ---- links to the planner

static const char *kPlannerDir = "/mnt/ext1/applications/inkpad-planner";
static const char *kPlannerApp = "/mnt/ext1/applications/inkpad-planner.app";

QVariantList NotesBackend::plannerTasks() const {
    // open tasks from the planner's cache (cache/tasks.json, VTODO in "ics")
    QVariantList out;
    QFile f(qEnvironmentVariable("INKNOTES_PLANNER_DIR", QString::fromLatin1(kPlannerDir)) + QStringLiteral("/cache/tasks.json"));
    if (!f.open(QIODevice::ReadOnly)) return out;
    const QJsonArray tasks = QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("tasks")).toArray();
    for (const QJsonValue &v : tasks) {
        const QJsonObject o = v.toObject();
        const QString ics = o.value(QStringLiteral("ics")).toString();
        auto field = [&ics](const QString &name) {
            QRegularExpression re(QStringLiteral("(?:^|\\n)%1(?:;[^:\\n]*)?:([^\\r\\n]*)").arg(name));
            auto m = re.match(ics);
            return m.hasMatch() ? m.captured(1).trimmed() : QString();
        };
        const QString status = field(QStringLiteral("STATUS"));
        if (status == QLatin1String("COMPLETED") || status == QLatin1String("CANCELLED")) continue;
        QString title = field(QStringLiteral("SUMMARY"));
        title.replace(QStringLiteral("\\,"), QStringLiteral(",")).replace(QStringLiteral("\\;"), QStringLiteral(";"));
        QVariantMap m;
        m[QStringLiteral("id")] = o.value(QStringLiteral("id")).toString();
        m[QStringLiteral("title")] = title.isEmpty() ? QStringLiteral("(no title)") : title;
        const QString due = field(QStringLiteral("DUE")).left(8);
        m[QStringLiteral("due")] = due.size() == 8 ? QDate::fromString(due, QStringLiteral("yyyyMMdd")).toString(Qt::ISODate) : QString();
        out.push_back(m);
    }
    return out;
}

QVariantList NotesBackend::links() const {
    QVariantList out;
    if (!m_nb) return out;
    const Page &p = m_nb->pages[m_page];
    for (size_t i = 0; i < p.links.size(); i++) {
        const Link &l = p.links[i];
        QVariantMap m;
        m[QStringLiteral("index")] = (int)i;
        m[QStringLiteral("kind")] = QString::fromStdString(l.kind);
        m[QStringLiteral("label")] = QString::fromStdString(l.label);
        m[QStringLiteral("target")] = QString::fromStdString(l.target);
        m[QStringLiteral("rect")] = QRectF(l.rect.x0, l.rect.y0, l.rect.x1 - l.rect.x0, l.rect.y1 - l.rect.y0);
        out.push_back(m);
    }
    return out;
}

void NotesBackend::addLink(const QString &kind, const QString &target, const QString &label) {
    if (m_vn) return;  // FineNotes has no place for them
    if (!m_ed || m_sel.empty()) {
        setStatus(QStringLiteral("Select strokes with the lasso first"));
        return;
    }
    std::vector<Link> links = m_nb->pages[m_page].links;
    links.push_back(Link{kind.toStdString(), target.toStdString(), label.toStdString(), m_ed->selection_bounds(m_sel)});
    m_ed->set_links(m_page, std::move(links));
    save();
    emit pageChanged();
    emit historyChanged();
}

void NotesBackend::removeLink(int index) {
    if (!m_ed || index < 0 || index >= (int)m_nb->pages[m_page].links.size()) return;
    std::vector<Link> links = m_nb->pages[m_page].links;
    links.erase(links.begin() + index);
    m_ed->set_links(m_page, std::move(links));
    save();
    emit pageChanged();
    emit historyChanged();
}

void NotesBackend::openLink(int index) {
    if (!m_nb || index < 0 || index >= (int)m_nb->pages[m_page].links.size()) return;
    const Link &l = m_nb->pages[m_page].links[(size_t)index];
    QStringList args;
    if (l.kind == "day") args << QStringLiteral("--view") << QStringLiteral("day") << QStringLiteral("--date") << QString::fromStdString(l.target);
    else args << QStringLiteral("--view") << QStringLiteral("tasks") << QStringLiteral("--task") << QString::fromStdString(l.target);
    qInfo() << "open link" << QString::fromStdString(l.kind) << QString::fromStdString(l.target);
    save();
    inkbridge::start_app(QString::fromLatin1(kPlannerApp), args, QStringLiteral("Planner"));
}

// ---- the Obsidian vault

FnEngine *NotesBackend::fineNotes() {
    if (!m_fn) m_fn = std::make_unique<FnEngine>();
    return m_fn.get();
}

void NotesBackend::openVault() {
    if (QFileInfo(m_vault.root()).isDir()) openFolder(m_vault.root());
}

void NotesBackend::refreshVault() {
    QVariantList folders, files;
    for (const QFileInfo &fi : QDir(currentDir()).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase)) {
        const QString n = fi.fileName();
        if (n.startsWith('.')) continue;
        QVariantMap m;
        m[QStringLiteral("folder")] = fi.filePath();
        if (fi.isDir()) {
            // where FineNotes keeps the pages of its notebooks
            if (n == QLatin1String("Pages") || n.startsWith(QLatin1String("pages-"))) continue;
            int count = 0;
            for (const QFileInfo &c : QDir(fi.filePath()).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot))
                count += c.isDir() ? c.fileName() != QLatin1String("Pages") : c.suffix().compare(QLatin1String("md"), Qt::CaseInsensitive) == 0;
            m[QStringLiteral("kind")] = QStringLiteral("folder");
            m[QStringLiteral("title")] = n;
            m[QStringLiteral("count")] = count;
            folders.push_back(m);
        } else if (fi.suffix().compare(QLatin1String("md"), Qt::CaseInsensitive) == 0) {
            const bool notebook = Vault::isNotebook(fi.filePath());
            m[QStringLiteral("kind")] = notebook ? QStringLiteral("notebook") : QStringLiteral("note");
            m[QStringLiteral("title")] = Vault::titleOf(fi.filePath());
            m[QStringLiteral("about")] = notebook ? QStringLiteral("FineNotes notebook")
                                                  : QStringLiteral("Note (view only)  ·  ") + fi.lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm"));
            files.push_back(m);
        }
    }
    m_list = folders + files;
    emit notebooksChanged();
}

void NotesBackend::openVaultNotebook(const QString &file) {
    const QString settingsDir = QFileInfo(settingsFile()).path();
    m_vault.forget();
    auto vn = std::make_unique<VaultNotebook>(fineNotes(), &m_vault, &m_pdf, VaultNotebook::deviceId(fineNotes(), settingsDir), file);
    auto nb = std::make_unique<Notebook>();
    QString err;
    QElapsedTimer t;
    t.start();
    if (!vn->open(*nb, &err)) {
        setStatus(QStringLiteral("Cannot open %1: %2").arg(Vault::titleOf(file), err));
        return;
    }
    m_openMs = t.elapsed();
    qInfo() << "vault notebook opened in" << m_openMs << "ms," << nb->pages.size() << "pages, read-only:" << vn->why() << "pending" << vn->pending();
    connect(vn.get(), &VaultNotebook::saved, this, [this](bool ok) {
        m_saving = std::max(0, m_saving - 1);
        if (ok) return;
        m_resave = true;
        setStatus(QStringLiteral("Save failed: is the storage full or in use by a computer?"));
    });
    m_folder = file;
    m_nb = std::move(nb);
    m_vn = std::move(vn);
    m_ed = std::make_unique<Editor>(*m_nb);
    m_page = 0;
    m_sel = {};
    if (m_clipFrom == m_folder) m_clipFrom = QStringLiteral("-");  // handles of an earlier opening
    setStatus(m_vn->pending() ? QStringLiteral("%1 pages have not arrived yet").arg(m_vn->pending()) : QString());
    m_poll.start();
    emit documentChanged();
    emit pageChanged();
    emit historyChanged();
    emit selectionChanged();
}

void NotesBackend::saveVault() {
    if (!m_vn->why().isEmpty()) return;
    if (m_ed->dirty_pages().empty() && !m_ed->manifest_dirty() && !m_resave) return;
    std::set<std::string> changed = m_ed->dirty_pages();
    if (m_resave)
        for (const Page &p : m_nb->pages) changed.insert(p.id);
    m_resave = false;
    m_ed->mark_saved();
    m_saving++;
    m_vn->save(*m_nb, changed);
    emit vaultWritten();
    m_thumbRev++;
    emit thumbsChanged();
}

void NotesBackend::setInUse(bool inUse) {
    if (inUse && m_vn) {
        reloadVault();
        m_poll.start();
    } else {
        m_poll.stop();
    }
}

// Another device's pages arrived: show them, unless ink is on its way.
void NotesBackend::reloadVault(bool asked) {
    if (!m_vn || penBusy || m_saving || !m_sel.empty()) return;
    if (m_resave || !m_ed->dirty_pages().empty() || m_ed->manifest_dirty()) {
        save();
        return;
    }
    if (!m_vn->changedOnDisk()) return;
    if (m_openMs > 1500 && !asked) {  // reading a large notebook again would hold up the pen
        const QString s = QStringLiteral("Changed on another device: tap refresh");
        if (m_status != s) setStatus(s);
        return;
    }
    const std::string at = m_vn->pageId(m_nb->pages[m_page].id);
    auto nb = std::make_unique<Notebook>();
    QString err;
    QElapsedTimer t;
    t.start();
    m_vault.forget();
    if (!m_vn->reload(*nb, &err)) {
        qWarning() << "reload:" << err;
        return;
    }
    m_ed.reset();
    m_nb = std::move(nb);
    m_ed = std::make_unique<Editor>(*m_nb);
    m_page = std::min(m_page, m_nb->pages.size() - 1);
    for (size_t i = 0; i < m_nb->pages.size(); i++)
        if (m_nb->pages[i].id == at) m_page = i;
    if (m_clipFrom == m_folder) m_clipFrom = QStringLiteral("-");
    setStatus(m_vn->pending() ? QStringLiteral("%1 pages have not arrived yet").arg(m_vn->pending()) : QStringLiteral("Updated from another device"));
    qInfo() << "vault notebook reloaded in" << t.elapsed() << "ms";
    m_thumbRev++;
    emit thumbsChanged();
    emit pageChanged();
    emit historyChanged();
}

QString NotesBackend::readOnlyReason() const {
    if (!m_vn || canEdit()) return {};
    return m_vn->why().isEmpty() ? QStringLiteral("This page can only be viewed here") : m_vn->why();
}

QVariantList NotesBackend::vaultTemplates() {
    if (!m_vn) return {};
    static QVariantList list;
    if (list.isEmpty()) list = fineNotes()->call("templates", {})[QStringLiteral("sections")].toArray().toVariantList();
    return list;
}

void NotesBackend::openDocument(const QString &path) {
    if (!path.startsWith(m_vault.root() + '/') || path == docPath()) return;
    m_docs.push_back(path);
    emit docChanged();
}

void NotesBackend::closeDocument() {
    if (m_docs.isEmpty()) return;
    m_docs.pop_back();
    emit docChanged();
    // the note was opened by a link in a notebook: back to that page
    if (!m_nb && !m_back.isEmpty() && m_back.back().docs == m_docs.size()) goBack();
}

// Opens a vault notebook at a page, keeping the way back.
void NotesBackend::openPlace(const QString &file, int page) {
    if (!m_vn || m_vn->file() != file) {
        const QVector<Place> back = m_back;
        openNotebook(file);
        m_back = m_vn ? back : QVector<Place>();
    }
    if (m_vn && page >= 0) goToPage(page);
    emit pageChanged();
}

void NotesBackend::goBack() {
    if (m_back.isEmpty()) return;
    const Place p = m_back.takeLast();
    openPlace(p.file, p.page);
}

bool NotesBackend::followLinkAt(QPointF at) {
    if (!m_vn) return false;
    const QString target = m_vn->linkAt(*m_nb, m_page, at);
    if (target.isEmpty()) return false;
    qInfo() << "link tapped:" << target;
    followLink(target);
    return true;
}

void NotesBackend::followLink(const QString &target) {
    setStatus(QString());
    static const QRegularExpression web(QStringLiteral("^([a-z][a-z0-9+.-]*:|www\\.)"), QRegularExpression::CaseInsensitiveOption);
    if (web.match(target).hasMatch()) return setStatus(QStringLiteral("Web links cannot be opened here: %1").arg(target));
    const QString link = target.section('|', 0, 0), name = link.section('#', 0, 0).trimmed();
    const QString sub = link.contains('#') ? link.mid(link.indexOf('#')) : QString();
    const QString from = m_vn ? m_vn->file() : docPath();
    const QStringList ends{QString(), QStringLiteral(".md"), QStringLiteral(".notebook.md"), QStringLiteral(".page.md")};
    const auto find = [&](const QString &n) {
        QString f = m_vault.resolve(n, from, ends);
        if (f.isEmpty() && n.contains('%')) f = m_vault.resolve(QUrl::fromPercentEncoding(n.toUtf8()), from, ends);
        return f;
    };
    QString file = name.isEmpty() ? from : find(name);
    if (file.isEmpty()) {
        m_vault.forget();  // it may have arrived since the names were read
        file = find(name);
    }
    const Place here{from, (int)m_page, m_docs.size()};
    const bool inNotebook = m_vn != nullptr;
    if (file.isEmpty()) {
        setStatus(QStringLiteral("\"%1\" is not in the vault").arg(name));
    } else if (Vault::isNotebook(file)) {
        openPlace(file, -1);
        if (!m_vn) return;
        const int page = sub.isEmpty() ? -1 : m_vn->pageOf(sub);
        if (inNotebook && (file != from || (page >= 0 && page != here.page))) m_back.push_back(here);
        if (page >= 0) goToPage(page);
        else if (!sub.isEmpty()) setStatus(QStringLiteral("The page \"%1\" was not found").arg(sub.mid(1)));
        emit pageChanged();
    } else if (file.endsWith(QLatin1String(".md"), Qt::CaseInsensitive)) {
        const QVector<Place> back = m_back;
        if (inNotebook) {
            closeNotebook();
            m_back = back;
            m_back.push_back(here);
        }
        openDocument(file);
    } else {
        setStatus(QStringLiteral("%1 cannot be shown here").arg(QFileInfo(file).fileName()));
    }
}
