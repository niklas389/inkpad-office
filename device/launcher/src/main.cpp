// InkPad launcher: replaces the stock home screen. monitor.app starts it from
// /mnt/ext1/system/bin/bookshelf.app (see docs/home-screen.md). Start-up sequence as
// in docs/phase0.md.

#include "launcher.h"
#include "inkview_tasks.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QMutex>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QScreen>
#include <QTimer>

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

int main(int argc, char *argv[])
{
    // LAUNCHER_ROOT: prefix for all device paths (tests on a PC with a copy of /mnt/ext1).
    const QString root = qEnvironmentVariable("LAUNCHER_ROOT");
    const QString dataDir = root + QStringLiteral("/mnt/ext1/system/inkpad-launcher");
    QDir().mkpath(dataDir);

    const QString logPath = dataDir + QStringLiteral("/launcher.log");
    const bool truncate = QFileInfo(logPath).size() > 512 * 1024;
    const int fd = open(logPath.toLocal8Bit().constData(),
                        O_WRONLY | O_CREAT | (truncate ? O_TRUNC : O_APPEND), 0644);
    if (fd >= 0) {
        dup2(fd, STDOUT_FILENO);
        dup2(fd, STDERR_FILENO);
        close(fd);
    }
    qInstallMessageHandler(logHandler);

    QStringList args;
    for (int i = 1; i < argc; ++i)
        args << QString::fromLocal8Bit(argv[i]);
    qInfo() << "---- launcher start, pid" << getpid() << "ppid" << getppid() << "uid" << getuid()
            << "args" << args;   // monitor passes -i at boot; unknown arguments are ignored

    if (QFileInfo::exists(dataDir + QStringLiteral("/disable")))
        execStock(argv, "disable file present");
    const QString startsFile = dataDir + QStringLiteral("/starts");
    if (tooManyStarts(startsFile))
        execStock(argv, "3 starts within 2 minutes");

    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "pocketbook2");
    qputenv("QSG_RENDER_LOOP", "threaded");
    // Log the InkView events the platform plugin receives ("Handle event type N"),
    // to see what the home gesture sends. Diagnostic for M1.
    if (!qEnvironmentVariableIsSet("QT_LOGGING_RULES"))
        qputenv("QT_LOGGING_RULES", "qt.qpa.*=true");
    QCoreApplication::setSetuidAllowed(true);
    QCoreApplication::addLibraryPath(QStringLiteral("/ebrmain/plugins"));
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);

    QGuiApplication app(argc, argv);
    g_platformHandler = qInstallMessageHandler(logHandler);
    // The environment variable did not take effect on the device (M1.1); set the rules
    // directly so the plugin's "Handle event type N" lines reach the log.
    QLoggingCategory::setFilterRules(QStringLiteral("qt.qpa.*=true"));
    qInfo() << "platform" << QGuiApplication::platformName();

#ifdef INKPAD_DEVICE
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
    else
        lseek(kmsg, 0, SEEK_END);   // only records written from now on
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
        if (kmsg >= 0) {
            char buf[1024];
            for (;;) {
                const ssize_t n = read(kmsg, buf, sizeof buf - 1);
                if (n <= 0) {
                    if (n < 0 && errno == EPIPE)
                        continue;   // records overwritten; next read gets the following one
                    break;
                }
                buf[n] = 0;
                const QByteArray rec(buf, int(n));
                if (rec.contains("EVT_POINTER") || rec.contains("w2q:") || rec.endsWith("SYNC\n"))
                    continue;   // touch and screen update noise
                if (rec.contains("set_active") || rec.contains("U[") || rec.contains("task"))
                    qInfo().noquote() << "kmsg:" << rec.trimmed();
            }
        }
    });
    mirror->start(1000);
#endif

    Launcher launcher(QStringLiteral("/mnt/ext1/system/config/inkpad-launcher.json"), root);

    QQmlApplicationEngine engine;
    engine.addImportPath(QStringLiteral("/ebrmain/qml"));
    const bool offscreen = QGuiApplication::platformName() == QLatin1String("offscreen");
    const QSize screen = offscreen ? QSize(1404, 1872) : app.primaryScreen()->size();
    engine.rootContext()->setContextProperty(QStringLiteral("windowWidth"), screen.width());
    engine.rootContext()->setContextProperty(QStringLiteral("windowHeight"), screen.height());
    engine.rootContext()->setContextProperty(QStringLiteral("launcher"), &launcher);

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
    QObject::connect(&app, &QGuiApplication::applicationStateChanged, &launcher,
                     [&launcher](Qt::ApplicationState s) {
                         qInfo() << "application state" << int(s);
                         if (s == Qt::ApplicationActive) {
                             launcher.reload();
                             launcher.refreshReading();
                         }
                     });

    // Installed after the platform plugin, which sets its own handlers during start-up.
    for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT})
        signal(sig, fatalSignal);

    // Up for 30 s: not a crash loop.
    QTimer::singleShot(30000, &app, [startsFile] { QFile::remove(startsFile); });

    if (qEnvironmentVariableIsSet("LAUNCHER_SCREENSHOT")) {
        auto *win = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QTimer::singleShot(1500, &app, [win] {
            win->grabWindow().save(qEnvironmentVariable("LAUNCHER_SCREENSHOT"));
            QCoreApplication::quit();
        });
    }

#ifdef INKPAD_DEVICE
    // M1.5: the M1.4 kernel log showed the home gesture (global request 66) going to
    // task 0, i.e. taskmgr.app was not running. Monitor starts it only after the home
    // task reports that it has started. Report once the first frame is up.
    QTimer::singleShot(500, &app, [] {
        SignalTaskStarted();
        qInfo() << "SignalTaskStarted sent";
    });
#endif

    const int rc = app.exec();
    qInfo() << "---- launcher exit" << rc;
    return rc;
}
