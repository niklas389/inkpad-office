// InkPad launcher: replaces the stock home screen. monitor.app starts it from
// /mnt/ext1/system/bin/bookshelf.app (see docs/home-screen.md). Start-up sequence as
// in docs/phase0.md.

#include "launcher.h"
#include "inkview_tasks.h"
#include "diag.h"
#include "planner/calendarstore.h"
#include "planner/taskstore.h"
#include "weather.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QMutex>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickImageProvider>
#include <QQuickWindow>
#include <QScreen>
#include <QStyleHints>
#include <QPointingDevice>
#include <QTouchEvent>
#ifndef INKPAD_DEVICE
#include <qpa/qwindowsysteminterface.h>
#endif
#include <QMouseEvent>
#include <QTimer>

#include <functional>
#include <memory>

#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

static const char kStockHome[] = "/ebrmain/bin/bookshelf.app";

static QtMessageHandler g_platformHandler = nullptr;
static QMutex g_logMutex;

static void logHandler(QtMsgType type, const QMessageLogContext &ctx, const QString &msg)
{
    static thread_local bool inPlatform = false;
    if (inPlatform)
        return;
    if (g_platformHandler) {
        inPlatform = true;
        g_platformHandler(type, ctx, msg);
        inPlatform = false;
    }
    QMutexLocker lock(&g_logMutex);
    const QByteArray line =
        (QDateTime::currentDateTime().toString(Qt::ISODateWithMs) + ' ' + msg + '\n').toUtf8();
    ssize_t r = write(STDERR_FILENO, line.constData(), line.size());
    (void)r;
}

// Appends stdout and stderr to the log file; starts it afresh above 512 KB. Called at
// start and when home comes back, so a deleted log returns and a long run stays small.
static void openLog(const QString &path)
{
    const bool truncate = QFileInfo(path).size() > 512 * 1024;
    const int fd = open(path.toLocal8Bit().constData(),
                        O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | (truncate ? O_TRUNC : 0), 0644);
    if (fd < 0)
        return;
    dup2(fd, STDOUT_FILENO);
    dup2(fd, STDERR_FILENO);
    close(fd);
}

// "debug_log": true in the launcher config. Read before QGuiApplication exists, so
// a change needs "Restart launcher".
static bool debugLogEnabled(const QString &configFile)
{
    QFile f(configFile);
    return f.open(QIODevice::ReadOnly)
        && QJsonDocument::fromJson(f.readAll()).object().value(QLatin1String("debug_log")).toBool();
}

// Log fatal signals before dying (async-signal-safe: write only), then re-raise.
static void fatalSignal(int sig)
{
    char msg[] = "!!!! launcher: fatal signal   \n";
    msg[sizeof msg - 4] = char('0' + sig / 10);
    msg[sizeof msg - 3] = char('0' + sig % 10);
    ssize_t r = write(STDERR_FILENO, msg, sizeof msg - 1);
    (void)r;
    signal(sig, SIG_DFL);
    raise(sig);
}

// Hand over to the stock home screen with the original arguments. Never returns on success.
[[noreturn]] static void execStock(char *argv[], const char *why)
{
    qWarning() << "handing over to stock home screen:" << why;
    if (access(kStockHome, X_OK) == 0) {
        argv[0] = const_cast<char *>(kStockHome);
        execv(kStockHome, argv);
    }
    qCritical() << "exec of stock home screen failed";
    _exit(1);
}

// Crash-loop guard: returns true if the launcher started 3 times within 2 minutes
// without staying up for 30 s. The start list is cleared after 30 s of running.
static bool tooManyStarts(const QString &file)
{
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    QList<qint64> starts;
    QFile f(file);
    if (f.open(QIODevice::ReadOnly)) {
        for (const QByteArray &l : f.readAll().split('\n'))
            if (const qint64 t = l.trimmed().toLongLong(); t > now - 120 && t <= now)
                starts << t;
        f.close();
    }
    const bool loop = starts.size() >= 3;
    starts << now;
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        for (qint64 t : starts)
            f.write(QByteArray::number(t) + '\n');
    return loop;
}

