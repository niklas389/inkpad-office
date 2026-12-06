// InkPad Notes: handwritten notebooks for the PocketBook InkPad One.
// Start-up follows the recipe found in the device probe (docs/phase0.md on the
// calendar branch): pocketbook2 platform, threaded software scene graph,
// setuid allowed, libinkview linked at start, explicitly sized root window.
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QMutex>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QTimer>
#include <functional>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QQuickItem>
#include <QPointingDevice>
#include <QTest>
#include <QThread>
#include <csignal>
#include <cstring>
#include <dlfcn.h>
#include <ucontext.h>
#include <fcntl.h>
#include <unistd.h>

#include "inkbridge.h"
#include "themeicons.h"
#include "notesbackend.h"
#include "pagecanvas.h"

static QtMessageHandler g_platformHandler = nullptr;
static QMutex g_logMutex;

static void logHandler(QtMsgType type, const QMessageLogContext &ctx, const QString &msg) {
    static thread_local bool inPlatform = false;
    if (inPlatform) return;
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

// Crash report without malloc or locks (the v2 handler could hang in
// backtrace()): signal, fault address, PC/LR/SP from the CPU context, each
// mapped to "module+offset" with dladdr, plus words from the stack that point
// into code, which approximate the call chain on 32-bit ARM.
static void putStr(const char *s) { ssize_t r = write(STDERR_FILENO, s, strlen(s)); (void)r; }
static void putHex(unsigned long v) {
    char b[2 + 2 * sizeof v + 1];
    int i = sizeof b - 1;
    b[i] = 0;
    do { b[--i] = "0123456789abcdef"[v & 15]; v >>= 4; } while (v && i > 2);
    b[--i] = 'x'; b[--i] = '0';
    putStr(b + i);
}
static bool putAddr(const char *label, unsigned long a) {
    Dl_info di;
    bool known = a && dladdr(reinterpret_cast<void *>(a), &di) && di.dli_fname;
    if (label) { putStr(label); putHex(a); }
    if (known) {
        if (!label) { putStr("  "); putHex(a); }
        putStr(" ");
        const char *base = strrchr(di.dli_fname, '/');
        putStr(base ? base + 1 : di.dli_fname);
        putStr("+");
        putHex(a - reinterpret_cast<unsigned long>(di.dli_fbase));
        if (di.dli_sname) { putStr(" "); putStr(di.dli_sname); }
    }
    if (label || known) putStr("\n");
    return known;
}

static void crashHandler(int sig, siginfo_t *si, void *uctx) {
    alarm(3);  // never hang: SIGALRM default action ends the process
    putStr("\n!!!! fatal signal ");
    putHex((unsigned long)sig);
    putStr(" in thread ");
    putHex((unsigned long)gettid());
    putStr("\n");
    putAddr("fault address ", (unsigned long)si->si_addr);
#if defined(__arm__)
    const mcontext_t &mc = static_cast<ucontext_t *>(uctx)->uc_mcontext;
    putAddr("pc ", mc.arm_pc);
    putAddr("lr ", mc.arm_lr);
    putAddr("sp ", mc.arm_sp);
    putStr("code pointers on the stack:\n");
    const unsigned long *sp = reinterpret_cast<const unsigned long *>(mc.arm_sp);
    int shown = 0;
    for (int i = 0; i < 512 && shown < 24; i++)
        if (putAddr(nullptr, sp[i] & ~1ul)) shown++;
#else
    (void)uctx;
#endif
    putStr("!!!! end of crash report\n");
    signal(sig, SIG_DFL);
    raise(sig);
}

static void installCrashHandler() {
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = crashHandler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    for (int sig : {SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE}) sigaction(sig, &sa, nullptr);
}

// Side button probe: log every key the platform delivers.
class KeyLogger : public QObject {
public:
    bool eventFilter(QObject *o, QEvent *e) override {
        if (e->type() == QEvent::KeyPress || e->type() == QEvent::KeyRelease) {
            auto *k = static_cast<QKeyEvent *>(e);
            if (!k->isAutoRepeat() && o->isWindowType())
                qInfo() << (e->type() == QEvent::KeyPress ? "key press" : "key release") << Qt::hex << k->key()
                        << "native" << k->nativeScanCode() << k->nativeVirtualKey();
        }
        return false;
    }
};

int main(int argc, char *argv[]) {
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "pocketbook2");
    qputenv("QSG_RENDER_LOOP", "threaded");
    QCoreApplication::setSetuidAllowed(true);
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    QCoreApplication::addLibraryPath(QStringLiteral("/ebrmain/plugins"));

    const QByteArray logDir = qgetenv("INKNOTES_LOG_DIR").isEmpty() ? QByteArray("/mnt/ext1/inkpad-office")
                                                                      : qgetenv("INKNOTES_LOG_DIR");
    QDir().mkpath(QString::fromLocal8Bit(logDir));
    const int fd = open((logDir + "/notes.log").constData(), O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) {
        dup2(fd, STDOUT_FILENO);
        dup2(fd, STDERR_FILENO);
        close(fd);
    }
    setvbuf(stdout, nullptr, _IOLBF, 0);
    installCrashHandler();
    qInstallMessageHandler(logHandler);
    qInfo() << "---- InkPad Notes start, pid" << getpid() << "uid" << getuid();

    QGuiApplication app(argc, argv);
    g_platformHandler = qInstallMessageHandler(logHandler);
    // the platform plugin may install its own crash handlers; ours print a backtrace
    installCrashHandler();
    static KeyLogger keyLogger;
    app.installEventFilter(&keyLogger);
    qInfo() << "platform" << QGuiApplication::platformName() << "Qt" << qVersion();

    qmlRegisterType<PageCanvas>("InkNotes", 1, 0, "PageCanvas");
    qmlRegisterUncreatableType<NotesBackend>("InkNotes", 1, 0, "NotesBackend", QStringLiteral("use 'notes'"));
    NotesBackend backend;

    QQmlApplicationEngine engine;
    engine.addImportPath(QStringLiteral("/ebrmain/qml"));
    engine.addImageProvider(QStringLiteral("theme"), new ThemeIconProvider);
    engine.rootContext()->setContextProperty(QStringLiteral("panelHeight"), inkbridge::panel_height());
    engine.rootContext()->setContextProperty(QStringLiteral("notes"), &backend);
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, [](const QList<QQmlError> &w) {
        for (const auto &e : w) qWarning().noquote() << "qml:" << e.toString();
    });
    engine.load(QUrl(QStringLiteral("qrc:/notes/qml/Main.qml")));
    if (engine.rootObjects().isEmpty()) {
        qCritical() << "QML failed to load";
        return 1;
    }
    // Test hooks (used for emulator screenshots): open a notebook, save a screenshot, quit.
    if (qEnvironmentVariableIsSet("INKNOTES_LIBTEST")) {
        // library self-test: folders, move, rename, delete rules
        const QString root = backend.rootDir();
        backend.createFolder(QStringLiteral("Uni"));
        backend.createFolder(QStringLiteral("Uni"));             // -> "Uni (2)"
        backend.openFolder(root + QStringLiteral("/Uni"));
        backend.createFolder(QStringLiteral("Maths"));
        backend.createNotebook(QStringLiteral("Lecture 1"));    // inside Uni
        backend.closeNotebook();
        backend.moveItem(root + QStringLiteral("/demo"), root + QStringLiteral("/Uni/Maths"));
        backend.moveItem(root + QStringLiteral("/Uni"), root + QStringLiteral("/Uni/Maths"));  // refused
        backend.renameItem(root + QStringLiteral("/Uni (2)"), QStringLiteral("Work"));
        qInfo() << "libtest: delete non-empty" << backend.deleteFolder(root + QStringLiteral("/Uni/Maths"));
        qInfo() << "libtest: Uni items" << backend.notebooks().size() << "folders total" << backend.allFolders().size();
        qInfo() << "libtest: demo moved" << QFile::exists(root + QStringLiteral("/Uni/Maths/demo/notebook.json"))
                << "Work" << QDir(root + QStringLiteral("/Work")).exists();
    }
    if (qEnvironmentVariableIsSet("INKNOTES_OPEN")) backend.openNotebook(qEnvironmentVariable("INKNOTES_OPEN"));
    if (qEnvironmentVariableIsSet("INKNOTES_SELFTEST")) {
        // draw a zigzag with synthetic mouse events, then lasso part of it and move it
        QTimer::singleShot(1500, &app, [&engine, &backend] {
            auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
            QQuickItem *c = nullptr;
            std::function<void(QQuickItem *)> find = [&](QQuickItem *it) {
                if (it->objectName() == QLatin1String("canvas")) c = it;
                for (QQuickItem *ch : it->childItems()) find(ch);
            };
            if (w) find(w->contentItem());
            if (!c) { qWarning() << "selftest: no canvas"; return; }
            auto send = [w, c](QEvent::Type t, QPointF p) {
                QPointF sp = c->mapToScene(p);
                QMouseEvent e(t, sp, sp, w->mapToGlobal(sp), Qt::LeftButton,
                              t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
                QCoreApplication::sendEvent(w, &e);
            };
            auto stroke = [&](QList<QPointF> pts) {
                send(QEvent::MouseButtonPress, pts.first());
                for (const QPointF &p : pts) send(QEvent::MouseMove, p);
                send(QEvent::MouseButtonRelease, pts.last());
            };
            for (const char *tool : {"ballpoint", "marker"}) {
                backend.setTool(QString::fromLatin1(tool));
                float y0 = tool[0] == 'b' ? 1200 : 1350;
                QList<QPointF> z;
                for (int i = 0; i <= 40; i++) z << QPointF(200 + i * 20, y0 + (i % 2 ? 60 : 0));
                stroke(z);
            }
            const auto nStrokes = [&backend] { return (int)backend.page()->layers[0].strokes.size(); };
            const int n0 = nStrokes();
            backend.setMode(QStringLiteral("eraseArea"));
            {
                QList<QPointF> ez;  // slow eraser drag: several live erase steps
                for (int i = 0; i <= 30; i++) ez << QPointF(600, 1150 + i * 10);
                send(QEvent::MouseButtonPress, ez.first());
                for (const QPointF &p : ez) { send(QEvent::MouseMove, p); QThread::msleep(15); }
                send(QEvent::MouseButtonRelease, ez.last());
            }
            const int n1 = nStrokes();
            backend.undo();
            const int n2 = nStrokes();
            backend.redo();
            if (const inkbridge::Framebuffer *fb = qEnvironmentVariableIsSet("INKNOTES_FAKEFB") ? inkbridge::framebuffer() : nullptr) {
                QImage(fb->addr, fb->width, fb->height, fb->stride, QImage::Format_Grayscale8)
                    .save(qEnvironmentVariable("INKNOTES_FAKEFB"));
                w->grabWindow().save(qEnvironmentVariable("INKNOTES_FAKEFB") + QStringLiteral(".qt.png"));
            }
            qInfo() << "selftest: erase strokes" << n0 << "->" << n1 << ", one undo ->" << n2 << ", redo ->" << nStrokes();
            backend.setMode(QStringLiteral("lasso"));
            stroke({QPointF(150, 1300), QPointF(1250, 1300), QPointF(1250, 1450), QPointF(150, 1450), QPointF(150, 1300)});
            qInfo() << "selftest: selection" << backend.hasSelection();
            stroke({QPointF(400, 1380), QPointF(400, 1500)});  // drag selection down
            // touch path: a second point (palm) lands while the first draws
            backend.setMode(QStringLiteral("draw"));
            static QPointingDevice *touchDev = QTest::createTouchDevice();
            auto at = [c](QPointF p) { return c->mapToScene(p).toPoint(); };
            QTest::touchEvent(w, touchDev).press(1, at({300, 300}), w);
            for (int i = 1; i <= 10; i++) QTest::touchEvent(w, touchDev).move(1, at({300.0 + i * 20, 300}), w);
            QTest::touchEvent(w, touchDev).stationary(1).press(2, at({900, 900}), w);
            QTest::touchEvent(w, touchDev).move(1, at({520, 320}), w).move(2, at({905, 905}), w);
            QTest::touchEvent(w, touchDev).release(1, at({520, 320}), w).stationary(2);
            QTest::touchEvent(w, touchDev).release(2, at({905, 905}), w);
            // pinch: two fingers spread to twice their distance -> zoom 2
            QTest::touchEvent(w, touchDev).press(5, at({500, 700}), w).press(6, at({700, 900}), w);
            for (int i = 1; i <= 5; i++)
                QTest::touchEvent(w, touchDev).move(5, at({500.0 - i * 20, 700.0 - i * 20}), w).move(6, at({700.0 + i * 20, 900.0 + i * 20}), w);
            QTest::touchEvent(w, touchDev).release(5, at({400, 600}), w).release(6, at({800, 1000}), w);
            qInfo() << "selftest: zoom after pinch" << c->property("zoom").toFloat();
            {
                // a stroke at zoom 2 through the view centre lands at the page point under it
                const int before = (int)backend.page()->layers[0].strokes.size();
                stroke({QPointF(600, 800), QPointF(640, 800)});
                const auto &st = backend.page()->layers[0].strokes;
                if ((int)st.size() > before)
                    qInfo() << "selftest: zoomed stroke starts at page" << st.back()->samples.front().x << st.back()->samples.front().y;
            }
            QMetaObject::invokeMethod(c, "resetZoom");
            qInfo() << "selftest: zoom after reset" << c->property("zoom").toFloat();
            const auto &strokes = backend.page()->layers[0].strokes;
            qInfo() << "selftest: touch stroke samples" << (strokes.empty() ? 0 : (int)strokes.back()->samples.size())
                    << "last x" << (strokes.empty() ? 0.f : strokes.back()->samples.back().x);
            qInfo() << "selftest: done, undo available" << backend.canUndo();
        });
    }
    if (qEnvironmentVariableIsSet("INKNOTES_SCREENSHOT")) {
        QTimer::singleShot(4000, &app, [&engine] {
            if (auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0)))
                qInfo() << "screenshot saved" << w->grabWindow().save(qEnvironmentVariable("INKNOTES_SCREENSHOT"));
            QCoreApplication::quit();
        });
    }
    const int rc = app.exec();
    qInfo() << "---- InkPad Notes exit" << rc;
    return rc;
}
