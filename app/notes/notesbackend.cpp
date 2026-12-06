#include "notesbackend.h"

#include <algorithm>
#include <functional>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QtDebug>

#include "inkcore/export.h"
#include "inkcore/storage.h"

using namespace inkcore;

static const char *kToolNames[] = {"ballpoint", "fineliner", "marker", "highlighter", "pencil", "calligraphy"};
static const float kBaseWidth[] = {3.5f, 3.0f, 10.0f, 28.0f, 4.0f, 10.0f};
static const float kSizeFactor[] = {0.6f, 1.0f, 1.8f};

NotesBackend::NotesBackend(QObject *parent) : QObject(parent) {
    m_root = qEnvironmentVariable("INKNOTES_DIR", QStringLiteral("/mnt/ext1/Notes"));
    QDir().mkpath(m_root);
    refresh();
}

void NotesBackend::setStatus(const QString &s) {
    m_status = s;
    emit statusChanged();
}

// Library: the folder tree under m_root. A directory with notebook.json is a
// notebook; any other directory is a folder (except Export/ at the top).
QString NotesBackend::currentDir() const {
    return m_dir.isEmpty() ? m_root : m_root + '/' + m_dir;
}

bool NotesBackend::isNotebookDir(const QString &path) {
    return QFile::exists(path + QStringLiteral("/notebook.json"));
}

void NotesBackend::refresh() {
    if (!m_dir.isEmpty() && !QFileInfo(currentDir()).isDir()) m_dir.clear();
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
    if (path != m_root && !path.startsWith(m_root + '/')) return;
    m_dir = path == m_root ? QString() : path.mid(m_root.size() + 1);
    refresh();
}

void NotesBackend::upFolder() {
    if (m_dir.isEmpty()) return;
    int i = m_dir.lastIndexOf('/');
    m_dir = i < 0 ? QString() : m_dir.left(i);
    refresh();
}

static QString cleanName(QString name, const QString &fallback) {
    name = name.trimmed();
    name.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|\\x00-\\x1f]")), QStringLiteral("_"));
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
    Notebook nb = new_notebook(t.toStdString());
    nb.pages[0].tmpl = Template::Lined;
    QString folder = folderFor(t);
    std::string err;
    if (!save_notebook(nb, folder.toStdString(), &err)) {
        setStatus(QStringLiteral("Cannot create notebook: %1").arg(QString::fromStdString(err)));
        return;
    }
    refresh();
    openNotebook(folder);
}

void NotesBackend::openNotebook(const QString &folder) {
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

void NotesBackend::closeNotebook() {
    save();
    m_ed.reset();
    m_nb.reset();
    m_sel = {};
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
    if (!load_notebook(folder.toStdString(), nb, &err)) return {};
    QString dir = m_root + QStringLiteral("/Export");
    QDir().mkpath(dir);
    QString name = QFileInfo(folder).fileName() + QStringLiteral(".pdf");
    QFile f(dir + '/' + name);
    if (!f.open(QIODevice::WriteOnly)) {
        setStatus(QStringLiteral("Cannot write %1").arg(f.fileName()));
        return {};
    }
    std::string pdf = export_pdf(nb);
    f.write(pdf.data(), (qint64)pdf.size());
    f.close();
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
    m_mode = QStringLiteral("draw");
    clearSelection();
    emit toolChanged();
}
void NotesBackend::setMode(const QString &m) {
    qInfo() << "mode" << m;
    m_mode = m;
    if (m == QLatin1String("erase") || m == QLatin1String("eraseArea")) m_lastEraser = m;
    if (m != QLatin1String("lasso")) clearSelection();
    emit toolChanged();
}
void NotesBackend::setSizeIndex(int s) {
    m_size = std::clamp(s, 0, 2);
    emit toolChanged();
}

void NotesBackend::save() {
    if (!m_nb || !m_ed) return;
    std::string err;
    bool ok = true;
    for (const Page &p : m_nb->pages)
        if (m_ed->dirty_pages().count(p.id)) ok = save_page(p, m_folder.toStdString(), &err) && ok;
    if (m_ed->manifest_dirty() || !m_ed->dirty_pages().empty())
        ok = save_manifest(*m_nb, m_folder.toStdString(), &err) && ok;
    if (ok) m_ed->mark_saved();
    else setStatus(QStringLiteral("Save failed: %1").arg(QString::fromStdString(err)));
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
    if (!m_ed) return;
    m_page = m_ed->add_page(m_page, m_nb->pages[m_page].tmpl);
    clearSelection();
    save();
    emit pageChanged();
    emit historyChanged();
}
void NotesBackend::deletePage() {
    if (!m_ed) return;
    m_ed->delete_page(m_page);
    if (m_page >= m_nb->pages.size()) m_page = m_nb->pages.size() - 1;
    clearSelection();
    save();
    emit pageChanged();
    emit historyChanged();
}
static const float kSpacings[3] = {45, 60, 80};

int NotesBackend::templateSpacing() const {
    if (!m_nb) return 1;
    float sp = m_nb->pages[m_page].tmpl_spacing;
    return sp < 52 ? 0 : sp < 70 ? 1 : 2;
}

void NotesBackend::setTemplate(const QString &name, int spacingIndex) {
    if (!m_ed) return;
    Template t;
    if (!template_from_name(name.toStdString(), t)) return;
    m_ed->set_template(m_page, t, kSpacings[std::clamp(spacingIndex, 0, 2)]);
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
    if (!m_ed || !m_ed->undo()) return;
    if (m_page >= m_nb->pages.size()) m_page = m_nb->pages.size() - 1;
    clearSelection();
    save();
    emit pageChanged();
    emit historyChanged();
}
void NotesBackend::redo() {
    if (!m_ed || !m_ed->redo()) return;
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
    if (!m_ed || m_sel.empty()) return;
    m_ed->delete_selection(m_sel);
    m_sel = {};
    emit selectionChanged();
    edited();
}
void NotesBackend::copySelection() {
    if (!m_ed || m_sel.empty()) return;
    m_clip = m_ed->copy_selection(m_sel);
    setStatus(QStringLiteral("%1 strokes copied").arg(m_clip.size()));
    emit selectionChanged();
}
void NotesBackend::paste() {
    if (!m_ed || m_clip.empty()) return;
    m_sel = m_ed->paste(m_page, layer(), m_clip, 40, 40);
    emit selectionChanged();
    edited();
}
void NotesBackend::scaleSelection(double f) {
    if (!m_ed || m_sel.empty()) return;
    RectF b = m_ed->selection_bounds(m_sel);
    m_ed->transform_selection(m_sel, Affine::scale((float)f, (b.x0 + b.x1) / 2, (b.y0 + b.y1) / 2));
    emit selectionChanged();
    edited();
}
void NotesBackend::rotateSelection(double degrees) {
    if (!m_ed || m_sel.empty()) return;
    RectF b = m_ed->selection_bounds(m_sel);
    m_ed->transform_selection(m_sel, Affine::rotate((float)(degrees * M_PI / 180.0), (b.x0 + b.x1) / 2, (b.y0 + b.y1) / 2));
    emit selectionChanged();
    edited();
}
