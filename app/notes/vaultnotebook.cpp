#include "vaultnotebook.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonDocument>
#include <QPainter>
#include <QPointer>
#include <QAbstractTextDocumentLayout>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTransform>
#include <QTextCursor>
#include <QRegularExpression>
#include <QSettings>
#include <QTextDocument>
#include <QTextOption>
#include <QUrl>
#include <QtDebug>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>

using namespace inkcore;

// ---- the vault ------------------------------------------------------------

QString Vault::resolve(const QString &link, const QString &fromFile, const QStringList &suffixes) const {
    QString l = link.trimmed();
    while (l.startsWith('/')) l.remove(0, 1);
    if (l.isEmpty()) return {};
    const auto inside = [this](const QString &p) {
        const QString c = QDir::cleanPath(p);
        return c.startsWith(m_root + '/') && QFileInfo(c).isFile() ? c : QString();
    };
    for (const QString &s : suffixes) {
        QString p = inside(m_root + '/' + l + s);
        if (p.isEmpty() && !fromFile.isEmpty()) p = inside(QFileInfo(fromFile).path() + '/' + l + s);
        if (!p.isEmpty()) return p;
    }
    if (m_byName.isEmpty()) {
        QDirIterator it(m_root, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString p = it.next();
            if (p.mid(m_root.size()).contains(QLatin1String("/."))) continue;
            const QString n = it.fileName().toLower();
            // several of one name: the one nearest the top, as Obsidian does
            const auto had = m_byName.constFind(n);
            if (had == m_byName.constEnd() || p.count('/') < had->count('/')) m_byName.insert(n, p);
        }
    }
    const QString name = l.section('/', -1).toLower();
    for (const QString &s : suffixes) {
        const QString p = m_byName.value(name + s);
        if (!p.isEmpty() && QFile::exists(p)) return p;
    }
    return {};
}

bool Vault::isNotebook(const QString &file) {
    for (const char *s : {".notebook.md", ".page.md", ".practice.md", ".ink.md"})
        if (file.endsWith(QLatin1String(s), Qt::CaseInsensitive)) return true;
    if (!file.endsWith(QLatin1String(".md"), Qt::CaseInsensitive)) return false;
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QString head = QString::fromUtf8(f.read(2048));
    static const QRegularExpression flag(QStringLiteral("^---\\r?\\n(?:(?!---).*\\n)*?(?:goodobsidian|inkedmark):[ \\t]*true"));
    return flag.match(head).hasMatch();
}

QString Vault::titleOf(const QString &file) {
    QString n = QFileInfo(file).fileName();
    static const QRegularExpression suffix(QStringLiteral("(\\.(notebook|page|practice|ink))?\\.md$"), QRegularExpression::CaseInsensitiveOption);
    return n.remove(suffix);
}

// ---- open, save, reload -----------------------------------------------------

VaultNotebook::VaultNotebook(FnEngine *engine, const Vault *vault, PdfPages *pdf, const QString &device, const QString &file, QObject *parent)
    : QObject(parent), m_engine(engine), m_vault(vault), m_pdf(pdf), m_device(device), m_file(file) {}

VaultNotebook::~VaultNotebook() {
    if (!m_session) return;
    m_engine->call("close", {{QStringLiteral("session"), m_session}});  // after every save
}

QString VaultNotebook::deviceId(FnEngine *engine, const QString &settingsDir) {
    // Kept outside the vault: two devices must never write under one id.
    QSettings st(settingsDir + QStringLiteral("/finenotes.ini"), QSettings::IniFormat);
    QString id = st.value(QStringLiteral("device/id")).toString();
    if (id.isEmpty()) {
        id = engine->call("deviceId", {})[QStringLiteral("id")].toString();
        st.setValue(QStringLiteral("device/id"), id);
        st.sync();
    }
    return id;
}