// Pressed icons are a light square with a dark circle. Make the light area
// connected to the image border transparent, so the corners do not show on
// a dark tile (the All apps button in its "Home" state).
static QImage clearOuterBackground(const QImage &src)
{
    QImage img = src.convertToFormat(QImage::Format_ARGB32);
    const int w = img.width(), h = img.height();
    if (w == 0 || h == 0)
        return img;
    auto light = [&](int x, int y) {
        const QRgb c = img.pixel(x, y);
        return qAlpha(c) > 0 && qGray(c) >= 160;
    };
    QList<QPoint> stack;
    for (int x = 0; x < w; ++x) { stack << QPoint(x, 0) << QPoint(x, h - 1); }
    for (int y = 0; y < h; ++y) { stack << QPoint(0, y) << QPoint(w - 1, y); }
    while (!stack.isEmpty()) {
        const QPoint p = stack.takeLast();
        if (p.x() < 0 || p.y() < 0 || p.x() >= w || p.y() >= h)
            continue;
        const QRgb c = img.pixel(p);
        if (qAlpha(c) == 0)
            continue;
        if (!light(p.x(), p.y())) {
            // Anti-aliased edge of the circle: grey = white blended with black.
            // Turn it into partly transparent black, so no light ring remains.
            const int g = qGray(c);
            if (g > 24)
                img.setPixel(p, qRgba(0, 0, 0, 255 - g));
            continue;
        }
        img.setPixel(p, qRgba(0, 0, 0, 0));
        stack << QPoint(p.x() + 1, p.y()) << QPoint(p.x() - 1, p.y())
              << QPoint(p.x(), p.y() + 1) << QPoint(p.x(), p.y() - 1);
    }
    return img;
}

// image://icons/<app id>/normal|pressed?<rev>
class IconProvider : public QQuickImageProvider
{
public:
    explicit IconProvider(Launcher *l) : QQuickImageProvider(QQuickImageProvider::Image), m_l(l) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requested) override
    {
        const QString path = id.section('?', 0, 0);
        const QString app = path.section('/', 0, -2);
        const bool pressed = path.endsWith(QLatin1String("/pressed"));
        QImage img = m_l->icon(app, pressed);
        if (pressed && !img.isNull())
            img = clearOuterBackground(img);
        if (!img.isNull() && requested.isValid())
            img = img.scaled(requested, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        if (size)
            *size = img.size();
        return img;
    }

private:
    Launcher *m_l;
};

int main(int argc, char *argv[])
{
    // LAUNCHER_ROOT: prefix for all device paths (tests on a PC with a copy of /mnt/ext1).
    const QString root = qEnvironmentVariable("LAUNCHER_ROOT");
    const QString dataDir = root + QStringLiteral("/mnt/ext1/system/inkpad-launcher");
    QDir().mkpath(dataDir);

    const QString logPath = dataDir + QStringLiteral("/launcher.log");
    openLog(logPath);
    qInstallMessageHandler(logHandler);
    // Diagnostics (InkView events, task in front, monitor and kernel log) wake the
    // processor every second and write to the flash: off unless asked for.
    const QString configFile = QStringLiteral("/mnt/ext1/system/config/inkpad-launcher.json");
    const bool debugLog = debugLogEnabled(root + configFile);

    QStringList args;
    for (int i = 1; i < argc; ++i)
        args << QString::fromLocal8Bit(argv[i]);
    qInfo() << "---- launcher start, pid" << getpid() << "ppid" << getppid() << "uid" << getuid()
            << "args" << args << "debug_log" << debugLog;   // monitor passes -i at boot; unknown arguments are ignored

    if (QFileInfo::exists(dataDir + QStringLiteral("/disable"))) {
        // M1.6: log the stock home's kernel messages and processes for comparison.
        if (debugLog)
            diagForkLogger((dataDir + QStringLiteral("/stock-diag.log")).toLocal8Bit().constData(), 180);
        execStock(argv, "disable file present");
    }
    const QString startsFile = dataDir + QStringLiteral("/starts");
    if (tooManyStarts(startsFile))
        execStock(argv, "3 starts within 2 minutes");

    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "pocketbook2");
    qputenv("QSG_RENDER_LOOP", "threaded");
    // Log the InkView events the platform plugin receives ("Handle event type N"),
    // to see what the home gesture sends. Diagnostic for M1.
    if (debugLog && !qEnvironmentVariableIsSet("QT_LOGGING_RULES"))
        qputenv("QT_LOGGING_RULES", "qt.qpa.*=true");
    QCoreApplication::setSetuidAllowed(true);
    QCoreApplication::addLibraryPath(QStringLiteral("/ebrmain/plugins"));
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);

    QGuiApplication app(argc, argv);
    // M5: a finger tap on the E-Ink touch screen moves a few pixels; with Qt's default
    // (about 10 px) lists in the widgets took taps as drags, so taps on events and tasks
    // did nothing. Lists scroll only after a clear drag.
    QGuiApplication::styleHints()->setStartDragDistance(qEnvironmentVariableIntegerValue("LAUNCHER_DRAG").value_or(48));
    g_platformHandler = qInstallMessageHandler(logHandler);
    // The environment variable did not take effect on the device (M1.1); set the rules
    // directly so the plugin's "Handle event type N" lines reach the log.
    if (debugLog)
        QLoggingCategory::setFilterRules(QStringLiteral("qt.qpa.*=true"));
    qInfo() << "platform" << QGuiApplication::platformName();

