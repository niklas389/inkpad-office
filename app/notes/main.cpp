// InkPad Notes: handwritten notebooks for the PocketBook InkPad One.
// Start-up follows the recipe found in the device probe (docs/phase0.md on the
// calendar branch): pocketbook2 platform, threaded software scene graph,
// setuid allowed, libinkview linked at start, explicitly sized root window.
#include <QDateTime>
#include <QDir>
#include <QGuiApplication>
#include <QMutex>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QTimer>
#include <functional>
#include <QMouseEvent>
#include <QQuickItem>
#include <csignal>
#include <execinfo.h>
#include <fcntl.h>
#include <unistd.h>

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

static void crashHandler(int sig) {
    char buf[64];
    int n = snprintf(buf, sizeof buf, "\n!!!! fatal signal %d, backtrace:\n", sig);
    ssize_t r = write(STDERR_FILENO, buf, n);
    (void)r;
    void *frames[64];
    backtrace_symbols_fd(frames, backtrace(frames, 64), STDERR_FILENO);
    signal(sig, SIG_DFL);
    raise(sig);
}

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
    for (int sig : {SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE}) signal(sig, crashHandler);
    qInstallMessageHandler(logHandler);
    qInfo() << "---- InkPad Notes start, pid" << getpid() << "uid" << getuid();

    QGuiApplication app(argc, argv);
    g_platformHandler = qInstallMessageHandler(logHandler);
    // the platform plugin may install its own crash handlers; ours print a backtrace
    for (int sig : {SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE}) signal(sig, crashHandler);
    qInfo() << "platform" << QGuiApplication::platformName() << "Qt" << qVersion();

    qmlRegisterType<PageCanvas>("InkNotes", 1, 0, "PageCanvas");
    qmlRegisterUncreatableType<NotesBackend>("InkNotes", 1, 0, "NotesBackend", QStringLiteral("use 'notes'"));
    NotesBackend backend;

    QQmlApplicationEngine engine;
    engine.addImportPath(QStringLiteral("/ebrmain/qml"));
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
            backend.setMode(QStringLiteral("eraseArea"));
            stroke({QPointF(600, 1150), QPointF(600, 1450)});
            backend.setMode(QStringLiteral("lasso"));
            stroke({QPointF(150, 1300), QPointF(1250, 1300), QPointF(1250, 1450), QPointF(150, 1450), QPointF(150, 1300)});
            qInfo() << "selftest: selection" << backend.hasSelection();
            stroke({QPointF(400, 1380), QPointF(400, 1500)});  // drag selection down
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
