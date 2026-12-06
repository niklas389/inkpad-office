// InkPad One phase 0 probe: checks that a third-party Qt 6 QML app runs on the
// stock PocketBook Qt stack and reports which input events the pen and the
// touch panel deliver. All output also goes to a log file on user storage.

#include <QDateTime>
#include <QEvent>
#include <QFile>
#include <QGuiApplication>
#include <QInputDevice>
#include <QMutex>
#include <QPointingDevice>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QScreen>
#include <QSysInfo>
#include <QTabletEvent>
#include <QTextStream>
#include <QTouchEvent>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <dlfcn.h>
#include <ucontext.h>
#include <execinfo.h>
#include <fcntl.h>
#include <thread>
#include <unistd.h>

extern char **environ;

// stdout and stderr are redirected to the log file, so output of PocketBook's own
// libraries (printf, pb_print_log) lands in the log as well.
static QMutex g_logMutex;

static QtMessageHandler g_platformHandler = nullptr;

static void logHandler(QtMsgType type, const QMessageLogContext &ctx, const QString &msg)
{
    // Pass messages on to PocketBook's handler too (it installs one during start-up).
    // Guard against recursion in case PocketBook's handler forwards to its predecessor (us).
    static thread_local bool inPlatform = false;
    if (inPlatform)
        return;
    if (g_platformHandler) {
        inPlatform = true;
        g_platformHandler(type, ctx, msg);
        inPlatform = false;
    }
    QMutexLocker lock(&g_logMutex);
    const QByteArray line = (QDateTime::currentDateTime().toString(Qt::ISODateWithMs) + ' ' + msg + '\n').toUtf8();
    ssize_t r = write(STDERR_FILENO, line.constData(), line.size());
    (void)r;
}

static void rawLog(const char *s)
{
    ssize_t r = write(STDERR_FILENO, s, strlen(s));
    (void)r;
}

using SigactionFn = int (*)(int, const struct sigaction *, struct sigaction *);
static SigactionFn realSigaction();

static void crashHandler(int sig, siginfo_t *info, void *ucv)
{
    char buf[128];
    snprintf(buf, sizeof buf, "\n!!!! fatal signal %d, code %d, fault address %p, backtrace:\n",
             sig, info ? info->si_code : 0, info ? info->si_addr : nullptr);
    rawLog(buf);
    void *frames[64];
    const int n = backtrace(frames, 64);
    backtrace_symbols_fd(frames, n, STDERR_FILENO);
    // backtrace() often stops at the signal frame on ARM: also print the registers
    // and every stack word, so return addresses can be resolved offline with the maps.
    if (auto *uc = static_cast<ucontext_t *>(ucv)) {
        const auto &m = uc->uc_mcontext;
        snprintf(buf, sizeof buf, "!!!! pc %08lx lr %08lx sp %08lx fp %08lx\n",
                 m.arm_pc, m.arm_lr, m.arm_sp, m.arm_fp);
        rawLog(buf);
        rawLog("!!!! stack words:\n");
        const unsigned long *sp = reinterpret_cast<const unsigned long *>(m.arm_sp);
        for (int i = 0; i < 512; ++i) {
            snprintf(buf, sizeof buf, "%08lx%c", sp[i], (i % 8 == 7) ? '\n' : ' ');
            rawLog(buf);
        }
    }
    rawLog("!!!! mappings:\n");
    const int maps = open("/proc/self/maps", O_RDONLY);
    if (maps >= 0) {
        char chunk[4096];
        ssize_t len;
        while ((len = read(maps, chunk, sizeof chunk)) > 0) {
            ssize_t r = write(STDERR_FILENO, chunk, len);
            (void)r;
        }
        close(maps);
    }
    struct sigaction dfl = {};
    dfl.sa_handler = SIG_DFL;
    realSigaction()(sig, &dfl, nullptr);
    raise(sig);
}