#ifdef INKPAD_DEVICE
    if (debugLog) {
        // Diagnostic (M1.2): log every change of the task in front, to see whether monitor
        // switches to the launcher's task on the home gesture.
        auto *taskPoll = new QTimer(&app);
        QObject::connect(taskPoll, &QTimer::timeout, [] {
            static int last = -2;
            int active = -1, sub = -1;
            GetActiveTask(&active, &sub);
            if (active != last) {
                qInfo() << "active task" << active << "own task" << GetCurrentTask();
                last = active;
            }
        });
        taskPoll->start(1000);

        // Diagnostic (M1.4, kept in M1.5): mirror monitor's own log (/tmp/monitor.tlog: task switches,
        // "Task N initialized", cleanups) and its kernel log lines ("set_active_task_internal")
        // into the launcher's folder, to see where the home gesture stops.
        const QString tlogCopy = dataDir + QStringLiteral("/monitor.tlog");
        if (QFileInfo(tlogCopy).size() > 1024 * 1024)
            QFile::remove(tlogCopy);
        const int kmsg = open("/dev/kmsg", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (kmsg < 0)
            qInfo() << "kmsg: cannot open:" << strerror(errno);
        // M1.6: read the whole ring buffer (from boot), not only new records.
        auto *mirror = new QTimer(&app);
        QObject::connect(mirror, &QTimer::timeout, [tlogCopy, kmsg] {
            static qint64 offset = -1;
            QFile src(QStringLiteral("/tmp/monitor.tlog"));
            if (src.open(QIODevice::ReadOnly)) {
                if (offset < 0 || offset > src.size()) {
                    // First run: copy the last 64 KB so boot and the launcher's start are included.
                    offset = qMax<qint64>(0, src.size() - 64 * 1024);
                }
                if (src.size() > offset && src.seek(offset)) {
                    const QByteArray chunk = src.readAll();
                    offset += chunk.size();
                    QFile dst(tlogCopy);
                    if (dst.open(QIODevice::Append))
                        dst.write(chunk);
                }
            } else if (offset == -1) {
                qInfo() << "monitor.tlog: cannot open:" << src.errorString();
                offset = -2;
            }
            if (kmsg >= 0 && diagDrainKmsg(kmsg, stderr) > 0)
                diagProcs(stderr, "after home gesture");
            static int ticks = 0;
            if (++ticks == 3 || ticks == 15 || ticks == 60)
                diagProcs(stderr, "launcher home");
        });
        mirror->start(1000);
    }
#endif

    Launcher launcher(configFile, root);

    QQmlApplicationEngine engine;
    engine.addImportPath(QStringLiteral("/ebrmain/qml"));
    const bool offscreen = QGuiApplication::platformName() == QLatin1String("offscreen");
    const QSize screen = offscreen ? QSize(1404, 1872) : app.primaryScreen()->size();
    engine.rootContext()->setContextProperty(QStringLiteral("windowWidth"), screen.width());
    engine.rootContext()->setContextProperty(QStringLiteral("windowHeight"), screen.height());
    engine.rootContext()->setContextProperty(QStringLiteral("launcher"), &launcher);
    // M3: calendar and task widgets read the planner's data folder (config.ini, cache/).
    // Both programs may change cache/tasks.json; the stores reload it when the other did.
    const QString plannerDir = root + QStringLiteral("/mnt/ext1/applications/inkpad-planner");
    static CalendarStore *calendarStore = new CalendarStore(plannerDir, &app);
    static TaskStore *taskStore = new TaskStore(plannerDir, &app);
    engine.rootContext()->setContextProperty(QStringLiteral("calendarStore"), calendarStore);
    engine.rootContext()->setContextProperty(QStringLiteral("taskStore"), taskStore);
    // M5: weather widget (Open-Meteo), place and units from the launcher config.
    static Weather *weather = new Weather(root + launcher.configPath(), dataDir + QStringLiteral("/weather-cache.json"), &app);
    QObject::connect(&launcher, &Launcher::changed, weather, &Weather::reloadConfig);
    engine.rootContext()->setContextProperty(QStringLiteral("weather"), weather);
    engine.addImageProvider(QStringLiteral("icons"), new IconProvider(&launcher));
    // Tests: LAUNCHER_PAGE=apps|hidden|settings opens that page (screenshots).
    engine.rootContext()->setContextProperty(QStringLiteral("initialPage"), qEnvironmentVariable("LAUNCHER_PAGE"));

    // Space taken by the system status bar at the bottom: InkView's PanelHeight(),
    // or the part of the screen Qt reports as unavailable; a config value overrides both.
    int inset = 0;
    if (!offscreen) {
        const QRect avail = app.primaryScreen()->availableGeometry();
        inset = qMax(0, screen.height() - (avail.y() + avail.height()));
#ifdef INKPAD_DEVICE
        const int panel = PanelHeight();
        qInfo() << "PanelHeight" << panel << "available geometry" << avail;
        inset = qMax(inset, panel);
#endif
    }
    if (launcher.bottomInset() >= 0)
        inset = launcher.bottomInset();
    qInfo() << "bottom inset" << inset;
    engine.rootContext()->setContextProperty(QStringLiteral("bottomInset"), inset);
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, [](const QList<QQmlError> &w) {
        for (const auto &e : w)
            qWarning().noquote() << "qml:" << e.toString();
    });
    engine.load(QUrl(QStringLiteral("qrc:/launcher/Main.qml")));
    if (engine.rootObjects().isEmpty())
        execStock(argv, "QML failed to load");

    // Back in front (Home key, an app closed): re-read KOReader's last book and the config.
    // Restart (menu): leave cleanly; monitor restarts the home task (TASK_AUTORESTART),
    // which also picks up a new binary. Not counted by the crash guard.
    QObject::connect(&launcher, &Launcher::restartRequested, &app, [startsFile] {
        qInfo() << "restart requested";
        QFile::remove(startsFile);
        QCoreApplication::exit(0);
    });

    // Periodic network updates and widget clocks only while the home screen is in front.
    auto setInFront = [&launcher](bool on) {
        calendarStore->setAutoRefresh(on);
        taskStore->setAutoSync(on);
        weather->setAutoRefresh(on);
        launcher.setInFront(on);
    };
