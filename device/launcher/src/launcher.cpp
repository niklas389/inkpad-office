#include "launcher.h"
#include "inkview_tasks.h"

#include <QDebug>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>

namespace {

struct Builtin { const char *id, *title, *path; };

// Stock apps (paths from /ebrmain/config/desktop/apps_db.json, firmware 6.11).
const Builtin kBuiltins[] = {
    {"koreader",       "KOReader",   "/mnt/ext1/applications/koreader.app"},
    {"planner",        "Planner",    "/mnt/ext1/applications/inkpad-planner.app"},
    {"pb.settings",    "Settings",   "/ebrmain/bin/settings.app"},
    {"pb.library",     "Library",    "/ebrmain/bin/explorer.app"},
    {"pb.browser",     "Browser",    "/ebrmain/bin/webbrowser.sh"},
    {"pb.gallery",     "Gallery",    "/ebrmain/bin/mediaexplorer.app"},
    {"pb.calendar",    "PB Calendar","/ebrmain/bin/calendar.app"},
    {"pb.notes",       "PB Notes",   "/ebrmain/bin/notes.app"},
    {"pb.dictionary",  "Dictionary", "/ebrmain/bin/Dictionary.app"},
    {"pb.calc",        "Calculator", "/ebrmain/bin/calc.app"},
    {"pb.music",       "Music",      "/ebrmain/bin/music_player.app"},
    {"pb.audiobooks",  "Audiobooks", "/ebrmain/bin/audio_books.app"},
    {"pb.chess",       "Chess",      "/ebrmain/bin/chess.app"},
    {"pb.sudoku",      "Sudoku",     "/ebrmain/bin/sudoku.app"},
};

const QStringList kDefaultDock = {"koreader", "planner", "pb.settings", "apps"};
const QStringList kDefaultGrid = {"pb.library", "pb.browser", "pb.gallery", "pb.dictionary"};

QString luaString(const QString &text, const QString &key)
{
    const QRegularExpression re(QStringLiteral("\\[\"%1\"\\]\\s*=\\s*\"((?:[^\"\\\\]|\\\\.)*)\"")
                                    .arg(QRegularExpression::escape(key)));
    const auto m = re.match(text);
    if (!m.hasMatch())
        return {};
    QString v = m.captured(1);
    v.replace(QStringLiteral("\\\""), QStringLiteral("\""));
    v.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
    v.replace(QStringLiteral("\\\\"), QStringLiteral("\\"));
    return v;
}

double luaNumber(const QString &text, const QString &key)
{
    const QRegularExpression re(QStringLiteral("\\[\"%1\"\\]\\s*=\\s*([0-9.eE+-]+)")
                                    .arg(QRegularExpression::escape(key)));
    const auto m = re.match(text);
    return m.hasMatch() ? m.captured(1).toDouble() : -1.0;
}

QString readText(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.read(4 * 1024 * 1024));
}

QStringList toStringList(const QJsonValue &v, const QStringList &fallback)
{
    if (!v.isArray())
        return fallback;
    QStringList out;
    for (const auto &e : v.toArray())
        if (e.isString())
            out << e.toString();
    return out;
}

// KOReader's partial MD5 (util.partialMD5): 1 KiB samples at offsets 0, 1 KiB,
// 4 KiB, 16 KiB, ... (1024 << 2i), until the end of the file.
QString partialMd5(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash md5(QCryptographicHash::Md5);
    for (int i = -1; i <= 10; ++i) {
        const qint64 offset = i < 0 ? 0 : (qint64(1024) << (2 * i));
        if (!f.seek(offset))
            break;
        const QByteArray sample = f.read(1024);
        if (sample.isEmpty())
            break;
        md5.addData(sample);
    }
    return QString::fromLatin1(md5.result().toHex());
}

} // namespace

Launcher::Launcher(QString configPath, QString root, QObject *parent)
    : QObject(parent), m_configPath(std::move(configPath)), m_root(std::move(root))
{
    reload();
    refreshReading();
}

void Launcher::discoverApps()
{
    m_apps.clear();
    for (const auto &b : kBuiltins)
        m_apps.insert(b.id, {{"id", b.id}, {"title", b.title}, {"path", b.path}});

    // Every executable entry in /mnt/ext1/applications (files and symlinks; KOReader's
    // folder is skipped because its launcher is koreader.app).
    const QDir dir(dev(QStringLiteral("/mnt/ext1/applications")));
    for (const QFileInfo &fi : dir.entryInfoList(QDir::Files, QDir::Name | QDir::IgnoreCase)) {
        if (!fi.fileName().endsWith(QLatin1String(".app")))
            continue;
        const QString path = QStringLiteral("/mnt/ext1/applications/") + fi.fileName();
        bool known = false;
        for (const auto &a : std::as_const(m_apps))
            known |= a.value("path").toString() == path;
        if (known)
            continue;
        const QString id = QStringLiteral("user.") + fi.completeBaseName();
        m_apps.insert(id, {{"id", id}, {"title", fi.completeBaseName()}, {"path", path}});
    }
    m_apps.insert("apps", {{"id", "apps"}, {"title", "All apps"}, {"special", true}});
}