// PocketBook's logging library (P7) installs its own crash handlers, which print no
// backtrace. While g_keepCrashHandlers is set, requests to replace the handlers of
// fatal signals are ignored. Defining sigaction()/signal() here interposes them for
// all shared libraries of the process.
static std::atomic<bool> g_keepCrashHandlers{false};
static bool isFatal(int sig)
{
    return sig == SIGSEGV || sig == SIGABRT || sig == SIGBUS || sig == SIGILL || sig == SIGFPE;
}
static SigactionFn realSigaction()
{
    static SigactionFn fn = reinterpret_cast<SigactionFn>(dlsym(RTLD_NEXT, "sigaction"));
    return fn;
}
extern "C" int sigaction(int sig, const struct sigaction *act, struct sigaction *old)
{
    if (act && g_keepCrashHandlers && isFatal(sig)) {
        char buf[96];
        snprintf(buf, sizeof buf, "probe: kept own handler for signal %d (a library tried to replace it)\n", sig);
        rawLog(buf);
        return realSigaction()(sig, nullptr, old);
    }
    return realSigaction()(sig, act, old);
}
extern "C" sighandler_t signal(int sig, sighandler_t handler)
{
    struct sigaction act = {}, old = {};
    act.sa_handler = handler;
    sigemptyset(&act.sa_mask);
    act.sa_flags = SA_RESTART;
    if (sigaction(sig, &act, &old) != 0)
        return SIG_ERR;
    return old.sa_handler;
}

static QByteArray readProcFile(const QByteArray &path)
{
    QFile f(QString::fromLatin1(path));
    return f.open(QIODevice::ReadOnly) ? f.readAll().trimmed() : QByteArray("<unreadable>");
}

// Reports where the main thread is waiting if start-up stalls.
static std::atomic<bool> g_started{false};
static void watchdog(pid_t tid)
{
    for (int i = 1; i <= 20 && !g_started; ++i) {
        std::this_thread::sleep_for(std::chrono::seconds(3));
        if (g_started)
            break;
        const QByteArray base = "/proc/self/task/" + QByteArray::number(tid);
        qWarning().noquote() << "watchdog:" << i * 3 << "s, still starting. wchan="
                             << readProcFile(base + "/wchan") << "syscall="
                             << readProcFile(base + "/syscall") << "\nkernel stack:\n"
                             << readProcFile(base + "/stack");
    }
}

class InputProbe : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString summary READ summary NOTIFY changed)
public:
    using QObject::QObject;
    QString summary() const { return m_summary; }

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override
    {
        QString kind;
        switch (ev->type()) {
        case QEvent::TabletPress: kind = "TabletPress"; break;
        case QEvent::TabletRelease: kind = "TabletRelease"; break;
        case QEvent::TouchBegin: kind = "TouchBegin"; break;
        case QEvent::TouchEnd: kind = "TouchEnd"; break;
        case QEvent::MouseButtonPress: kind = "MousePress"; break;
        case QEvent::MouseButtonRelease: kind = "MouseRelease"; break;
        case QEvent::TabletMove: ++m_tabletMoves; return false;
        case QEvent::TouchUpdate: ++m_touchMoves; return false;
        case QEvent::MouseMove: ++m_mouseMoves; return false;
        default: return false;
        }
        // Only log events delivered to windows, not the copies sent to items.
        if (!obj->isWindowType())
            return false;
        QString detail;
        if (auto *pe = dynamic_cast<QPointerEvent *>(ev)) {
            const QPointingDevice *dev = pe->pointingDevice();
            detail = QStringLiteral("device='%1' type=%2 pointer=%3")
                         .arg(dev ? dev->name() : QStringLiteral("?"))
                         .arg(dev ? int(dev->type()) : -1)
                         .arg(dev ? int(dev->pointerType()) : -1);
            if (!pe->points().isEmpty()) {
                const QEventPoint &p = pe->points().first();
                detail += QStringLiteral(" pos=%1,%2 pressure=%3")
                              .arg(p.position().x()).arg(p.position().y()).arg(p.pressure());
            }
        }
        const QString line = kind + ' ' + detail;
        qInfo().noquote() << "input:" << line
                          << QStringLiteral("(moves so far: tablet=%1 touch=%2 mouse=%3)")
                                 .arg(m_tabletMoves).arg(m_touchMoves).arg(m_mouseMoves);
        m_summary = line + QStringLiteral("\nmoves: tablet=%1 touch=%2 mouse=%3")
                               .arg(m_tabletMoves).arg(m_touchMoves).arg(m_mouseMoves);
        emit changed();
        return false;
    }

signals:
    void changed();

private:
    QString m_summary = QStringLiteral("No input yet. Touch with a finger, then with the pen.");
    int m_tabletMoves = 0, m_touchMoves = 0, m_mouseMoves = 0;
};

