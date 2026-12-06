#include "launcher.h"
#include "inkview_tasks.h"

#include <QDebug>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <memory>
#include <functional>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QTimer>
#include <QUrl>

namespace {

struct Builtin { const char *id, *title, *path, *icon; const char *res = ""; };

// Stock apps (paths and theme icon names from /ebrmain/config/desktop/apps_db.json,
// firmware 6.11).
const Builtin kBuiltins[] = {
    {"koreader",       "KOReader",   "/mnt/ext1/applications/koreader.app", ""},
    {"planner",        "Planner",    "/mnt/ext1/applications/inkpad-planner.app", "", ":/launcher/icons/planner"},
    {"notes",          "InkPad Notes", "/mnt/ext1/applications/inkpad-notes.app", "", ":/launcher/icons/notes"},
    {"pb.settings",    "Settings",   "/ebrmain/bin/settings.app",      "desktop_app_settings"},
    {"pb.library",     "Library",    "/ebrmain/bin/explorer.app",      "desktop_app_library"},
    {"pb.browser",     "Browser",    "/ebrmain/bin/webbrowser.sh",     "desktop_app_webbrowser"},
    {"pb.gallery",     "Gallery",    "/ebrmain/bin/mediaexplorer.app", "desktop_app_gallery"},
    {"pb.calendar",    "PB Calendar","/ebrmain/bin/calendar.app",      "desktop_app_calendar"},
    {"pb.notes",       "PB Notes",   "/ebrmain/bin/notes.app",         "note"},
    {"pb.dictionary",  "Dictionary", "/ebrmain/bin/Dictionary.app",    "desktop_app_dictionary"},
    {"pb.calc",        "Calculator", "/ebrmain/bin/calc.app",          "desktop_app_calc"},
    {"pb.music",       "Music",      "/ebrmain/bin/music_player.app",  "desktop_app_music_player"},
    {"pb.audiobooks",  "Audiobooks", "/ebrmain/bin/audio_books.app",   "desktop_app_audio_books"},
    {"pb.chess",       "Chess",      "/ebrmain/bin/chess.app",         "desktop_app_chess"},
    {"pb.sudoku",      "Sudoku",     "/ebrmain/bin/sudoku.app",        "desktop_app_sudoku"},
};

// Default categories (PocketBook-style); used until the config has "categories".
const QList<QPair<QString, QStringList>> kDefaultCategories = {
    {"Reading",      {"koreader", "pb.library", "pb.dictionary", "pb.audiobooks", "pb.rssnews",
                      "pb.overdrive", "pb.onleihe"}},
    {"Productivity", {"planner", "notes", "pb.notes", "pb.enotes", "pb.calendar", "pb.calc"}},
    {"Media",        {"pb.gallery", "pb.music", "pb.browser", "pb.scribble", "pb.digital_frame",
                      "pb.painter"}},
    {"Games",        {"pb.chess", "pb.sudoku", "pb.klondike", "pb.snake"}},
    {"System",       {"pb.settings", "pb.cloud", "pb.dropbox", "pb.sendtopb"}},
};
const QString kOther = QStringLiteral("Other");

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

// apps_db.json conditional values: {"device": {...}, "partner": {...}, ...}. Unknown
// facts take the value a PocketBook-branded InkPad One (model 1030) would have.
QJsonValue resolveDbValue(const QJsonValue &v, const QHash<QString, QString> &facts, int depth = 0)
{
    if (!v.isObject() || depth > 8)
        return v;
    const QJsonObject o = v.toObject();
    for (auto it = o.begin(); it != o.end(); ++it) {
        if (it.key().startsWith('_'))
            continue;
        if (it.key() == QLatin1String("globalcfg")) {   // {"key": {"value": x, "default": y}}
            const QJsonObject g = it.value().toObject();
            if (!g.isEmpty())
                return resolveDbValue(g.begin().value().toObject().value("default"), facts, depth + 1);
            continue;
        }
        const QJsonObject choices = it.value().toObject();
        const QString fact = facts.value(it.key());
        const QJsonValue pick = choices.contains(fact) ? choices.value(fact) : choices.value("all");
        return resolveDbValue(pick, facts, depth + 1);
    }
    return {};
}

// "@Key" titles from /ebrmain/language/<lang>.txt ("@Key=Value", values may point to
// another @Key).
QString translate(const QString &key, const QHash<QString, QString> &lang)
{
    QString v = key;
    for (int i = 0; i < 4 && v.startsWith('@') && lang.contains(v); ++i)
        v = lang.value(v);
    return v.startsWith('@') ? v.mid(1).replace('_', ' ') : v;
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
        m_apps.insert(b.id, {{"id", b.id}, {"title", b.title}, {"path", b.path}, {"theme", b.icon}, {"res", b.res}});

    // Other stock apps from the system's app list (games, RSS News, Photo Frame, ...),
    // if their program exists and the list shows them on this device.
    {
        QFile db(dev(QStringLiteral("/ebrmain/config/desktop/apps_db.json")));
        QHash<QString, QString> lang;
        QFile lf(dev(QStringLiteral("/ebrmain/language/en.txt")));
        if (lf.open(QIODevice::ReadOnly)) {
            for (const QByteArray &line : lf.readAll().split('\n')) {
                const int eq = line.indexOf('=');
                if (line.startsWith('@') && eq > 1)
                    lang.insert(QString::fromUtf8(line.left(eq)), QString::fromUtf8(line.mid(eq + 1)).trimmed());
            }
        }
        const QHash<QString, QString> facts{{"device", "1030"}, {"partner", "pocketbook"},
                                            {"has_audio", "true"}, {"has_cloud", "true"},
                                            {"language", "en"}, {"localization", "WW"}};
        if (db.open(QIODevice::ReadOnly)) {
            const QJsonObject apps = QJsonDocument::fromJson(db.readAll()).object().value("applications").toObject();
            for (auto it = apps.begin(); it != apps.end(); ++it) {
                if (!it.value().isObject())
                    continue;
                const QJsonObject a = it.value().toObject();
                const QString path = resolveDbValue(a.value("path"), facts).toString();
                const QString visible = resolveDbValue(a.value("visible"), facts).toString("1");
                if (path.isEmpty() || visible == QLatin1String("0") || !QFileInfo::exists(dev(path)))
                    continue;
                bool known = false;
                for (const auto &e : std::as_const(m_apps))
                    known |= e.value("path").toString() == path;
                if (known)
                    continue;
                QString key = it.key();
                if (key.startsWith(QLatin1String("PB_")))
                    key = key.mid(3);
                const QString id = QStringLiteral("pb.") + key.toLower();
                QVariantMap e{{"id", id},
                              {"title", translate(resolveDbValue(a.value("title"), facts).toString(), lang)},
                              {"path", path},
                              {"theme", resolveDbValue(a.value("icon"), facts).toString()}};
                const QJsonValue param = resolveDbValue(a.value("param"), facts);
                if (param.isString() && !param.toString().isEmpty())
                    e.insert("args", QStringList{param.toString()});
                else if (param.isArray())
                    e.insert("args", toStringList(param, {}));
                m_apps.insert(id, e);
            }
        }
    }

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
    m_apps.insert("apps", {{"id", "apps"}, {"title", "All apps"}, {"special", true},
                           {"theme", "desktop_app_apps"}});   // stock "Applications" icon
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
    m_widgetOptions = widgets.toVariantMap();

    m_bottomInset = cfg.value("bottom_inset").toInt(-1);

    const QStringList hidden = toStringList(cfg.value("hidden"), {});
    m_showDate = cfg.value("show_date").toBool(false);
    m_bootApp = cfg.value("boot_app").toString();

    // Icons: {"id": {"normal": "/path.png", "pressed": "/path.png"}} or {"id": "/path.png"}.
    {
        QMutexLocker lock(&m_iconMutex);
        m_iconFiles.clear();
        const QJsonObject icons = cfg.value("icons").toObject();
        for (auto it = icons.begin(); it != icons.end(); ++it) {
            const QJsonValue v = it.value();
            if (v.isString())
                m_iconFiles.insert(it.key(), {v.toString(), {}});
            else
                m_iconFiles.insert(it.key(), {v.toObject().value("normal").toString(),
                                              v.toObject().value("pressed").toString()});
        }
        ++m_iconRev;
    }

    auto build = [this](const QStringList &ids) {
        QVariantList out;
        for (const QString &id : ids) {
            const QVariantMap e = appEntry(id);
            if (!e.isEmpty())
                out << decorate(e);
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

    // Categories: [{"name": "...", "apps": ["id", ...]}]; visible apps only, sorted by title.
    QList<QPair<QString, QStringList>> cats;
    if (cfg.value("categories").isArray()) {
        for (const auto &v : cfg.value("categories").toArray()) {
            const QJsonObject o = v.toObject();
            const QString name = o.value("name").toString().trimmed();
            if (!name.isEmpty() && name != kOther)
                cats << qMakePair(name, toStringList(o.value("apps"), {}));
        }
    } else {
        cats = kDefaultCategories;
    }
    m_categories.clear();
    QSet<QString> placed;
    auto catEntries = [&](const QStringList &ids) {
        QVariantList out;
        for (const QVariant &v : std::as_const(m_allApps)) {
            const QString id = v.toMap().value("id").toString();
            if (ids.contains(id) && !placed.contains(id)) {
                out << v;
                placed.insert(id);
            }
        }
        return out;
    };
    for (const auto &c : std::as_const(cats))
        m_categories << QVariantMap{{"name", c.first}, {"apps", catEntries(c.second)}};
    QStringList rest;
    for (const QVariant &v : std::as_const(m_allApps))
        rest << v.toMap().value("id").toString();
    const QVariantList other = catEntries(rest);
    if (!other.isEmpty())
        m_categories << QVariantMap{{"name", kOther}, {"apps", other}};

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
                static const QStringList known{"continue_reading", "calendar", "tasks", "notes",
                                               "clock_analog", "clock_digital", "weather"};
                if (!known.contains(w)) {
                    qWarning() << "unknown widget" << w;
                    continue;
                }
                e.insert("widget", w);
            } else {
                e = appEntry(o.value("app").toString());
                if (e.isEmpty())
                    continue;
                e = decorate(e);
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
    // Older configs name these apps by file (before they became built-ins).
    static const QHash<QString, QString> aliases{{"user.inkpad-notes", "notes"},
                                                 {"user.inkpad-planner", "planner"}};
    const QVariantMap e = m_apps.value(aliases.value(id, id));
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
    refreshNotebooks();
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
    const QVariantMap e = appEntry(id);
    if (e.isEmpty() || e.value("special").toBool())
        return;
    startApp(e.value("path").toString(), e.value("args").toStringList(), e.value("title").toString());
}

void Launcher::startWithArgs(const QString &id, const QStringList &args, bool takeover)
{
    const QVariantMap e = appEntry(id);
    if (e.isEmpty())
        return;
    const QString path = e.value("path").toString(), title = e.value("title").toString();
    if (isRunning(id)) {
        // M5: NewTask does nothing for an app that is already running (taps on widget
        // items seemed dead on the device), so its options would be lost. The planner
        // quits when asked over its single-instance socket; then start it anew. Other
        // apps are only brought to the front.
        auto *sock = new QLocalSocket(this);
        sock->connectToServer(QStringLiteral("inkpad-") + id);
        if (!takeover || !sock->waitForConnected(500)) {
            qInfo() << "  running, no hand-over:" << id;
            sock->deleteLater();
            launch(id);
            return;
        }
        sock->write("quit\n");
        sock->waitForBytesWritten(500);
        sock->disconnectFromServer();
        sock->deleteLater();
        qInfo() << "  asked running" << id << "to quit";
        auto *wait = new QTimer(this);
        auto tries = std::make_shared<int>(0);
        connect(wait, &QTimer::timeout, this, [=] {
            if (isRunning(id) && ++*tries < 25)
                return;
            wait->deleteLater();
            if (isRunning(id)) {
                qWarning() << "  still running after quit request; bringing it to the front";
                launch(id);
            } else {
                startApp(path, args, title);
            }
        });
        wait->start(200);
        return;
    }
    startApp(path, args, title);
}

void Launcher::openPlanner(const QString &view, const QDate &date)
{
    QStringList args{QStringLiteral("--view"), view};
    if (date.isValid())
        args << QStringLiteral("--date") << date.toString(Qt::ISODate);
    // The planner (76b2aa6) makes a running copy quit, so a new start always applies its options.
    startWithArgs(QStringLiteral("planner"), args, true);
}

void Launcher::openPlannerEvent(const QString &uid, const QDate &date)
{
    QStringList args{QStringLiteral("--view"), QStringLiteral("day")};
    if (date.isValid())
        args << QStringLiteral("--date") << date.toString(Qt::ISODate);
    if (!uid.isEmpty())
        args << QStringLiteral("--event") << uid;
    startWithArgs(QStringLiteral("planner"), args, true);
}

void Launcher::openPlannerTask(const QString &taskId)
{
    startWithArgs(QStringLiteral("planner"), {QStringLiteral("--view"), QStringLiteral("tasks"),
                                              QStringLiteral("--task"), taskId}, true);
}

void Launcher::openNotebook(const QString &path)
{
    startWithArgs(QStringLiteral("notes"), {QStringLiteral("--open"), path}, true);
}

void Launcher::newNotebook()
{
    startWithArgs(QStringLiteral("notes"), {QStringLiteral("--new")}, true);
}

// Notebooks: directories under /mnt/ext1/Notes with notebook.json (nested folders allowed;
// the top-level Export/ holds PDF exports).
void Launcher::refreshNotebooks()
{
    const QString base = QStringLiteral("/mnt/ext1/Notes");
    QVariantList out;
    std::function<void(const QString &, int)> scan = [&](const QString &dir, int depth) {
        const QFileInfoList entries = QDir(dev(dir)).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QFileInfo &fi : entries) {
            const QString path = dir + QLatin1Char('/') + fi.fileName();
            if (depth == 0 && fi.fileName() == QLatin1String("Export"))
                continue;
            QFile f(fi.absoluteFilePath() + QStringLiteral("/notebook.json"));
            if (f.open(QIODevice::ReadOnly)) {
                const QJsonObject o = QJsonDocument::fromJson(f.read(1 << 20)).object();
                QString folder = dir.mid(base.size() + 1);
                const QString thumb = fi.absoluteFilePath() + QStringLiteral("/thumb.png");
                out << QVariantMap{
                    {"title", o.value("title").toString(fi.fileName())},
                    {"path", path},
                    {"folder", folder},
                    {"modified", o.value("modified_ms").toDouble(QFileInfo(f).lastModified().toMSecsSinceEpoch())},
                    {"pages", o.value("pages").toArray().size()},
                    {"thumb", QFileInfo::exists(thumb) ? QUrl::fromLocalFile(thumb).toString()
                                                         + QStringLiteral("?") + QString::number(QFileInfo(thumb).lastModified().toSecsSinceEpoch())
                                                       : QString()},
                };
            } else if (depth < 8) {
                scan(path, depth + 1);
            }
        }
    };
    scan(base, 0);
    std::sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("modified").toDouble() > b.toMap().value("modified").toDouble();
    });
    if (out != m_notebooks) {
        m_notebooks = out;
        emit notebooksChanged();
    }
}