// Written beside the vault first, then moved in: a sync never sees half a file.
bool VaultNotebook::writeFile(const QString &path, const QByteArray &data) {
    const QString tmpDir = qEnvironmentVariable("INKNOTES_LOG_DIR", QStringLiteral("/mnt/ext1/inkpad-office"));
    const QByteArray tmp = QFile::encodeName(tmpDir + QStringLiteral("/.vault-write.tmp")), to = QFile::encodeName(path);
    const int fd = ::open(tmp.constData(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return false;
    qsizetype at = 0;
    while (at < data.size()) {
        const ssize_t n = ::write(fd, data.constData() + at, (size_t)(data.size() - at));
        if (n <= 0) break;
        at += n;
    }
    const bool ok = at == data.size() && ::fsync(fd) == 0;
    ::close(fd);
    if (ok && ::rename(tmp.constData(), to.constData()) == 0) return true;
    ::unlink(tmp.constData());
    return false;
}

QMap<QString, QString> VaultNotebook::stamps() const {
    QMap<QString, QString> out;
    const auto stamp = [](const QFileInfo &fi) { return QString::number(fi.size()) + '/' + QString::number(fi.lastModified().toMSecsSinceEpoch()); };
    out.insert(QString(), stamp(QFileInfo(m_file)));
    if (m_pages.isEmpty()) return out;
    const QString own = '.' + m_device + QStringLiteral(".md");
    for (const QFileInfo &fi : QDir(m_pages).entryInfoList(QDir::Files))
        if (!fi.fileName().endsWith(own))
            out.insert(fi.fileName(), stamp(fi));
    return out;
}

bool VaultNotebook::changedOnDisk() const { return stamps() != m_stamps; }

QJsonObject VaultNotebook::readFiles() {
    QJsonObject files;
    m_stamps = stamps();
    if (m_pages.isEmpty()) return files;
    for (const QFileInfo &fi : QDir(m_pages).entryInfoList({QStringLiteral("*.md")}, QDir::Files)) {
        QFile f(fi.filePath());
        files[fi.fileName()] = f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    }
    return files;
}

static QByteArray readAll(const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

bool VaultNotebook::open(Notebook &out, QString *error) {
    const QString text = QString::fromUtf8(readAll(m_file));
    if (text.isEmpty()) {
        *error = QStringLiteral("the file is empty (still syncing?)");
        return false;
    }
    const QString id = m_engine->call("notebookId", {{QStringLiteral("text"), text}})[QStringLiteral("id")].toString();
    if (!id.isEmpty()) {
        // `Pages/<id>` beside the notebook, or `<folder>/pages-<id>` in the vault
        m_pages = id.contains('/') ? m_vault->root() + '/' + id : QFileInfo(m_file).path() + QStringLiteral("/Pages/") + id;
        if (!QDir::cleanPath(m_pages).startsWith(m_vault->root() + '/')) {
            *error = QStringLiteral("its page folder is outside the vault");
            return false;
        }
        if (id.contains('/') && !QDir(m_pages).exists()) {
            // the vault's folder for pages was moved: found by its name, as FineNotes does
            QDirIterator it(m_vault->root(), {id.section('/', -1)}, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
            if (it.hasNext()) m_pages = it.next();
        }
    }
    const QJsonObject r = m_engine->call("open", {{QStringLiteral("text"), text}, {QStringLiteral("files"), readFiles()}, {QStringLiteral("device"), m_device}});
    m_session = r[QStringLiteral("session")].toInt();
    return take(r, out, error);
}

bool VaultNotebook::reload(Notebook &out, QString *error) {
    finish();
    m_images.clear();
    if (stamps().value(QString()) != m_stamps.value(QString())) {  // the notebook file itself: start over
        m_engine->call("close", {{QStringLiteral("session"), m_session}});
        m_session = 0;
        return open(out, error);
    }
    return take(m_engine->call("reload", {{QStringLiteral("session"), m_session}, {QStringLiteral("files"), readFiles()}}), out, error);
}

std::string VaultNotebook::pageId(const std::string &old) const {
    const auto it = m_ids.find(old);
    return it == m_ids.end() ? old : it->second;
}

bool VaultNotebook::take(const QJsonObject &r, Notebook &out, QString *error) {
    if (!r.contains(QStringLiteral("ok"))) {
        *error = r[QStringLiteral("error")].toString();
        return false;
    }
    auto points = m_engine->takePoints();
    m_why = r[QStringLiteral("why")].toString();
    m_pending = r[QStringLiteral("pending")].toInt();
    m_single = r[QStringLiteral("single")].toInt() != 0;
    m_nextHandle = r[QStringLiteral("nextHandle")].toInt(1);
    m_revision++;
    m_known.clear();
    m_elements.clear();
    m_readOnly.clear();
    m_links.clear();
    out = Notebook();
    out.title = Vault::titleOf(m_file).toStdString();
    out.id = m_file.toStdString();
    out.pages.clear();
    const QJsonArray pages = r[QStringLiteral("pages")].toArray();
    for (const QJsonValue &v : pages) {
        const QJsonObject o = v.toObject();
        Page p = new_page(Template::Blank);
        p.id = o[QStringLiteral("id")].toString().toStdString();
        p.width = (float)o[QStringLiteral("w")].toDouble(1024) * kScale;
        p.height = (float)o[QStringLiteral("h")].toDouble(1448) * kScale;
        p.paper = o[QStringLiteral("paper")].toString().toStdString();
        if (o.contains(QStringLiteral("ro"))) m_readOnly.insert(p.id);
        m_elements[p.id] = o[QStringLiteral("ops")].toArray();
        m_links[p.id] = linksOf(o[QStringLiteral("links")].toArray());
        auto &known = m_known[p.id];
        for (const QJsonValue &sv : o[QStringLiteral("ink")].toArray()) {
            const QJsonObject so = sv.toObject();
            const int h = so[QStringLiteral("h")].toInt();
            const std::vector<float> pts = points.take(h);
            auto s = std::make_shared<Stroke>();
            s->src = (uint32_t)h;
            s->gray = (uint8_t)so[QStringLiteral("g")].toInt();
            s->width = (float)so[QStringLiteral("w")].toDouble(3) * kScale;
            s->wide_pressure = true;
            if (so[QStringLiteral("t")].toString() == QLatin1String("h")) s->tool = Tool::Highlighter;
            else if (so.contains(QStringLiteral("c"))) s->tool = Tool::Fineliner;  // a clean shape: one width
            else if (so.contains(QStringLiteral("n"))) {
                s->tool = Tool::Calligraphy;
                s->nib_deg = (float)so[QStringLiteral("n")].toDouble(45);
            }
            s->samples.resize(pts.size() / 3);
            for (size_t i = 0; i < s->samples.size(); i++) {
                s->samples[i].x = pts[3 * i] * kScale;
                s->samples[i].y = pts[3 * i + 1] * kScale;
                s->samples[i].pressure = pts[3 * i + 2];
            }
            known[s.get()] = {s, h};
            p.layers[0].strokes.push_back(std::move(s));
        }
        out.pages.push_back(std::move(p));
    }
    if (out.pages.empty()) {
        *error = QStringLiteral("it has no pages");
        return false;
    }
    for (const Page &p : out.pages) paperOf(p);  // now, not behind `prepare`
    if (m_why.isEmpty())
        m_engine->queue([this, session = m_session] { m_engine->run("prepare", {{QStringLiteral("session"), session}}); });
    return true;
}

void VaultNotebook::adapt(Stroke &s) {
    s.src = 0;
    s.cut = false;
    s.gray = 0;
    s.wide_pressure = true;
    s.nib_deg = 45;
    if (s.tool == Tool::Pencil) s.tool = Tool::Ballpoint;
    if (s.tool == Tool::Fineliner || s.tool == Tool::Marker)
        for (Sample &q : s.samples) q.pressure = 0.5f;  // FineNotes draws exactly the width at 0.5
}

void VaultNotebook::save(const Notebook &nb, const std::set<std::string> &changed) {
    if (!m_why.isEmpty()) return;
    const auto r2 = [](float v) { return std::round((double)v * 100) / 100; };
    QJsonArray pages;
    for (const Page &p : nb.pages) {
        QJsonObject o{{QStringLiteral("id"), QString::fromStdString(p.id)},
                      {QStringLiteral("w"), r2(p.width / kScale)}, {QStringLiteral("h"), r2(p.height / kScale)},
                      {QStringLiteral("paper"), QString::fromStdString(p.paper)}};
        if (!p.copied_from.empty()) o[QStringLiteral("from")] = QString::fromStdString(p.copied_from);
        const bool fresh = !m_known.count(p.id);
        if ((changed.count(p.id) || fresh) && !m_readOnly.count(p.id)) {
            auto &known = m_known[p.id];
            QJsonArray ink;
            for (const StrokePtr &s : p.layers[0].strokes) {
                const auto it = known.find(s.get());
                if (it != known.end()) {
                    ink.push_back(it->second.handle);
                    continue;
                }
                QJsonArray pts;
                for (const Sample &q : s->samples) {
                    pts.push_back(r2(q.x / kScale));
                    pts.push_back(r2(q.y / kScale));
                    pts.push_back(std::round((double)std::clamp(q.pressure, 0.0f, 1.0f) * 1000) / 1000);
                }
                const int h = m_nextHandle++;
                known[s.get()] = {s, h};
                QJsonObject e{{QStringLiteral("k"), h}, {QStringLiteral("s"), (int)s->src},
                              {QStringLiteral("t"), s->tool == Tool::Highlighter ? QStringLiteral("h") : QStringLiteral("p")},
                              {QStringLiteral("w"), r2(s->width / kScale)}, {QStringLiteral("p"), pts}};
                if (s->cut) e[QStringLiteral("c")] = 1;
                if (s->tool == Tool::Calligraphy) e[QStringLiteral("n")] = (double)s->nib_deg;
                ink.push_back(e);
            }
            o[QStringLiteral("ink")] = ink;
        }
        pages.push_back(o);
    }
    auto ok = std::make_shared<bool>(false);
    auto links = std::make_shared<QJsonObject>();
    m_engine->queue([this, ok, links, pages, session = m_session, dir = m_pages] {
        QElapsedTimer t;
        t.start();
        const QJsonObject r = m_engine->run("save", {{QStringLiteral("session"), session}, {QStringLiteral("pages"), pages}});
        m_failed = true;  // until every file is written
        if (!r.contains(QStringLiteral("files"))) return;
        *links = r[QStringLiteral("links")].toObject();
        const QJsonObject ids = r[QStringLiteral("ids")].toObject();
        for (auto it = ids.begin(); it != ids.end(); ++it) m_ids[it.key().toStdString()] = it.value().toString().toStdString();
        // page files first, the list of them last (the order the engine gives)
        const QJsonArray files = r[QStringLiteral("files")].toArray();
        QJsonArray names;
        bool all = files.isEmpty() || QDir().mkpath(dir);
        qsizetype bytes = 0;
        for (const QJsonValue &v : files) {
            const QJsonObject f = v.toObject();
            const QByteArray text = f[QStringLiteral("text")].toString().toUtf8();
            if (!all || !(all = writeFile(dir + '/' + f[QStringLiteral("name")].toString(), text))) break;
            names.push_back(f[QStringLiteral("name")]);
            bytes += text.size();
        }
        if (!files.isEmpty()) {
            m_engine->run("written", {{QStringLiteral("session"), session}, {QStringLiteral("names"), names}, {QStringLiteral("failed"), !all}});
            qInfo() << "vault save:" << names.size() << "of" << files.size() << "files," << bytes << "bytes in" << t.elapsed() << "ms";
        }
        *ok = all;
        m_failed = !all;
    }, [this, ok, links, session = m_session, self = QPointer<VaultNotebook>(this)] {
        if (!self) return;
        // linked ink that was moved or erased takes its underline along
        for (auto it = links->begin(); it != links->end() && session == m_session; ++it) {
            const QVector<InkLink> now = linksOf(it.value().toArray());
            if (now.isEmpty() && m_links[it.key().toStdString()].isEmpty()) continue;
            m_links[it.key().toStdString()] = now;
            m_revision++;
        }
        emit saved(*ok);
    });
}

// ---- drawing ----------------------------------------------------------------

const VaultNotebook::Paper &VaultNotebook::paperOf(const Page &p) {
    const QString key = QString::fromStdString(p.paper) + QStringLiteral("|%1x%2").arg(p.width).arg(p.height);
    auto it = m_papers.find(key);
    if (it == m_papers.end()) {
        const QJsonObject r = m_engine->call("paper", {{QStringLiteral("paper"), QString::fromStdString(p.paper)},
                                                       {QStringLiteral("w"), p.width / kScale}, {QStringLiteral("h"), p.height / kScale}});
        it = m_papers.insert(key, {r[QStringLiteral("ops")].toArray(), r[QStringLiteral("name")].toString(), r[QStringLiteral("kind")].toString(),
                                 r[QStringLiteral("factor")].toDouble(1), r[QStringLiteral("dark")].toInt() != 0});
    }
    return it.value();
}

std::string VaultNotebook::withTemplate(const Page &p, const QString &kind, double factor) {
    const QJsonObject r = m_engine->call("setPaper", {{QStringLiteral("paper"), QString::fromStdString(p.paper)}, {QStringLiteral("kind"), kind}, {QStringLiteral("spacing"), factor}});
    return r.contains(QStringLiteral("paper")) ? r[QStringLiteral("paper")].toString().toStdString() : p.paper;
}

Page VaultNotebook::pageAfter(const Notebook &nb, size_t at) {
    QJsonArray pages;
    for (const Page &p : nb.pages)
        pages.push_back(QJsonObject{{QStringLiteral("paper"), QString::fromStdString(p.paper)}, {QStringLiteral("w"), std::round(p.width / kScale)}, {QStringLiteral("h"), std::round(p.height / kScale)}});
    const QJsonObject r = m_engine->call("nextPaper", {{QStringLiteral("pages"), pages}, {QStringLiteral("at"), (int)at}});
    Page p = new_page(Template::Blank);
    p.width = (float)r[QStringLiteral("w")].toDouble(1024) * kScale;
    p.height = (float)r[QStringLiteral("h")].toDouble(1448) * kScale;
    p.paper = r.contains(QStringLiteral("paper")) ? r[QStringLiteral("paper")].toString().toStdString() : nb.pages[at].paper;
    return p;
}

static QColor grey(double g) { const int v = std::clamp((int)g, 0, 255); return QColor(v, v, v); }

QVector<VaultNotebook::InkLink> VaultNotebook::linksOf(const QJsonArray &a) {
    QVector<InkLink> out;
    for (const QJsonValue &v : a) {
        const QJsonArray l = v.toArray();
        out.push_back({QRectF(QPointF(l.at(0).toDouble(), l.at(1).toDouble()), QPointF(l.at(2).toDouble(), l.at(3).toDouble())), l.at(4).toString()});
    }
    return out;
}

// A text box as FineNotes lays it out, in its own pixels; returns its height.
static double layoutBox(QTextDocument &doc, const QJsonArray &o) {
    const auto n = [&o](int i) { return o.at(i).toDouble(); };
    const double pad = n(11);
    QFont f;
    f.setPixelSize(std::max(1, (int)std::lround(n(6))));
    f.setBold(n(7) != 0);
    f.setItalic(n(8) != 0);
    doc.setDefaultFont(f);
    doc.setDocumentMargin(0);
    QTextOption opt(n(9) == 1 ? Qt::AlignHCenter : n(9) == 2 ? Qt::AlignRight : Qt::AlignLeft);
    opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    doc.setDefaultTextOption(opt);
    if (n(16) != 0) {
        doc.setMarkdown(o.at(17).toString());
        QVector<QPair<int, int>> links;  // links look like links
        for (QTextBlock b = doc.begin(); b.isValid(); b = b.next())
            for (auto it = b.begin(); !it.atEnd(); ++it)
                if (it.fragment().charFormat().isAnchor()) links.push_back({it.fragment().position(), it.fragment().length()});
        QTextCharFormat under;
        under.setFontUnderline(true);
        for (const auto &l : links) {
            QTextCursor c(&doc);
            c.setPosition(l.first);
            c.setPosition(l.first + l.second, QTextCursor::KeepAnchor);
            c.mergeCharFormat(under);
        }
    } else if (o.size() > 18) {  // with links: runs of [shown, target]
        QTextCursor c(&doc);
        for (const QJsonValue &v : o.at(18).toArray()) {
            const QJsonArray run = v.toArray();
            QTextCharFormat cf;
            if (run.size() > 1) {
                cf.setAnchor(true);
                cf.setAnchorHref(run.at(1).toString());
                cf.setFontUnderline(true);
            }
            c.insertText(run.at(0).toString(), cf);
        }
    } else doc.setPlainText(o.at(17).toString());
    doc.setTextWidth(std::max(10.0, n(4) - 2 * pad));
    QTextCursor c(&doc);
    c.select(QTextCursor::Document);
    QTextBlockFormat bf;
    bf.setLineHeight(n(10) * 100 / 1.17, QTextBlockFormat::ProportionalHeight);
    c.mergeBlockFormat(bf);
    QTextCharFormat cf;
    cf.setForeground(grey(std::min(n(1), 150.0)));
    c.mergeCharFormat(cf);
    return n(5) > 0 ? n(5) : doc.size().height() + 2 * pad;
}

int VaultNotebook::pageOf(const QString &subpath) {
    return m_engine->call("pageOf", {{QStringLiteral("session"), m_session}, {QStringLiteral("subpath"), subpath}})[QStringLiteral("page")].toInt(-1);
}

QString VaultNotebook::linkAt(const Notebook &nb, size_t page, QPointF at) {
    const Page &p = nb.pages[page];
    const QPointF q = at / kScale;
    std::string id = p.id;
    const InkLink *best = nullptr;  // the smallest around the finger
    for (const InkLink &l : m_links[id])
        if (l.box.adjusted(-12, -12, 12, 12).contains(q) && (!best || l.box.width() * l.box.height() < best->box.width() * best->box.height())) best = &l;
    if (best) return best->target;
    if (!m_elements.count(id) && !p.copied_from.empty()) id = p.copied_from;
    const QJsonArray ops = m_elements[id];
    for (qsizetype i = ops.size() - 1; i >= 0; i--) {
        const QJsonArray o = ops.at(i).toArray();
        if (o.at(0).toString() != QLatin1String("b")) continue;
        const auto n = [&o](int k) { return o.at(k).toDouble(); };
        QTextDocument doc;
        const double h = layoutBox(doc, o);
        QTransform t;
        t.translate(n(2) + n(4) / 2, n(3) + h / 2);
        t.rotate(n(12) * 180 / M_PI);
        t.translate(-n(4) / 2 + n(11), -h / 2 + n(11));
        const QPointF in = t.inverted().map(q);
        for (const QPointF &d : {QPointF(0, 0), QPointF(0, -8), QPointF(0, 8), QPointF(-8, 0), QPointF(8, 0)}) {
            const QString a = doc.documentLayout()->anchorAt(in + d);
            if (a.isEmpty()) continue;
            return a.startsWith(QLatin1String("fn:")) ? QUrl::fromPercentEncoding(a.mid(3).toUtf8()) : a;
        }
    }
    for (const QJsonValue &v : paperOf(p).ops) {
        const QJsonArray o = v.toArray();
        if (o.at(0).toString() != QLatin1String("p")) continue;
        const QString link = o.at(1).toString(), path = m_vault->resolve(link, m_file);
        const QRectF r(o.at(3).toDouble(), o.at(4).toDouble(), o.at(5).toDouble(), o.at(6).toDouble());
        if (path.isEmpty() || !r.contains(q)) return {};
        // where the finger is on the PDF page before it was turned, 0..1
        double x = (q.x() - r.x()) / r.width(), y = (q.y() - r.y()) / r.height();
        for (int turn = o.at(7).toInt() & 3; turn > 0; turn--) {
            const double was = x;
            x = y;
            y = 1 - was;
        }
        const int from = o.at(2).toInt();
        const QSizeF size = m_pdf->pageSize(path, from);
        const PdfPages::Link l = m_pdf->linkAt(path, from, QPointF(x * size.width(), y * size.height()));
        if (l.page < 0) return l.url;
        // the page of the notebook that shows it, the nearest one
        int to = -1;
        for (int i = 0; i < (int)nb.pages.size(); i++) {
            const QJsonArray other = paperOf(nb.pages[(size_t)i]).ops.at(0).toArray();
            if (other.at(0).toString() != QLatin1String("p") || other.at(1).toString() != link || other.at(2).toInt() != l.page) continue;
            if (to < 0 || std::abs(i - (int)page) < std::abs(to - (int)page)) to = i;
        }
        return QStringLiteral("#page=%1").arg(to < 0 ? 0 : to + 1);
    }
    return {};
}

void VaultNotebook::drawOps(QPainter &g, const QJsonArray &ops, float scale, QSize page, QRect clip) {
    const float k = scale * kScale;  // screen pixels per FineNotes pixel
    const auto placeholder = [&](QRectF r, const QString &text) {
        g.setPen(QPen(QColor(110, 110, 110), 1.5 / k, Qt::DashLine));
        g.setBrush(Qt::NoBrush);
        g.drawRect(r);
        QFont f;
        f.setPixelSize(18);
        g.setFont(f);
        g.drawText(r.adjusted(6, 4, -6, -4), Qt::AlignCenter | Qt::TextWordWrap, text);
    };
    for (const QJsonValue &v : ops) {
        const QJsonArray o = v.toArray();
        const QString kind = o.at(0).toString();
        const auto n = [&o](int i) { return o.at(i).toDouble(); };
        if (kind == QLatin1String("l")) {
            // rulings are pale on a tablet; e-ink needs them darker, and never thinner than a pixel
            g.setPen(QPen(grey(std::min(n(1), 185.0)), std::max(n(2), 1.0 / k), n(3) != 0 ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            g.setBrush(Qt::NoBrush);
            QPolygonF pl;
            for (int i = 4; i + 1 < o.size(); i += 2) pl << QPointF(n(i), n(i + 1));
            // straight rules look best on whole pixels
            g.setRenderHint(QPainter::Antialiasing, !(pl.size() == 2 && (pl[0].x() == pl[1].x() || pl[0].y() == pl[1].y())));
            g.drawPolyline(pl);
            g.setRenderHint(QPainter::Antialiasing, true);
        } else if (kind == QLatin1String("f")) {
            g.setPen(Qt::NoPen);
            g.setBrush(grey(n(1)));
            QPolygonF pl;
            for (int i = 2; i + 1 < o.size(); i += 2) pl << QPointF(n(i), n(i + 1));
            g.drawPolygon(pl);
        } else if (kind == QLatin1String("c") || kind == QLatin1String("o")) {
            const bool ring = kind == QLatin1String("o");
            const int at = ring ? 3 : 2;
            g.setPen(ring ? QPen(grey(std::min(n(1), 185.0)), std::max(n(2), 1.0 / k)) : QPen(Qt::NoPen));
            g.setBrush(ring ? QBrush(Qt::NoBrush) : QBrush(grey(std::min(n(1), 150.0))));
            const double r = std::max(n(at + 2), ring ? 0.0 : 1.2 / k);
            g.drawEllipse(QPointF(n(at), n(at + 1)), r, r);
        } else if (kind == QLatin1String("t")) {
            QFont f;
            f.setPixelSize(std::max(1, (int)std::lround(n(4))));
            f.setBold(n(5) != 0);
            g.setFont(f);
            g.setPen(grey(std::min(n(1), 140.0)));
            const QString text = o.at(7).toString();
            const double w = QFontMetricsF(f).horizontalAdvance(text);
            g.drawText(QPointF(n(2) - (n(6) == 1 ? w / 2 : n(6) == 2 ? w : 0), n(3)), text);
        } else if (kind == QLatin1String("b")) {
            const double pad = n(11);
            QTextDocument doc;
            const double h = layoutBox(doc, o);
            g.save();
            g.translate(n(2) + n(4) / 2, n(3) + h / 2);
            g.rotate(n(12) * 180 / M_PI);
            g.translate(-n(4) / 2, -h / 2);
            if (n(13) >= 0 || n(14) >= 0) {
                g.setPen(n(14) >= 0 ? QPen(grey(std::min(n(14), 170.0)), n(15)) : QPen(Qt::NoPen));
                g.setBrush(n(13) >= 0 ? QBrush(grey(std::max(n(13), 225.0))) : QBrush(Qt::NoBrush));
                g.drawRect(QRectF(0, 0, n(4), h));
            }
            g.translate(pad, pad);
            doc.drawContents(&g);
            g.restore();
        } else if (kind == QLatin1String("i")) {
            const QRectF r(n(2), n(3), n(4), n(5));
            const QString link = o.at(1).toString(), path = m_vault->resolve(link, m_file);
            const QSize want((int)std::ceil(r.width() * k / std::max(0.05, n(11))), (int)std::ceil(r.height() * k / std::max(0.05, n(12))));
            const QString key = path + QStringLiteral("|%1").arg(want.width());
            if (!m_images.contains(key)) {
                if (m_images.size() > 12) m_images.clear();
                QImageReader in(path);
                in.setAutoTransform(true);
                const QSize s = in.size();
                if (s.isValid() && s.width() > want.width() && want.width() > 0) in.setScaledSize(s.scaled(want, Qt::KeepAspectRatioByExpanding));
                m_images.insert(key, path.isEmpty() ? QImage() : in.read().convertToFormat(QImage::Format_ARGB32_Premultiplied));
            }
            const QImage img = m_images.value(key);
            if (img.isNull()) {
                placeholder(r, (path.isEmpty() ? QStringLiteral("Not synced yet: ") : QStringLiteral("Cannot show: ")) + link.section('/', -1));
                continue;
            }
            g.save();
            g.translate(r.center());
            g.rotate(n(6) * 180 / M_PI);
            g.scale(n(7) != 0 ? -1 : 1, n(8) != 0 ? -1 : 1);
            g.setOpacity(n(13));
            g.setRenderHint(QPainter::SmoothPixmapTransform, true);
            g.drawImage(QRectF(-r.width() / 2, -r.height() / 2, r.width(), r.height()), img,
                        QRectF(n(9) * img.width(), n(10) * img.height(), n(11) * img.width(), n(12) * img.height()));
            g.restore();
        } else if (kind == QLatin1String("p")) {
            const QRectF r(n(3), n(4), n(5), n(6));
            const QString link = o.at(1).toString(), path = m_vault->resolve(link, m_file);
            const int turn = (int)n(7) & 3;
            const QRect px = QRectF(r.x() * k, r.y() * k, r.width() * k, r.height() * k).toAlignedRect();
            const QSize upright = turn & 1 ? px.size().transposed() : px.size();
            // only the part in view, unless the page is turned
            const QRect part = turn ? QRect(QPoint(0, 0), upright) : clip.intersected(px).translated(-px.topLeft());
            QImage img = path.isEmpty() || part.isEmpty() ? QImage() : m_pdf->render(path, (int)n(2), upright, part);
            if (img.isNull()) {
                if (part.isEmpty() && !path.isEmpty()) continue;
                placeholder(QRectF(r.x() + r.width() * 0.15, r.y() + 40, r.width() * 0.7, 90),
                            (path.isEmpty() ? QStringLiteral("PDF not synced yet: ") : QStringLiteral("Cannot show this PDF page: ")) + link.section('/', -1));
                continue;
            }
            if (turn) img = img.transformed(QTransform().rotate(90 * turn));
            g.save();
            g.resetTransform();
            g.translate(-clip.topLeft());
            g.drawImage(px.topLeft() + (turn ? QPoint() : part.topLeft()), img);
            g.restore();
        } else if (kind == QLatin1String("h")) {
            placeholder(QRectF(n(1), n(2), n(3), n(4)), o.at(5).toString());
        }
    }
    Q_UNUSED(page);
}

void VaultNotebook::paint(const Page &p, float scale, QRect clip, uchar *ink, int stride) {
    const Paper &paper = paperOf(p);
    std::string id = p.id;
    if (!m_elements.count(id) && !p.copied_from.empty()) id = p.copied_from;
    const auto el = m_elements.find(id);
    QImage bg(clip.size(), QImage::Format_Grayscale8);
    bg.fill(255);
    {
        QPainter g(&bg);
        g.setRenderHint(QPainter::Antialiasing, true);
        g.translate(-clip.topLeft());
        g.scale(scale * kScale, scale * kScale);
        const QSize size((int)std::lround(p.width * scale), (int)std::lround(p.height * scale));
        drawOps(g, paper.ops, scale, size, clip);
        // dark paper is shown as white paper, its light ink as dark ink
        if (paper.dark) {
            g.end();
            bg.invertPixels();
            uchar darkest = 255;  // the paper itself, now the lightest grey: make it white
            for (int y = 0; y < bg.height(); y += 7)
                for (int x = 0; x < bg.width(); x += 7) darkest = std::min<uchar>(darkest, 255 - bg.constScanLine(y)[x]);
            for (int y = 0; y < bg.height(); y++) {
                uchar *row = bg.scanLine(y);
                for (int x = 0; x < bg.width(); x++) row[x] = (uchar)std::min(255, row[x] + darkest);
            }
            g.begin(&bg);
            g.setRenderHint(QPainter::Antialiasing, true);
            g.translate(-clip.topLeft());
            g.scale(scale * kScale, scale * kScale);
        }
        if (el != m_elements.end()) drawOps(g, el->second, scale, size, clip);
        g.setPen(QPen(grey(90), 2));
        for (const InkLink &l : m_links[p.id])
            g.drawLine(QPointF(l.box.left(), l.box.bottom() + 5), QPointF(l.box.right(), l.box.bottom() + 5));
    }
    multiplyInto(ink, stride, bg, clip.width(), clip.height());
}
