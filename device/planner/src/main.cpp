// InkPad planner: calendar (phase 1, read-only Proton feed).
//
// The start-up sequence follows PocketBook's own Qt apps; see docs/phase0.md for why
// each step is needed on firmware 6.11.

#include "calendarstore.h"
#include "settings.h"
#include "taskstore.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QGuiApplication>
#include <QImage>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMutex>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QScreen>
#include <QTimer>

#include <fcntl.h>
#include <unistd.h>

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

int main(int argc, char *argv[])
{
    const QString dataDir = qEnvironmentVariableIsSet("PLANNER_DATA_DIR")
        ? qEnvironmentVariable("PLANNER_DATA_DIR")
        : QStringLiteral("/mnt/ext1/applications/inkpad-planner");
    QDir().mkpath(dataDir);

    // Log to a file on the device storage; keep it small.
    const QString logPath = dataDir + QStringLiteral("/planner.log");
    const bool truncate = QFileInfo(logPath).size() > 512 * 1024;
    const int fd = open(logPath.toLocal8Bit().constData(),
                        O_WRONLY | O_CREAT | (truncate ? O_TRUNC : O_APPEND), 0644);
    if (fd >= 0) {
        dup2(fd, STDOUT_FILENO);
        dup2(fd, STDERR_FILENO);
        close(fd);
    }
    qInstallMessageHandler(logHandler);

    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "pocketbook2");
    qputenv("QSG_RENDER_LOOP", "threaded");
    QCoreApplication::setSetuidAllowed(true);
    QCoreApplication::addLibraryPath(QStringLiteral("/ebrmain/plugins"));
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);

    QGuiApplication app(argc, argv);
    g_platformHandler = qInstallMessageHandler(logHandler);
    qInfo() << "---- planner start, platform" << QGuiApplication::platformName();

    // One planner at a time. A new start (for example from a home screen widget or a
    // link in the notes app, with other --view/--date/--task options) asks a running
    // planner to quit and then takes over, so its options always apply. Tasks are
    // saved on every change, so quitting loses nothing.
    const QString instanceName = QStringLiteral("inkpad-planner");
    {
        QLocalSocket other;
        other.connectToServer(instanceName);
        if (other.waitForConnected(500)) {
            other.write("quit\n");
            other.waitForBytesWritten(500);
            other.waitForDisconnected(3000);
            qInfo() << "asked the running planner to quit";
        }
    }
    QLocalServer instanceServer;
    QLocalServer::removeServer(instanceName); // stale socket after a crash
    if (!instanceServer.listen(instanceName))
        qWarning() << "single-instance socket unavailable:" << instanceServer.errorString();
    QObject::connect(&instanceServer, &QLocalServer::newConnection, &app, [&instanceServer] {
        QLocalSocket *c = instanceServer.nextPendingConnection();
        QObject::connect(c, &QLocalSocket::readyRead, c, [c] {
            if (c->readAll().startsWith("quit")) {
                qInfo() << "another planner started; quitting";
                QCoreApplication::quit();
            }
        });
    });

    CalendarStore calendar(dataDir);
    TaskStore tasks(dataDir);
    Settings settings(dataDir);
    qInfo().noquote() << "ui language:" << settings.locale();

    QQmlApplicationEngine engine;
    engine.addImportPath(QStringLiteral("/ebrmain/qml"));
    engine.rootContext()->setContextProperty(QStringLiteral("calendar"), &calendar);
    engine.rootContext()->setContextProperty(QStringLiteral("tasks"), &tasks);
    // Window size: the device screen; a fixed device-sized window on the offscreen
    // platform so development screenshots match the InkPad.
    const bool offscreen = QGuiApplication::platformName() == QLatin1String("offscreen");
    const QSize screen = offscreen ? QSize(1404, 1872) : app.primaryScreen()->size();
    engine.rootContext()->setContextProperty(QStringLiteral("windowWidth"), screen.width());
    engine.rootContext()->setContextProperty(QStringLiteral("windowHeight"), screen.height());
    engine.rootContext()->setContextProperty(QStringLiteral("settings"), &settings);
    // Start view and date: "--view day|week|month|tasks" and "--date YYYY-MM-DD" (used by
    // the launcher's widgets), else PLANNER_VIEW / PLANNER_DATE, else week view of today.
    QString startView = qEnvironmentVariable("PLANNER_VIEW", settings.defaultView());
    QString startDateText = qEnvironmentVariable("PLANNER_DATE");
    QString startTask;  // --task <id from cache/tasks.json>: open that task in the editor
    QString startEvent; // --event <uid> (with --date): open that event's popup
    const QStringList args = app.arguments();
    for (int i = 1; i + 1 < args.size(); ++i) {
        if (args[i] == QLatin1String("--view"))
            startView = args[++i];
        else if (args[i] == QLatin1String("--date"))
            startDateText = args[++i];
        else if (args[i] == QLatin1String("--task"))
            startTask = args[++i];
        else if (args[i] == QLatin1String("--event"))
            startEvent = args[++i];
    }
    const QDate startDay = QDate::fromString(startDateText, Qt::ISODate);
    engine.rootContext()->setContextProperty(QStringLiteral("startTask"), startTask);
    engine.rootContext()->setContextProperty(QStringLiteral("startEvent"), startEvent);
    engine.rootContext()->setContextProperty(QStringLiteral("startView"), startView);
    engine.rootContext()->setContextProperty(
        QStringLiteral("startDate"),
        startDay.isValid() ? QDateTime(startDay, QTime(12, 0)) : QDateTime::currentDateTime());
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, [](const QList<QQmlError> &w) {
        for (const auto &e : w)
            qWarning().noquote() << "qml:" << e.toString();
    });
    engine.load(QUrl(QStringLiteral("qrc:/planner/Main.qml")));
    if (engine.rootObjects().isEmpty()) {
        qCritical() << "QML failed to load";
        return 1;
    }

    // Development aid: render one frame to a PNG and quit (used with the offscreen platform).
    if (qEnvironmentVariableIsSet("PLANNER_SCREENSHOT")) {
        auto *win = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QTimer::singleShot(0, &tasks, &TaskStore::sync);
        QTimer::singleShot(0, &calendar, &CalendarStore::refresh);
        // PLANNER_TAP=x,y[;x,y...] taps before the screenshot, 400 ms apart.
        const QStringList taps = qEnvironmentVariable("PLANNER_TAP").split(QLatin1Char(';'), Qt::SkipEmptyParts);
        for (int i = 0; i < taps.size(); ++i) {
            const QStringList xy = taps[i].split(QLatin1Char(','));
            if (xy.size() != 2)
                continue;
            const QPointF pt(xy[0].toDouble(), xy[1].toDouble());
            QTimer::singleShot(1500 + 400 * i, &app, [win, pt] {
                QMouseEvent press(QEvent::MouseButtonPress, pt, win->mapToGlobal(pt), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QMouseEvent release(QEvent::MouseButtonRelease, pt, win->mapToGlobal(pt), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                QCoreApplication::sendEvent(win, &press);
                QCoreApplication::sendEvent(win, &release);
            });
        }
        QTimer::singleShot(3000, &app, [win] {
            win->grabWindow().save(qEnvironmentVariable("PLANNER_SCREENSHOT"));
            QCoreApplication::quit();
        });
    } else {
        QTimer::singleShot(0, &calendar, &CalendarStore::refresh);
        QTimer::singleShot(0, &tasks, &TaskStore::sync);
    }

    // Battery: no periodic updates while another app is in front (the home gesture leaves
    // the planner running). Back in front: reread the caches, which the launcher shares,
    // and update only what is older than its interval. A change made just before leaving
    // is still sent (TaskStore's own 1.5 s timer).
    QObject::connect(&app, &QGuiApplication::applicationStateChanged, [&](Qt::ApplicationState st) {
        const bool active = st == Qt::ApplicationActive;
        qInfo() << (active ? "in front: updates on" : "in background: updates off");
        calendar.setAutoRefresh(active);
        tasks.setAutoSync(active);
        if (active) {
            tasks.reloadIfChanged();
            calendar.reloadIfChanged();
            if (tasks.syncDue())
                tasks.sync();
            if (calendar.refreshDue())
                calendar.refresh();
        }
    });

    const int rc = app.exec();
    qInfo() << "---- planner exit" << rc;
    return rc;
}