#ifdef INKPAD_DEVICE
    // Started behind another app: no state change arrives, so stop the timers here. Coming
    // to the front later is a state change and starts them.
    QTimer::singleShot(10000, &app, [setInFront] {
        int active = -1, sub = -1;
        GetActiveTask(&active, &sub);
        if (QGuiApplication::applicationState() != Qt::ApplicationActive && active != GetCurrentTask()) {
            qInfo() << "started in the background";
            setInFront(false);
        }
    });
#endif
    QObject::connect(&app, &QGuiApplication::applicationStateChanged, &launcher,
                     [&launcher, plannerDir, logPath, setInFront](Qt::ApplicationState s) {
                         const bool active = s == Qt::ApplicationActive;
                         if (active)
                             openLog(logPath);
                         qInfo() << "application state" << int(s);
                         setInFront(active);
                         if (active) {
                             launcher.reload();
                             launcher.refreshReading();
                             // The planner's settings screen may have changed config.ini.
                             static QDateTime cfgStamp = QFileInfo(plannerDir + QStringLiteral("/config.ini")).lastModified();
                             const QDateTime stamp = QFileInfo(plannerDir + QStringLiteral("/config.ini")).lastModified();
                             if (stamp != cfgStamp) {
                                 cfgStamp = stamp;
                                 qInfo() << "planner config changed";
                                 calendarStore->reloadConfig();
                                 taskStore->reloadConfig();
                             }
                             calendarStore->reloadIfChanged();
                             taskStore->reloadIfChanged();
                             const QDateTime stale = QDateTime::currentDateTime().addSecs(-30 * 60);
                             if (calendarStore->configured() && (!calendarStore->lastSync().isValid() || calendarStore->lastSync() < stale))
                                 calendarStore->refresh();
                             if (taskStore->configured() && (!taskStore->lastSync().isValid() || taskStore->lastSync() < stale))
                                 taskStore->sync();
                             if (weather->configured() && (!weather->updated().isValid() || weather->updated() < stale))
                                 weather->refresh();
                         }
                     });

    // First update a few seconds after start (Wi-Fi may still be coming up).
    QTimer::singleShot(5000, &app, [] {
        calendarStore->refresh();
        taskStore->sync();
        weather->refresh();
    });

    // Installed after the platform plugin, which sets its own handlers during start-up.
    for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT})
        signal(sig, fatalSignal);

    // Up for 30 s: not a crash loop.
    QTimer::singleShot(30000, &app, [startsFile] { QFile::remove(startsFile); });

    if (qEnvironmentVariableIsSet("LAUNCHER_SCREENSHOT")) {
        auto *win = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        // LAUNCHER_TAP=x,y[;x,y...]: finger taps (touch events, 15 px jitter like the
        // E-Ink screen) 400 ms apart before the screenshot.
        const QStringList taps = qEnvironmentVariable("LAUNCHER_TAP").split(QLatin1Char(';'), Qt::SkipEmptyParts);
#ifndef INKPAD_DEVICE
        static QPointingDevice *touch = new QPointingDevice(
            QStringLiteral("test touch"), 99, QInputDevice::DeviceType::TouchScreen,
            QPointingDevice::PointerType::Finger, QInputDevice::Capability::Position | QInputDevice::Capability::Area, 1, 0);
        QWindowSystemInterface::registerInputDevice(touch);
        for (int i = 0; i < taps.size(); ++i) {
            const QStringList xy = taps[i].split(QLatin1Char(','));
            if (xy.size() != 2)
                continue;
            const QPointF pt(xy[0].toDouble(), xy[1].toDouble());
            QTimer::singleShot(800 + 400 * i, &app, [win, pt] {
                auto send = [&](QEventPoint::State st, QPointF p) {
                    QWindowSystemInterface::TouchPoint tp;
                    tp.id = 1;
                    tp.state = st;
                    tp.area = QRectF(win->mapToGlobal(p) - QPointF(4, 4), QSizeF(8, 8));
                    tp.normalPosition = QPointF(p.x() / win->width(), p.y() / win->height());
                    tp.pressure = st == QEventPoint::State::Released ? 0 : 1;
                    QWindowSystemInterface::handleTouchEvent<QWindowSystemInterface::SynchronousDelivery>(win, touch, {tp});
                };
                send(QEventPoint::State::Pressed, pt);
                send(QEventPoint::State::Updated, pt + QPointF(9, 12));
                send(QEventPoint::State::Released, pt + QPointF(9, 12));
            });
        }
#endif
        QTimer::singleShot(1500 + 400 * taps.size(), &app, [win] {
            win->grabWindow().save(qEnvironmentVariable("LAUNCHER_SCREENSHOT"));
            QCoreApplication::quit();
        });
    }

