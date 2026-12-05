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
#include <QScreen>
#include <QSysInfo>
#include <QTabletEvent>
#include <QTextStream>
#include <QTouchEvent>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <execinfo.h>
#include <fcntl.h>
#include <thread>
#include <unistd.h>

extern char **environ;

// stdout and stderr are redirected to the log file, so output of PocketBook's own
// libraries (printf, pb_print_log) lands in the log as well.
static QMutex g_logMutex;

static void logHandler(QtMsgType, const QMessageLogContext &, const QString &msg)
{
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

static void crashHandler(int sig)
{
    char buf[64];
    snprintf(buf, sizeof buf, "\n!!!! fatal signal %d, backtrace:\n", sig);
    rawLog(buf);
    void *frames[64];
    const int n = backtrace(frames, 64);
    backtrace_symbols_fd(frames, n, STDERR_FILENO);
    signal(sig, SIG_DFL);
    raise(sig);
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
    // The PocketBook monitor exports these; set them when started another way (e.g. SSH).
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "pocketbook2");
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
    for (int sig : {SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE})
        signal(sig, crashHandler);
    qInstallMessageHandler(logHandler);

    qInfo() << "---- probe 3 start, pid" << getpid() << "uid" << getuid() << "ppid" << getppid();
    qInfo() << "parent:" << readProcFile("/proc/" + QByteArray::number(getppid()) + "/cmdline").replace('\0', ' ');
    for (int i = 0; i < argc; ++i)
        qInfo() << "argv[" << i << "]" << argv[i];
    for (char **e = environ; *e; ++e)
        qInfo() << "env" << *e;

    std::thread(watchdog, gettid()).detach();
    qInfo() << "creating QGuiApplication";
    QGuiApplication app(argc, argv);
    g_started = true;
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
    if (engine.rootObjects().isEmpty()) {
        qCritical() << "QML failed to load";
        return 1;
    }
    const int rc = app.exec();
    qInfo() << "---- probe exit" << rc;
    return rc;
}

#include "main.moc"