void Launcher::reload()
{
    discoverApps();

    QJsonObject cfg;
    QFile f(dev(m_configPath));
    if (f.open(QIODevice::ReadOnly)) {
        QJsonParseError err;
        const auto doc = QJsonDocument::fromJson(f.readAll(), &err);
        if (doc.isObject())
            cfg = doc.object();
        else
            qWarning() << "config" << m_configPath << "invalid:" << err.errorString() << "- using defaults";
    } else {
        qInfo() << "no config at" << m_configPath << "- using defaults";
    }

    // Custom app entries: {"id": {"title": "...", "path": "...", "args": ["..."]}}
    const QJsonObject custom = cfg.value("apps").toObject();
    for (auto it = custom.begin(); it != custom.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        if (o.value("path").toString().isEmpty())
            continue;
        QVariantMap e{{"id", it.key()}, {"title", o.value("title").toString(it.key())},
                      {"path", o.value("path").toString()}};
        if (o.contains("args"))
            e.insert("args", toStringList(o.value("args"), {}));
        m_apps.insert(it.key(), e);
    }

    const QJsonObject grid = cfg.value("grid").toObject();
    m_columns = qBound(2, grid.value("columns").toInt(4), 6);
    QStringList gridIds = toStringList(grid.value("apps"), {});
    if (!grid.contains("apps")) {
        gridIds = kDefaultGrid;
        for (const auto &a : std::as_const(m_apps))
            if (a.value("id").toString().startsWith(QLatin1String("user.")))
                gridIds << a.value("id").toString();
    }
    const QStringList dockIds = toStringList(cfg.value("dock"), kDefaultDock);

    const QJsonObject widgets = cfg.value("widgets").toObject();
    m_showReading = widgets.value("continue_reading").toBool(true);
    const int days = widgets.value("calendar_days").toInt(1);
    m_calendarDays = (days == 2 || days == 7) ? days : 1;

    m_bottomInset = cfg.value("bottom_inset").toInt(-1);

    const QStringList hidden = toStringList(cfg.value("hidden"), {});
    m_showDate = cfg.value("show_date").toBool(false);
    m_bootApp = cfg.value("boot_app").toString();

    auto build = [this](const QStringList &ids) {
        QVariantList out;
        for (const QString &id : ids) {
            const QVariantMap e = appEntry(id);
            if (!e.isEmpty())
                out << e;
        }
        return out;
    };
    m_dock = build(dockIds);
    m_grid = build(gridIds);
    QStringList all;
    for (const auto &a : std::as_const(m_apps))
        if (!a.value("special").toBool() && !hidden.contains(a.value("id").toString()))
            all << a.value("id").toString();
    m_allApps = build(all);
    QStringList everything;
    for (const auto &a : std::as_const(m_apps))
        if (!a.value("special").toBool())
            everything << a.value("id").toString();
    m_allAppsWithHidden.clear();
    for (const QVariant &v : build(everything)) {
        QVariantMap e = v.toMap();
        e.insert("hidden", hidden.contains(e.value("id").toString()));
        m_allAppsWithHidden << e;
    }
    auto byTitle = [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("title").toString().compare(b.toMap().value("title").toString(),
                                                           Qt::CaseInsensitive) < 0;
    };
    std::sort(m_allAppsWithHidden.begin(), m_allAppsWithHidden.end(), byTitle);

    // Home page layout. "home": {"columns", "rows", "items": [{"widget"|"app", "col", "row",
    // "cols", "rows"}]}. Without it, the old keys (widgets, grid) give the default layout.
    const QJsonObject home = cfg.value("home").toObject();
    m_homeItems.clear();
    auto place = [this](QVariantMap e, int col, int row, int cols, int rows) {
        col = qBound(0, col, m_homeColumns - 1);
        row = qBound(0, row, m_homeRows - 1);
        e.insert("col", col);
        e.insert("row", row);
        e.insert("cols", qBound(1, cols, m_homeColumns - col));
        e.insert("rows", qBound(1, rows, m_homeRows - row));
        m_homeItems << e;
    };
    if (home.contains("items")) {
        m_homeColumns = qBound(1, home.value("columns").toInt(4), 8);
        m_homeRows = qBound(1, home.value("rows").toInt(6), 12);
        for (const auto &v : home.value("items").toArray()) {
            const QJsonObject o = v.toObject();
            QVariantMap e;
            if (o.contains("widget")) {
                const QString w = o.value("widget").toString();
                if (w != QLatin1String("continue_reading") && w != QLatin1String("calendar")
                    && w != QLatin1String("tasks")) {
                    qWarning() << "unknown widget" << w;
                    continue;
                }
                e.insert("widget", w);
            } else {
                e = appEntry(o.value("app").toString());
                if (e.isEmpty())
                    continue;
            }
            place(e, o.value("col").toInt(), o.value("row").toInt(),
                  o.value("cols").toInt(1), o.value("rows").toInt(1));
        }
    } else {
        m_homeColumns = m_columns;
        m_homeRows = 6;
        int row = 0;
        if (m_showReading)
            place({{"widget", "continue_reading"}}, 0, row++, m_homeColumns, 1);
        const int half = m_homeColumns / 2;
        place({{"widget", "calendar"}}, 0, row, qMax(1, half), 2);
        place({{"widget", "tasks"}}, qMax(1, half), row, m_homeColumns - qMax(1, half), 2);
        row += 2;
        int i = 0;
        for (const QVariant &v : std::as_const(m_grid)) {
            if (row + i / m_homeColumns >= m_homeRows)
                break;
            place(v.toMap(), i % m_homeColumns, row + i / m_homeColumns, 1, 1);
            ++i;
        }
    }
    std::sort(m_allApps.begin(), m_allApps.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("title").toString().compare(b.toMap().value("title").toString(),
                                                           Qt::CaseInsensitive) < 0;
    });
    qInfo() << "apps:" << m_apps.size() << "dock:" << m_dock.size() << "grid:" << m_grid.size();
    emit changed();
}