#ifdef INKPAD_DEVICE
    // M1.7: the stock home sends MSG_START_SERVICES (0x600) once, after its first frame
    // (bookshelf.app 0x1a980, iv_ipc_cmd). Without it monitor never starts taskmgr.app,
    // and the home gesture's global request goes to task 0 (M1.4-M1.6 kernel logs).
    // M6.2: global gestures as the stock home sets them (task switcher on swipe up + hold).
    if (!qEnvironmentVariableIsSet("LAUNCHER_NO_GESTURES")) {
        iv_global_gesture_set_state(0, 1);
        iv_global_gesture_set_state(1, 1);
        iv_global_gesture_set_action(1, 3);
        qInfo() << "global gestures set (0:on, 1:on action 3)";
    }
    QTimer::singleShot(500, &app, [] {
        iv_ipc_cmd(0x600, 0);
        qInfo() << "MSG_START_SERVICES sent";
    });

    // Boot app (M2): only on the boot start (monitor passes -i). One retry if it is not
    // running 10 s after the start (crashed or failed at once), then a notice. An app the
    // user closes later is not restarted: the check runs once per attempt.
    if (args.contains(QStringLiteral("-i")) && !launcher.bootApp().isEmpty()) {
        const QString id = launcher.bootApp();
        auto attempt = std::make_shared<std::function<void(int)>>();
        *attempt = [&launcher, &app, id, attempt](int n) {
            qInfo() << "boot app" << id << "attempt" << n;
            launcher.launch(id);
            QTimer::singleShot(10000, &app, [&launcher, id, attempt, n] {
                if (launcher.isRunning(id)) {
                    qInfo() << "boot app running";
                    return;
                }
                if (n < 2) {
                    (*attempt)(n + 1);
                    return;
                }
                qWarning() << "boot app did not start";
                launcher.notify(QStringLiteral("%1 did not start at boot (tried twice)")
                                    .arg(launcher.title(id).isEmpty() ? id : launcher.title(id)));
            });
        };
        QTimer::singleShot(2000, &app, [attempt] { (*attempt)(1); });
    }
#endif

    const int rc = app.exec();
    qInfo() << "---- launcher exit" << rc;
    return rc;
}