bool Launcher::saveHome(int columns, int rows, const QVariantList &items)
{
    QJsonArray arr;
    for (const QVariant &v : items) {
        const QVariantMap m = v.toMap();
        QJsonObject o;
        if (m.contains("widget"))
            o.insert("widget", m.value("widget").toString());
        else
            o.insert("app", m.value("id").toString());
        o.insert("col", m.value("col").toInt());
        o.insert("row", m.value("row").toInt());
        o.insert("cols", m.value("cols").toInt());
        o.insert("rows", m.value("rows").toInt());
        arr.append(o);
    }
    qInfo() << "home layout ->" << columns << "x" << rows << arr.size() << "items";
    const bool ok = editConfig([&](QJsonObject &cfg) {
        cfg.insert("home", QJsonObject{{"columns", qBound(1, columns, 8)}, {"rows", qBound(1, rows, 12)}, {"items", arr}});
    });
    if (ok)
        qInfo() << "home screen saved";
    else
        setStatus(QStringLiteral("Could not save the home screen"));
    return ok;
}

bool Launcher::setWeather(const QString &name, double latitude, double longitude, const QString &units)
{
    qInfo() << "weather place ->" << name << units;
    return editConfig([&](QJsonObject &cfg) {
        QJsonObject w = cfg.value("weather").toObject();
        if (!name.isEmpty()) {
            w.insert("name", name);
            w.insert("latitude", latitude);
            w.insert("longitude", longitude);
        }
        w.insert("units", units == QLatin1String("fahrenheit") ? "fahrenheit" : "celsius");
        cfg.insert("weather", w);
    });
}