// An entry is shown only if its program exists (apps not installed are skipped).
QVariantMap Launcher::appEntry(const QString &id) const
{
    const QVariantMap e = m_apps.value(id);
    if (e.isEmpty()) {
        qWarning() << "unknown app id" << id;
        return {};
    }
    if (!e.value("special").toBool() && !QFileInfo::exists(dev(e.value("path").toString())))
        return {};
    return e;
}

void Launcher::refreshReading()
{
    QVariantMap r;
    const QString settings = readText(dev(QStringLiteral("/mnt/ext1/applications/koreader/settings.reader.lua")));
    const QString book = luaString(settings, QStringLiteral("lastfile"));
    if (!book.isEmpty() && QFileInfo::exists(dev(book))) {
        const QFileInfo fi(book);
        // Sidecar location follows KOReader's "Book metadata location" setting
        // (document_metadata_folder): "doc" next to the book (default), "dir" under
        // koreader/docsettings, "hash" under koreader/hashdocsettings.
        const QString kodata = QStringLiteral("/mnt/ext1/applications/koreader");
        const QString mode = luaString(settings, QStringLiteral("document_metadata_folder"));
        const QString file = QStringLiteral("metadata.") + fi.suffix().toLower() + QStringLiteral(".lua");
        const QString sdr = fi.completeBaseName() + QStringLiteral(".sdr/");
        QString sidecar;
        if (mode == QLatin1String("dir")) {
            sidecar = kodata + QStringLiteral("/docsettings") + fi.path() + QLatin1Char('/') + sdr + file;
        } else if (mode == QLatin1String("hash")) {
            const QString h = partialMd5(dev(book));
            sidecar = kodata + QStringLiteral("/hashdocsettings/") + h.left(2) + QLatin1Char('/') + h
                      + QStringLiteral(".sdr/") + file;
        } else {
            sidecar = fi.path() + QLatin1Char('/') + sdr + file;
        }
        const QString meta = readText(dev(sidecar));
        qInfo() << "metadata mode" << (mode.isEmpty() ? QStringLiteral("doc (default)") : mode)
                << "sidecar" << sidecar << (meta.isEmpty() ? "not found" : "found");
        QString title = luaString(meta, QStringLiteral("title"));
        if (title.isEmpty())
            title = fi.completeBaseName();
        double percent = luaNumber(meta, QStringLiteral("percent_finished"));
        if (percent < 0) {   // fallback: last page / page count
            const double page = luaNumber(meta, QStringLiteral("last_page"));
            double pages = luaNumber(meta, QStringLiteral("doc_pages"));
            if (pages <= 0)
                pages = luaNumber(meta, QStringLiteral("pages"));
            if (page > 0 && pages > 0)
                percent = qBound(0.0, page / pages, 1.0);
        }
        r = {{"path", book}, {"title", title}, {"author", luaString(meta, QStringLiteral("authors"))},
             {"percent", percent}};
    }
    if (r != m_reading) {
        m_reading = r;
        qInfo() << "continue reading:" << m_reading.value("path").toString()
                << m_reading.value("percent").toDouble();
        emit readingChanged();
    }
}

