// InkPad Notes: handwritten notebooks for the PocketBook InkPad One.
// Start-up follows the recipe found in the device probe (docs/phase0.md on the
// calendar branch): pocketbook2 platform, threaded software scene graph,
// setuid allowed, libinkview linked at start, explicitly sized root window.
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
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
#include "livesync.h"
#include "markdownview.h"
#include <QQuickImageProvider>
#include <QLocalServer>
#include <QLocalSocket>

// "image://thumb/<page index>/<revision>": page thumbnails for the overview.
// Synchronous (GUI thread), because the notebook is not thread safe.
class ThumbProvider : public QQuickImageProvider {
public:
    explicit ThumbProvider(NotesBackend *b) : QQuickImageProvider(QQuickImageProvider::Image), m_b(b) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requested) override {
        const int index = id.section(QLatin1Char('/'), 0, 0).toInt();
        QImage img = m_b->renderPageImage(index, requested.width() > 0 ? requested.width() : 300);
        if (!img.isNull() && requested.height() > 0 && img.height() > requested.height())
            img = img.scaledToHeight(requested.height(), Qt::SmoothTransformation);
        if (size) *size = img.size();
        return img;
    }
private:
    NotesBackend *m_b;
};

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

    // Qt Quick merges touch moves that arrive between two frames into one
    // (only the newest point survives). With the slow software renderer that
    // drops pen samples on fast strokes, so every sample is delivered instead.
    if (!qEnvironmentVariableIsSet("QML_NO_TOUCH_COMPRESSION")) qputenv("QML_NO_TOUCH_COMPRESSION", "1");
    QGuiApplication app(argc, argv);
    g_platformHandler = qInstallMessageHandler(logHandler);
    // the platform plugin may install its own crash handlers; ours print a backtrace
    installCrashHandler();
    static KeyLogger keyLogger;
    app.installEventFilter(&keyLogger);
    qInfo() << "platform" << QGuiApplication::platformName() << "Qt" << qVersion();

    qmlRegisterType<PageCanvas>("InkNotes", 1, 0, "PageCanvas");
    qmlRegisterType<MarkdownView>("InkNotes", 1, 0, "MarkdownView");
    qmlRegisterUncreatableType<NotesBackend>("InkNotes", 1, 0, "NotesBackend", QStringLiteral("use 'notes'"));
    // Single instance. InkView's NewTask does not start a second copy (or pass
    // new arguments) while the app runs, so a new start, or the launcher, asks
    // the running copy to save and quit over the local socket "inkpad-notes".
    {
        QLocalSocket other;
        other.connectToServer(QStringLiteral("inkpad-notes"));
        if (other.waitForConnected(500)) {
            qInfo() << "asking the running copy to quit";
            other.write("quit\n");
            other.waitForBytesWritten(500);
            other.waitForDisconnected(3000);
        }
    }
    NotesBackend backend;
    LiveSync sync(backend.vaultRoot());
    QObject::connect(&sync, &LiveSync::filesArrived, &backend, [&backend] { if (!backend.isOpen()) backend.refresh(); });
    QObject::connect(&backend, &NotesBackend::vaultWritten, &sync, &LiveSync::written);
    QObject::connect(&sync, &LiveSync::inUseChanged, &backend, &NotesBackend::setInUse);
    sync.start();
    QLocalServer instanceServer;
    QLocalServer::removeServer(QStringLiteral("inkpad-notes"));  // stale socket after a crash
    if (!instanceServer.listen(QStringLiteral("inkpad-notes")))
        qWarning() << "single-instance socket:" << instanceServer.errorString();
    QObject::connect(&instanceServer, &QLocalServer::newConnection, &app, [&instanceServer, &backend] {
        while (QLocalSocket *s = instanceServer.nextPendingConnection()) {
            QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            QObject::connect(s, &QLocalSocket::readyRead, s, [s, &backend] {
                while (s->canReadLine()) {
                    if (s->readLine().trimmed() == "quit") {
                        qInfo() << "quit requested by another start";
                        if (backend.isOpen()) backend.closeNotebook();  // saves
                        QCoreApplication::quit();
                    }
                }
            });
        }
    });
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &backend, [&backend] {
        if (backend.isOpen()) backend.closeNotebook();
    });
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &sync, &LiveSync::leave);  // after the save above

    QQmlApplicationEngine engine;
    engine.addImportPath(QStringLiteral("/ebrmain/qml"));
    engine.addImageProvider(QStringLiteral("theme"), new ThemeIconProvider);
    engine.addImageProvider(QStringLiteral("thumb"), new ThumbProvider(&backend));
    engine.rootContext()->setContextProperty(QStringLiteral("panelHeight"), inkbridge::panel_height());
    engine.rootContext()->setContextProperty(QStringLiteral("notes"), &backend);
    engine.rootContext()->setContextProperty(QStringLiteral("sync"), &sync);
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
    // Command line (used by the launcher's Notes widget via InkView NewTask):
    //   --open <notebook folder>   open that notebook
    //   --new [<folder>]           new notebook in that library folder (top level if omitted)
    {
        const QStringList args = app.arguments();
        // back from the home screen: reopen the notebook that was open
        if (!args.contains(QLatin1String("--open")) && !args.contains(QLatin1String("--new")) &&
            !qEnvironmentVariableIsSet("INKNOTES_OPEN") && !backend.lastNotebook().isEmpty()) {
            const QString nb = backend.lastNotebook();
            backend.openFolder(QFileInfo(nb).path());
            backend.openNotebook(nb);
        }
        for (int i = 1; i < args.size(); i++) {
            if (args[i] == QLatin1String("--open") && i + 1 < args.size()) {
                const QString nb = args[++i];
                backend.openFolder(QFileInfo(nb).path());
                backend.openNotebook(nb);
            } else if (args[i] == QLatin1String("--new")) {
                if (i + 1 < args.size() && !args[i + 1].startsWith(QLatin1String("--"))) backend.openFolder(args[++i]);
                backend.createNotebook(QString());
            }
        }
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
    if (qEnvironmentVariableIsSet("INKNOTES_FEATTEST")) {
        // v14 features: resize handle, links, cut/paste across pages, page
        // overview operations, PDF import. Screenshots go to INKNOTES_FEATTEST.<n>.png
        QTimer::singleShot(1500, &app, [&engine, &backend] {
            auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
            QQuickItem *c = nullptr, *ov = nullptr, *ld = nullptr;
            std::function<void(QQuickItem *)> find = [&](QQuickItem *it) {
                if (it->objectName() == QLatin1String("canvas")) c = it;
                if (it->objectName() == QLatin1String("overview")) ov = it;
                if (it->objectName() == QLatin1String("linkDialog")) ld = it;
                for (QQuickItem *ch : it->childItems()) find(ch);
            };
            if (w) find(w->contentItem());
            if (!c || !ov) { qWarning() << "feattest: items missing"; return; }
            const QString out = qEnvironmentVariable("INKNOTES_FEATTEST");
            auto shot = [w, out](int n) {
                QCoreApplication::processEvents();
                w->grabWindow().save(out + QStringLiteral(".%1.png").arg(n));
            };
            auto send = [w, c](QEvent::Type t, QPointF p) {
                QPointF sp = c->mapToScene(p);
                QMouseEvent e(t, sp, sp, w->mapToGlobal(sp), Qt::LeftButton,
                              t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
                QCoreApplication::sendEvent(w, &e);
            };
            auto stroke = [send](QList<QPointF> pts) {
                send(QEvent::MouseButtonPress, pts.first());
                for (const QPointF &p : pts) send(QEvent::MouseMove, p);
                send(QEvent::MouseButtonRelease, pts.last());
            };
            auto toItem = [c](float px, float py) {
                const float s = c->property("zoom").toFloat();
                Q_UNUSED(s);
                // fit scale: item width / page width; page centred horizontally
                const float fit = std::min(c->width() / 1404.0, c->height() / 1872.0);
                const float ox = std::round((c->width() - 1404 * fit) / 2), oy = 0;
                return QPointF(ox + px * fit, oy + py * fit);
            };
            auto strokes = [&backend] { return (int)backend.page()->layers[0].strokes.size(); };
            backend.setTool(QStringLiteral("ballpoint"));
            QList<QPointF> word;
            for (int i = 0; i <= 20; i++) word << toItem(300 + i * 15, 400 + (i % 2 ? 40 : 0));
            stroke(word);
            backend.setMode(QStringLiteral("lasso"));
            stroke({toItem(250, 330), toItem(700, 330), toItem(700, 500), toItem(250, 500), toItem(250, 330)});
            auto bounds = [&backend] { return backend.editor()->selection_bounds(backend.selection()); };
            inkcore::RectF b0 = bounds();
            // drag the resize handle (bottom-right corner) outwards by half the size
            const QPointF h = toItem(b0.x1, b0.y1) + QPointF(6, 6);
            const float grow = ((b0.x1 - b0.x0) + (b0.y1 - b0.y0)) / 2;
            stroke({h, h + QPointF(grow * 0.5, grow * 0.5) * (c->width() / 1404.0), h + QPointF(grow, grow) * std::min(c->width() / 1404.0, c->height() / 1872.0)});
            inkcore::RectF b1 = bounds();
            qInfo() << "feattest: resize width" << (b0.x1 - b0.x0) << "->" << (b1.x1 - b1.x0) << "top-left" << b0.x0 << b0.y0 << "->" << b1.x0 << b1.y0;
            backend.addLink(QStringLiteral("day"), QStringLiteral("2026-12-08"), QStringLiteral("Tue 8 Dec"));
            backend.addLink(QStringLiteral("task"), QStringLiteral("/niklas/tasks/x.ics"), QStringLiteral("Buy paper"));
            qInfo() << "feattest: links" << backend.links().size();
            shot(1);
            if (ld) {
                QMetaObject::invokeMethod(ld, "open");
                shot(6);
                ld->setProperty("tab", QStringLiteral("task"));
                shot(7);
                QMetaObject::invokeMethod(ld, "closed");
            }
            // moving the selection moves its links too
            const QRectF lr0 = backend.links().value(0).toMap().value(QStringLiteral("rect")).toRectF();
            const QPointF mid = toItem((b1.x0 + b1.x1) / 2, (b1.y0 + b1.y1) / 2);
            stroke({mid, mid + QPointF(0, 100)});
            const QRectF lr1 = backend.links().value(0).toMap().value(QStringLiteral("rect")).toRectF();
            qInfo() << "feattest: link moved with selection" << (lr1.top() - lr0.top());
            // cut, then paste on a new page: same position
            const int before = strokes();
            const inkcore::RectF bc = bounds();
            backend.cutSelection();
            const int afterCut = strokes();
            backend.addPage();
            backend.paste();
            const inkcore::RectF bp = bounds();
            qInfo() << "feattest: cut" << before << "->" << afterCut << "paste on page" << backend.pageIndex() + 1 << "strokes" << strokes()
                    << "same position" << (std::fabs(bp.x0 - bc.x0) < 1 && std::fabs(bp.y0 - bc.y0) < 1);
            backend.clearSelection();
            // page overview operations
            backend.duplicatePageAt(1);
            backend.insertPageAfter(0);
            const int n = backend.pageCount();
            backend.movePage(n - 1, 0);
            backend.deletePageAt(1);
            qInfo() << "feattest: pages" << n << "->" << backend.pageCount() << "current" << backend.pageIndex();
            QMetaObject::invokeMethod(ov, "open");
            QTimer::singleShot(800, [=, &backend]() mutable {
                shot(2);
                QMetaObject::invokeMethod(ov, "closed");
                // PDF import: export this notebook, then import the PDF
                const QString pdf = backend.exportPdf();
                qInfo() << "feattest: exported" << pdf << QFileInfo(pdf).size();
                backend.importPdf(pdf);
                qInfo() << "feattest: imported pages" << backend.pageCount() << "bg" << QString::fromStdString(backend.page()->bg_file) << backend.page()->bg_page;
                shot(4);
                backend.setTool(QStringLiteral("pencil"));
                backend.setMode(QStringLiteral("draw"));
                QList<QPointF> sig;
                for (int i = 0; i <= 30; i++) sig << toItem(200 + i * 25, 1500 + 30 * std::sin(i * 0.6));
                stroke(sig);
                QTimer::singleShot(1500, [=, &backend]() mutable {
                    shot(3);
                    const QString pdf2 = backend.exportPdf();
                    qInfo() << "feattest: annotated export" << pdf2 << QFileInfo(pdf2).size();
                    qInfo() << "feattest: done";
                    QCoreApplication::quit();
                });
            });
        });
    }
    if (qEnvironmentVariableIsSet("INKNOTES_VAULTTEST")) {
        // Edits a FineNotes notebook (its path) the way a person would; the
        // result is then compared with FineNotes' own code. Screenshots go to INKNOTES_SHOTS.<n>.png
        QTimer::singleShot(1000, &app, [&engine, &backend] {
            auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
            QQuickItem *c = nullptr;
            std::function<void(QQuickItem *)> find = [&](QQuickItem *it) {
                if (it->objectName() == QLatin1String("canvas")) c = it;
                for (QQuickItem *ch : it->childItems()) find(ch);
            };
            if (w) find(w->contentItem());
            if (!c) return;
            const auto shot = [w](int n) {
                QCoreApplication::processEvents();
                if (qEnvironmentVariableIsSet("INKNOTES_SHOTS")) w->grabWindow().save(qEnvironmentVariable("INKNOTES_SHOTS") + QStringLiteral(".%1.png").arg(n));
            };
            // pen path in page units
            const auto pen = [&, w, c](const QList<QPointF> &pts) {
                const inkcore::Page *p = backend.page();
                const double fit = std::min(c->width() / p->width, c->height() / p->height), ox = std::round((c->width() - p->width * fit) / 2);
                for (int i = 0; i <= pts.size(); i++) {
                    const QPointF at = c->mapToScene(pts[std::min<qsizetype>(i, pts.size() - 1)] * fit + QPointF(ox, 0));
                    const auto type = i == 0 ? QEvent::MouseButtonPress : i == pts.size() ? QEvent::MouseButtonRelease : QEvent::MouseMove;
                    QMouseEvent e(type, at, at, w->mapToGlobal(at), Qt::LeftButton, i == pts.size() ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
                    QCoreApplication::sendEvent(w, &e);
                }
            };
            const auto wave = [](double x, double y) { QList<QPointF> l; for (int i = 0; i <= 24; i++) l << QPointF(x + i * 12, y + 25 * std::sin(i * 0.7)); return l; };
            const auto n = [&backend] { return (int)backend.page()->layers[0].strokes.size(); };
            backend.openNotebook(qEnvironmentVariable("INKNOTES_VAULTTEST"));
            if (!backend.isOpen()) { qWarning() << "vaulttest: not opened," << backend.status(); QCoreApplication::exit(1); return; }
            qInfo() << "vaulttest: pages" << backend.pageCount() << "strokes" << n() << "edit" << backend.canEdit() << backend.readOnlyReason() << "template" << backend.templateName();
            if (qEnvironmentVariableIsSet("INKNOTES_SHOTS"))
                for (int i = 0; i < backend.pageCount() && i < 12; i++) { backend.goToPage(i); shot(i); }
            backend.goToPage(0);
            const QStringList steps = qEnvironmentVariable("INKNOTES_STEPS", QStringLiteral("draw,erase,move,undo,copypage,addpage,template,wait")).split(',');
            int n0 = 0;
            for (const QString &step : steps) {
                const int before = backend.isOpen() ? n() : 0;
                if (step == QLatin1String("draw")) {
                    for (const char *tool : {"ballpoint", "fineliner", "marker", "highlighter", "pencil", "calligraphy"}) {
                        backend.setTool(QString::fromLatin1(tool));
                        pen(wave(1000, 900 + 80 * (n() - before)));
                    }
                } else if (step == QLatin1String("erase")) {
                    backend.setMode(QStringLiteral("eraseArea"));
                    pen({{1100, 860}, {1100, 1000}});  // through two of the new ones
                    backend.setMode(QStringLiteral("erase"));
                    pen({{1150, 1050}, {1150, 1070}});  // the marker line
                } else if (step == QLatin1String("eraseall")) {
                    backend.setMode(QStringLiteral("eraseArea"));
                    for (int x = 60; x < 1400; x += 260) pen({{double(x), 20}, {double(x), 1900}});
                } else if (step == QLatin1String("moveall")) {
                    backend.setMode(QStringLiteral("lasso"));
                    pen({{2, 2}, {1400, 2}, {1400, 1970}, {2, 1970}, {2, 2}});
                    backend.transformSelection(inkcore::Affine::translate(20, 30));
                    backend.clearSelection();
                } else if (step == QLatin1String("move")) {
                    backend.setMode(QStringLiteral("lasso"));
                    pen({{960, 1100}, {1380, 1100}, {1380, 1400}, {960, 1400}, {960, 1100}});
                    backend.transformSelection(inkcore::Affine::translate(-300, 0));
                    backend.copySelection();
                    backend.paste();
                    backend.clearSelection();
                } else if (step == QLatin1String("undo")) backend.undo();
                else if (step == QLatin1String("redo")) backend.redo();
                else if (step == QLatin1String("copypage")) backend.duplicatePageAt(backend.pageIndex());
                else if (step == QLatin1String("addpage")) backend.addPage();
                else if (step == QLatin1String("last")) backend.goToPage(backend.pageCount() - 1);
                else if (step == QLatin1String("first")) backend.goToPage(0);
                else if (step == QLatin1String("deletepage")) backend.deletePage();
                else if (step == QLatin1String("firsttoend")) backend.movePage(0, backend.pageCount() - 1);
                else if (step == QLatin1String("template")) backend.setTemplate(QStringLiteral("grid"), 2);
                else if (step == QLatin1String("fetch")) backend.fetchChanges();
                else if (step == QLatin1String("back")) backend.goBack();
                else if (step == QLatin1String("closenote")) backend.closeDocument();
                else if (step.startsWith(QLatin1String("tap:"))) {  // tap:<x>:<y> in FineNotes page pixels
                    const QStringList at = step.split(':');
                    const QPointF to = QPointF(at.value(1).toDouble(), at.value(2).toDouble()) * VaultNotebook::kScale;
                    bool hit = false;
                    if (at.size() > 3) {  // tap:<x>:<y>:finger goes through the page view; followed there on view-only pages
                        const inkcore::Page *p = backend.page();
                        const double fit = std::min(c->width() / p->width, c->height() / p->height);
                        const QPoint sp = c->mapToScene(to * fit + QPointF(std::round((c->width() - p->width * fit) / 2), 0)).toPoint();
                        static QPointingDevice *finger = QTest::createTouchDevice();
                        QTest::touchEvent(w, finger).press(0, sp, w);
                        QTest::touchEvent(w, finger).release(0, sp, w);
                        hit = backend.canGoBack();
                    } else hit = backend.followLinkAt(to);
                    qInfo().noquote() << "vaulttest:" << step << (hit ? "link" : "no link") << "->" << (backend.isOpen() ? backend.title() : backend.docPath()) << "page" << backend.pageIndex() + 1 << backend.status();
                    shot(30 + n0++);
                    if (!backend.isOpen()) continue;
                }
                else if (step == QLatin1String("wait")) {
                    QElapsedTimer t;
                    t.start();
                    while (t.elapsed() < 6000) QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
                } else if (step == QLatin1String("pdf")) qInfo() << backend.exportPdf();
                qInfo().noquote() << "vaulttest:" << step << "strokes" << before << "->" << n() << "page" << backend.pageIndex() + 1 << "of" << backend.pageCount() << backend.status();
            }
            shot(20);
            backend.closeNotebook();
            qInfo() << "vaulttest: done" << backend.status();
            QCoreApplication::quit();
        });
    }
    if (qEnvironmentVariableIsSet("INKNOTES_TOUR")) {
        // Screenshots of the vault's screens: INKNOTES_TOUR.<n>.png; INKNOTES_NOTE is an ordinary note
        QTimer::singleShot(1000, &app, [&engine, &backend, &sync] {
            auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
            int k = 0;
            const auto shot = [w, &k] {
                for (int i = 0; i < 5; i++) QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
                w->grabWindow().save(qEnvironmentVariable("INKNOTES_TOUR") + QStringLiteral(".%1.png").arg(k++));
            };
            const auto item = [w](const char *name) { return w->findChild<QQuickItem *>(QLatin1String(name)); };
            shot();
            backend.openVault();
            shot();
            backend.openDocument(qEnvironmentVariable("INKNOTES_NOTE"));
            shot();
            if (auto *v = item("noteView")) {
                qInfo() << "tour: note pages" << v->property("pages").toInt();
                v->setProperty("page", 1);
                shot();
            }
            backend.closeDocument();
            backend.createNotebook(QStringLiteral("Tour: new #1"));
            qInfo() << "tour: created" << backend.isOpen() << backend.title() << backend.canEdit() << backend.pageCount() << backend.templateName() << backend.status();
            if (auto *pk = item("picker")) {
                pk->setProperty("visible", true);
                shot();
                pk->setProperty("visible", false);
            }
            backend.setTemplate(QStringLiteral("dotted"), 1);
            shot();
            backend.closeNotebook();
            if (auto *d = item("syncDialog")) {
                d->setProperty("visible", true);
                shot();
            }
            if (sync.setupFileFound()) {
                sync.setUp();
                QElapsedTimer t;
                t.start();
                while (t.elapsed() < 75000 && sync.state() != QLatin1String("Connected")) QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
                shot();
                backend.openVault();
                shot();
                qInfo() << "tour: vault entries" << backend.notebooks().size() << "after" << t.elapsed() << "ms";
            }
            qInfo() << "tour: done" << sync.state();
            QCoreApplication::quit();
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