bool Launcher::setDock(const QStringList &ids)
{
    qInfo() << "dock ->" << ids;
    const bool ok = editConfig([&](QJsonObject &cfg) { cfg.insert("dock", QJsonArray::fromStringList(ids)); });
    if (!ok)
        setStatus(QStringLiteral("Could not save the dock"));
    return ok;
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
    if (!QFileInfo::exists(dev(path))) {
        setStatus(QStringLiteral("%1 is not installed (%2)").arg(title, path));
        return;
    }
#ifdef INKPAD_DEVICE
    if (args.isEmpty()) {
        // Already running: bring it to the front instead of starting a second copy.
        const int task = FindTaskByAppName(appname.constData());
        if (task >= 0) {
            const int rc = SetActiveTask(task, 0);
            qInfo() << "  SetActiveTask" << task << "->" << rc;
            qInfo() << "  switched to" << title;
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
        // M6.2: TASK_MAKEACTIVE (0x80, value from monitor.app's flag table). Without it the
        // app starts in the background (log: register_task ... []), so taps seemed to do nothing.
        const int rc = NewTask(p.constData(), argv.data(), appname.constData(), name.constData(), nullptr, 0x80);
        qInfo() << "  NewTask ->" << rc;
        if (rc < 0)
            setStatus(QStringLiteral("Could not start %1 (error %2)").arg(title).arg(rc));
    }
#else
    Q_UNUSED(appname);
#endif
#ifdef INKPAD_DEVICE
    // (errors from NewTask are reported above)
#endif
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

// M5: the status line is only for problems and short hints; it clears itself.
void Launcher::setStatus(const QString &s)
{
    qInfo().noquote() << "status:" << s;
    m_status = s;
    emit statusChanged();
    if (!m_statusTimer) {
        m_statusTimer = new QTimer(this);
        m_statusTimer->setSingleShot(true);
        connect(m_statusTimer, &QTimer::timeout, this, [this] {
            m_status.clear();
            emit statusChanged();
        });
    }
    m_statusTimer->start(s.isEmpty() ? 0 : 8000);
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

bool Launcher::setWidgetOption(const QString &key, const QVariant &value)
{
    qInfo() << "widget option" << key << "->" << value;
    return editConfig([&](QJsonObject &cfg) {
        QJsonObject w = cfg.value("widgets").toObject();
        w.insert(key, QJsonValue::fromVariant(value));
        cfg.insert("widgets", w);
    });
}

bool Launcher::setCalendarDays(int days)
{
    if (days != 1 && days != 2 && days != 7)
        return false;
    return editConfig([&](QJsonObject &cfg) {
        QJsonObject w = cfg.value("widgets").toObject();
        w.insert("calendar_days", days);
        cfg.insert("widgets", w);
    });
}

QStringList Launcher::categoryNames() const
{
    QStringList out;
    for (const QVariant &v : m_categories)
        if (v.toMap().value("name").toString() != kOther)
            out << v.toMap().value("name").toString();
    return out;
}

QVariantMap Launcher::decorate(QVariantMap e) const
{
    const QString id = e.value("id").toString();
    const bool custom = m_iconFiles.contains(id) && !m_iconFiles.value(id).first.isEmpty();
    bool theme = !e.value("res").toString().isEmpty();   // icon shipped with the launcher
#ifdef INKPAD_DEVICE
    theme = theme || !e.value("theme").toString().isEmpty();
#endif
    e.insert("hasIcon", custom || theme);
    e.insert("customIcon", custom);
    e.insert("iconRev", m_iconRev);
    return e;
}

QImage Launcher::themeIcon(const QString &name)
{
    if (m_themeCache.contains(name))
        return m_themeCache.value(name);
    QImage img;
#ifdef INKPAD_DEVICE
    const ibitmap *bm = GetResource(name.toLatin1().constData(), nullptr);
    if (bm && bm->width > 0 && bm->height > 0) {
        qInfo() << "theme icon" << name << bm->width << "x" << bm->height << "depth" << bm->depth
                << "scanline" << bm->scanline;
        const int w = bm->width, h = bm->height;
        if (bm->depth == 8 || bm->depth == 4 || bm->depth == 2 || bm->depth == 1) {
            img = QImage(w, h, QImage::Format_Grayscale8);
            const int d = bm->depth, max = (1 << d) - 1;
            for (int y = 0; y < h; ++y) {
                const unsigned char *row = bm->data + y * bm->scanline;
                uchar *out = img.scanLine(y);
                for (int x = 0; x < w; ++x) {
                    const int bit = x * d;
                    const int v = (row[bit / 8] >> (8 - d - bit % 8)) & max;
                    out[x] = uchar(v * 255 / max);
                }
            }
        } else if (bm->depth == 24) {
            img = QImage(bm->data, w, h, bm->scanline, QImage::Format_BGR888).copy();
        } else if (bm->depth == 32) {
            img = QImage(bm->data, w, h, bm->scanline, QImage::Format_ARGB32).copy();
        } else {
            qWarning() << "theme icon" << name << "unsupported depth" << bm->depth;
        }
    }
#endif
    m_themeCache.insert(name, img);
    return img;
}

QImage Launcher::icon(const QString &id, bool pressed)
{
    QString normal, pressedFile;
    {
        QMutexLocker lock(&m_iconMutex);
        normal = m_iconFiles.value(id).first;
        pressedFile = m_iconFiles.value(id).second;
    }
    if (!normal.isEmpty()) {
        QImage img(dev(pressed && !pressedFile.isEmpty() ? pressedFile : normal));
        if (!img.isNull())
            return img;
    }
    const QString res = m_apps.value(id).value("res").toString();
    if (!res.isEmpty()) {
        QImage img(res + (pressed ? QStringLiteral("_pressed.png") : QStringLiteral(".png")));
        if (!img.isNull())
            return img;
    }
    const QString theme = m_apps.value(id).value("theme").toString();
    if (theme.isEmpty())
        return {};
    if (pressed) {   // theme convention: <name>_f is the focused (pressed) variant
        const QImage f = themeIcon(theme + QStringLiteral("_f"));
        if (!f.isNull())
            return f;
    }
    return themeIcon(theme);
}

static bool isPressedVariant(const QString &base)
{
    return base.endsWith(QLatin1String("_pressed")) || base.endsWith(QLatin1String("-pressed"))
        || base.endsWith(QLatin1String("_f"));
}

QStringList Launcher::iconFiles() const
{
    QStringList out;
    const QDir dir(dev(iconDir()));
    for (const QFileInfo &fi : dir.entryInfoList({"*.png", "*.PNG", "*.bmp", "*.BMP"}, QDir::Files, QDir::Name | QDir::IgnoreCase))
        if (!isPressedVariant(fi.completeBaseName()))
            out << fi.fileName();
    return out;
}

QString Launcher::iconUrl(const QString &file) const
{
    return QUrl::fromLocalFile(dev(iconDir() + "/" + file)).toString();
}

// file: a name in iconDir. Its pressed variant is <base>_pressed.png, <base>-pressed.png
// or <base>_f.png next to it.
bool Launcher::setIcon(const QString &id, const QString &file)
{
    qInfo() << "icon" << id << "->" << file;
    QJsonValue value;
    if (!file.isEmpty()) {
        const QString base = QFileInfo(file).completeBaseName();
        QJsonObject o{{"normal", iconDir() + "/" + file}};
        // Pressed variant: same extension first, then the other supported one.
        const QString ext = QFileInfo(file).suffix();
        QStringList exts{ext};
        for (const QString &e : {QStringLiteral("png"), QStringLiteral("bmp")})
            if (e.compare(ext, Qt::CaseInsensitive) != 0)
                exts << e;
        bool found = false;
        for (const char *suffix : {"_pressed", "-pressed", "_f"}) {
            for (const QString &e : std::as_const(exts)) {
                const QString p = iconDir() + "/" + base + QLatin1String(suffix) + "." + e;
                if (QFileInfo::exists(dev(p))) {
                    o.insert("pressed", p);
                    found = true;
                    break;
                }
            }
            if (found)
                break;
        }
        value = o;
    }
    return editConfig([&](QJsonObject &cfg) {
        QJsonObject icons = cfg.value("icons").toObject();
        if (value.isUndefined())
            icons.remove(id);
        else
            icons.insert(id, value);
        cfg.insert("icons", icons);
    });
}

bool Launcher::setCategory(const QString &id, const QString &category)
{
    const QString name = category.trimmed();
    qInfo() << "category" << id << "->" << name;
    // Start from the categories in use (defaults included) so they are kept.
    QList<QPair<QString, QStringList>> cats;
    for (const QVariant &v : std::as_const(m_categories)) {
        const QVariantMap c = v.toMap();
        if (c.value("name").toString() == kOther)
            continue;
        QStringList ids;
        for (const QVariant &a : c.value("apps").toList())
            ids << a.toMap().value("id").toString();
        cats << qMakePair(c.value("name").toString(), ids);
    }
    for (auto &c : cats)
        c.second.removeAll(id);
    if (!name.isEmpty() && name != kOther) {
        auto it = std::find_if(cats.begin(), cats.end(), [&](const auto &c) { return c.first == name; });
        if (it == cats.end())
            cats << qMakePair(name, QStringList{id});
        else
            it->second << id;
    }
    return editConfig([&](QJsonObject &cfg) {
        // Keep hidden apps that the visible list above does not contain.
        // Apps not visible now (hidden or not installed) keep their category: take them
        // from the config's categories, or from the defaults if it has none.
        QList<QPair<QString, QStringList>> old;
        if (cfg.value("categories").isArray()) {
            for (const auto &v : cfg.value("categories").toArray())
                old << qMakePair(v.toObject().value("name").toString(),
                                 toStringList(v.toObject().value("apps"), {}));
        } else {
            old = kDefaultCategories;
        }
        QJsonArray arr;
        for (const auto &c : std::as_const(cats)) {
            QStringList ids = c.second;
            for (const auto &o : std::as_const(old))
                if (o.first == c.first)
                    for (const QString &h : o.second)
                        if (h != id && !ids.contains(h) && appEntry(h).isEmpty())
                            ids << h;
            arr.append(QJsonObject{{"name", c.first}, {"apps", QJsonArray::fromStringList(ids)}});
        }
        cfg.insert("categories", arr);
    });
}
