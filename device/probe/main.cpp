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
#include <cstdlib>

static QFile *g_log = nullptr;
static QMutex g_logMutex;

static void logHandler(QtMsgType, const QMessageLogContext &, const QString &msg)
{
    QMutexLocker lock(&g_logMutex);
    const QString line = QDateTime::currentDateTime().toString(Qt::ISODateWithMs) + ' ' + msg + '\n';
    if (g_log) {
        g_log->write(line.toUtf8());
        g_log->flush();
    }
    fputs(line.toUtf8().constData(), stderr);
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

    QFile log(QStringLiteral("/mnt/ext1/inkpad-probe.log"));
    if (log.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
        g_log = &log;
    qInstallMessageHandler(logHandler);
    qInfo() << "---- probe start, QT_QPA_PLATFORM =" << qgetenv("QT_QPA_PLATFORM");

    QGuiApplication app(argc, argv);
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
    if (engine.rootObjects().isEmpty()) {
        qCritical() << "QML failed to load";
        return 1;
    }
    const int rc = app.exec();
    qInfo() << "---- probe exit" << rc;
    return rc;
}

#include "main.moc"