void Launcher::launch(const QString &id)
{
    const QVariantMap e = m_apps.value(id);
    if (e.isEmpty() || e.value("special").toBool())
        return;
    startApp(e.value("path").toString(), e.value("args").toStringList(), e.value("title").toString());
}

void Launcher::openLastBook()
{
    const QString book = m_reading.value("path").toString();
    if (book.isEmpty())
        return;
    startApp(QStringLiteral("/mnt/ext1/applications/koreader.app"), {book}, QStringLiteral("KOReader"));
}

void Launcher::startApp(const QString &path, const QStringList &args, const QString &title)
{
    const QByteArray p = path.toLocal8Bit();
    const QByteArray appname = QFileInfo(path).fileName().toLocal8Bit();
    qInfo() << "start" << path << args;
#ifdef INKPAD_DEVICE
    if (args.isEmpty()) {
        // Already running: bring it to the front instead of starting a second copy.
        const int task = FindTaskByAppName(appname.constData());
        if (task >= 0) {
            const int rc = SetActiveTask(task, 0);
            qInfo() << "  SetActiveTask" << task << "->" << rc;
            setStatus(QStringLiteral("Switched to %1").arg(title));
            return;
        }
        OpenBook(p.constData(), "", 0);
        qInfo() << "  OpenBook done";
    } else {
        QList<QByteArray> store{p};
        for (const QString &a : args)
            store << a.toLocal8Bit();
        QVector<char *> argv;
        for (QByteArray &b : store)
            argv << b.data();
        argv << nullptr;
        const QByteArray name = title.toLocal8Bit();
        const int rc = NewTask(p.constData(), argv.data(), appname.constData(), name.constData(), nullptr, 0);
        qInfo() << "  NewTask ->" << rc;
    }
#else
    Q_UNUSED(appname);
#endif
    setStatus(QStringLiteral("Starting %1").arg(title));
}

bool Launcher::isRunning(const QString &id) const
{
#ifdef INKPAD_DEVICE
    const QString path = m_apps.value(id).value("path").toString();
    if (path.isEmpty())
        return false;
    return FindTaskByAppName(QFileInfo(path).fileName().toLocal8Bit().constData()) >= 0;
#else
    Q_UNUSED(id);
    return false;
#endif
}

void Launcher::setStatus(const QString &s)
{
    m_status = s;
    emit statusChanged();
}

// Reads the config file, applies change, writes it back atomically. Other keys are
// kept; JSON formatting is not.
bool Launcher::editConfig(const std::function<void(QJsonObject &)> &change)
{
    QJsonObject cfg;
    QFile in(dev(m_configPath));
    if (in.open(QIODevice::ReadOnly)) {
        const QByteArray data = in.readAll();
        const auto doc = QJsonDocument::fromJson(data);
        if (!doc.isObject() && !data.trimmed().isEmpty()) {
            setStatus(QStringLiteral("Config file is invalid; not changed"));
            return false;
        }
        cfg = doc.object();
    }
    change(cfg);
    QSaveFile out(dev(m_configPath));
    if (!out.open(QIODevice::WriteOnly)) {
        setStatus(QStringLiteral("Cannot write config: %1").arg(out.errorString()));
        return false;
    }
    out.write(QJsonDocument(cfg).toJson(QJsonDocument::Indented));
    if (!out.commit()) {
        setStatus(QStringLiteral("Cannot write config: %1").arg(out.errorString()));
        return false;
    }
    reload();
    return true;
}

bool Launcher::setHidden(const QString &id, bool hidden)
{
    qInfo() << (hidden ? "hide" : "show") << id;
    return editConfig([&](QJsonObject &cfg) {
        QStringList list = toStringList(cfg.value("hidden"), {});
        list.removeAll(id);
        if (hidden)
            list << id;
        cfg.insert("hidden", QJsonArray::fromStringList(list));
    });
}

bool Launcher::setBootApp(const QString &id)
{
    qInfo() << "boot app ->" << id;
    const bool ok = editConfig([&](QJsonObject &cfg) { cfg.insert("boot_app", id); });
    if (ok)
        setStatus(id.isEmpty() ? QStringLiteral("No app at boot")
                               : QStringLiteral("%1 starts at boot").arg(title(id)));
    return ok;
}