int main(int argc, char *argv[])
{
    // Same start-up settings as PocketBook's own calendar.app (from its disassembly):
    // QT_QPA_PLATFORM=pocketbook2, QSG_RENDER_LOOP=threaded, setuid allowed (apps are
    // started with a different effective user) and the software scene graph.
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))  // allows offscreen tests
        qputenv("QT_QPA_PLATFORM", "pocketbook2");
    qputenv("QSG_RENDER_LOOP", "threaded");
    QCoreApplication::setSetuidAllowed(true);
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    QCoreApplication::addLibraryPath(QStringLiteral("/ebrmain/plugins"));

    // Verbose Qt logging of plugin loading and the platform plugin, unless set by the caller.
    if (!qEnvironmentVariableIsSet("QT_DEBUG_PLUGINS"))
        qputenv("QT_DEBUG_PLUGINS", "1");
    if (!qEnvironmentVariableIsSet("QT_LOGGING_RULES"))
        qputenv("QT_LOGGING_RULES", "qt.qpa.*=true;qt.core.plugin.*=true");

    const int fd = open("/mnt/ext1/inkpad-probe.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) {
        dup2(fd, STDOUT_FILENO);
        dup2(fd, STDERR_FILENO);
        close(fd);
    }
    setvbuf(stdout, nullptr, _IOLBF, 0);
    for (int sig : {SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE}) {
        struct sigaction act = {};
        act.sa_sigaction = crashHandler;
        sigemptyset(&act.sa_mask);
        act.sa_flags = SA_SIGINFO | SA_RESETHAND;
        realSigaction()(sig, &act, nullptr);
    }
    g_keepCrashHandlers = true;
    qInstallMessageHandler(logHandler);

    qInfo() << "---- probe 6 start, pid" << getpid() << "uid" << getuid() << "ppid" << getppid();
    qInfo() << "parent:" << readProcFile("/proc/" + QByteArray::number(getppid()) + "/cmdline").replace('\0', ' ');
    for (int i = 0; i < argc; ++i)
        qInfo() << "argv[" << i << "]" << argv[i];
    for (char **e = environ; *e; ++e)
        qInfo() << "env" << *e;

    std::thread(watchdog, gettid()).detach();
    qInfo() << "creating QGuiApplication";
    QGuiApplication app(argc, argv);
    g_started = true;
    // The platform plugin replaces the message handler with one that logs to PocketBook's
    // logger (discarded by default); install ours again and chain to it.
    g_platformHandler = qInstallMessageHandler(logHandler);
    qInfo() << "uid" << getuid() << "euid" << geteuid();
    qInfo() << "Qt runtime" << qVersion() << "built against" << QT_VERSION_STR
            << "platform" << QGuiApplication::platformName();

    for (const QInputDevice *d : QInputDevice::devices())
        qInfo() << "input device:" << d->name() << "type" << int(d->type())
                << "capabilities" << int(d->capabilities());

    QScreen *screen = QGuiApplication::primaryScreen();
    const QString info = QStringLiteral("Qt %1 (built %2), platform '%3'\nScreen %4x%5, DPR %6, %7 dpi\n%8")
                             .arg(qVersion(), QT_VERSION_STR, QGuiApplication::platformName())
                             .arg(screen ? screen->size().width() : 0)
                             .arg(screen ? screen->size().height() : 0)
                             .arg(screen ? screen->devicePixelRatio() : 0)
                             .arg(screen ? screen->physicalDotsPerInch() : 0)
                             .arg(QSysInfo::prettyProductName());
    qInfo().noquote() << info;

    InputProbe probe;
    app.installEventFilter(&probe);

    QQmlApplicationEngine engine;
    engine.addImportPath(QStringLiteral("/ebrmain/qml"));
    engine.rootContext()->setContextProperty(QStringLiteral("probeInfo"), info);
    engine.rootContext()->setContextProperty(QStringLiteral("probe"), &probe);
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, [](const QList<QQmlError> &w) {
        for (const auto &e : w)
            qWarning().noquote() << "qml:" << e.toString();
    });
    engine.load(QUrl(QStringLiteral("qrc:/probe/Main.qml")));
    qInfo() << "QML loaded";
    for (QObject *o : engine.rootObjects())
        if (auto *w = qobject_cast<QWindow *>(o))
            qInfo() << "window" << w->geometry() << "visible" << w->isVisible()
                    << "state" << int(w->windowStates());
    if (auto *qw = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0))) {
        static int frames = 0;
        QObject::connect(qw, &QQuickWindow::frameSwapped, qw, [] {
            if (++frames <= 3 || frames % 50 == 0)
                qInfo() << "frame rendered" << frames;
        }, Qt::DirectConnection);
    }
    if (engine.rootObjects().isEmpty()) {
        qCritical() << "QML failed to load";
        return 1;
    }
    const int rc = app.exec();
    qInfo() << "---- probe exit" << rc;
    return rc;
}

#include "main.moc"
