#include "livesync.h"
#include "inkbridge.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QProcess>
#include <QtDebug>
#include <cstdio>

static const int kLookMs = 2000, kLookAwayMs = 10000;  // how often use is looked at
static const int kSentMs = 12000;                     // connected this long after a write: it was sent

LiveSync::LiveSync(const QString &vault, QObject *parent) : QObject(parent), m_vault(vault) {
    m_dir = qEnvironmentVariable("INKNOTES_LOG_DIR", QStringLiteral("/mnt/ext1/inkpad-office"));
    m_home = qEnvironmentVariable("INKNOTES_LIVESYNC", QStringLiteral("/mnt/ext1/applications/inkpad-livesync"));
    const int s = qEnvironmentVariableIntValue("INKNOTES_SYNC_IDLE_S");
    m_idleMs = (s > 0 ? s : 120) * 1000;
    connect(&m_timer, &QTimer::timeout, this, &LiveSync::tick);
    check();
}

bool LiveSync::installed() const { return QFile::exists(m_home + QStringLiteral("/livesync.sh")); }
bool LiveSync::configured() const { return QFile::exists(m_dir + QStringLiteral("/livesync/settings.json")); }
bool LiveSync::setupFileFound() const { return QFile::exists(setupFile()); }

void LiveSync::start() {
    m_input.start();
    qApp->installEventFilter(this);
    // The plugin's word that the app came to the front is only a hint to look now.
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState s) {
        qInfo() << "application state" << int(s);
        if (s == Qt::ApplicationActive) tick();
    });
    m_timer.start(kLookMs);
    tick();
}

bool LiveSync::eventFilter(QObject *, QEvent *e) {
    switch (e->type()) {
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::MouseButtonPress:
    case QEvent::MouseMove:
    case QEvent::KeyPress:
        m_input.start();
        if (m_away >= 2 && !m_doubt) {
            const inkbridge::Use u = inkbridge::use();
            if (!u.front || u.locked) {  // yet it is touched: then only the time since the last touch counts
                qWarning() << "in use against the system's word: front" << u.front << "locked" << u.locked;
                m_doubt = true;
            }
        }
        if (!m_inUse) QTimer::singleShot(0, this, &LiveSync::tick);
        break;
    default:
        break;
    }
    return false;
}

bool LiveSync::scriptRuns() const {
    QFile pid(file("pid"));
    if (!pid.open(QIODevice::ReadOnly)) return false;
    // by name: after a restart the number may belong to another program
    QFile cmd(QStringLiteral("/proc/") + QString::fromLatin1(pid.readAll().trimmed()) + QStringLiteral("/cmdline"));
    return cmd.open(QIODevice::ReadOnly) && cmd.readAll().contains("livesync.sh");
}

void LiveSync::ask(const char *want) {
    if (m_want != want) {
        QDir().mkpath(m_dir + QStringLiteral("/livesync"));
        // moved into place, so that the script never reads half a word
        QFile f(file("want.new"));
        if (!f.open(QIODevice::WriteOnly) || f.write(want) < 0 || f.write("\n") < 0) return;
        f.close();
        if (::rename(QFile::encodeName(file("want.new")).constData(), QFile::encodeName(file("want")).constData()) != 0) return;
        m_want = want;
        m_launched.invalidate();
        qInfo() << "LiveSync client told to" << want;
    }
    if (m_want != "run" || scriptRuns() || (m_launched.isValid() && m_launched.elapsed() < 10000)) return;
    // detached: it outlives the app by a little, to send the last changes
    const QStringList args{m_home + QStringLiteral("/livesync.sh"), m_dir + QStringLiteral("/livesync"), m_vault,
                           QString::number(QCoreApplication::applicationPid())};
    qint64 pid = 0;
    const bool ok = QProcess::startDetached(QStringLiteral("/bin/sh"), args, m_dir, &pid);
    m_launched.start();
    m_connected.invalidate();
    qInfo() << "LiveSync client started:" << ok << pid;
}

// Decides whether the client should run now.
void LiveSync::tick() {
    inkbridge::Use use = inkbridge::use();
    if (m_doubt) use.front = true, use.locked = false;
    // The first copy is long and starts over when it is stopped: it goes on
    // while the app is in front, touched or not.
    const bool first = QFile::exists(file("setup.txt")) || (configured() && !QFile::exists(file("ready")));
    if (use.front && (!use.locked || first)) {
        if (m_away > 0) m_input.start();  // coming back is use
        m_away = 0;
    } else {
        m_away++;  // two looks, so that a stroke just written is saved by now
    }
    const bool inUse = m_away < 2 && (first || m_input.elapsed() < m_idleMs);
    m_online = use.online;
    if (inUse != m_inUse) {
        m_inUse = inUse;
        qInfo() << "in use:" << inUse << "front" << use.front << "locked" << use.locked << "Wi-Fi" << use.online;
        emit inUseChanged(inUse);
    }
    const int every = m_away < 2 ? kLookMs : kLookAwayMs;
    if (m_timer.interval() != every) m_timer.setInterval(every);

    if (installed() && (configured() || QFile::exists(file("setup.txt")))) {
        if (inUse && m_online) ask("run");
        else if (m_want == "run") ask(m_online && QFile::exists(file("unsent")) ? "send" : "stop");
    }
    check();
}

void LiveSync::leave() {
    if (m_want == "run") ask(m_online && QFile::exists(file("unsent")) ? "send" : "stop");
}

// Remembered in a file: what was written without Wi-Fi is still to be sent
// after the app was closed and opened again.
void LiveSync::written() {
    m_written.start();
    if (!configured() || QFile::exists(file("unsent"))) return;
    QFile f(file("unsent"));
    if (!f.open(QIODevice::WriteOnly)) qWarning() << "cannot note unsent changes";
}

void LiveSync::connectWifi() {
    inkbridge::connect_wifi();
}

void LiveSync::setUp() {
    if (!installed() || !setupFileFound()) return check();
    ask("stop");
    QDir().mkpath(m_dir + QStringLiteral("/livesync"));
    const QString to = file("setup.txt");
    QFile::remove(to);
    if (!QFile::rename(setupFile(), to)) return;
    QFile::remove(file("status"));
    tick();
}

static QString lastLine(const QString &file) {
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) return {};
    f.seek(std::max<qint64>(0, f.size() - 3000));
    const QList<QByteArray> lines = f.readAll().split('\n');
    for (auto it = lines.rbegin(); it != lines.rend(); ++it)
        for (const char *known : {"[Daemon]", "[Error]", "[Notice]"})
            if (it->contains(known)) return QString::fromUtf8(*it).trimmed();
    return {};
}

void LiveSync::check() {
    QFile f(file("status"));
    const QString word = f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).section(' ', 0, 0).trimmed() : QString();
    QString s;
    if (!installed()) s = QStringLiteral("Not installed");
    else if (word == QLatin1String("setup")) s = QStringLiteral("Reading the setup");
    else if (word == QLatin1String("badsetup")) s = QStringLiteral("The setup URI or its passphrase was not accepted");
    else if (word == QLatin1String("notempty")) s = QStringLiteral("The vault folder is not empty: rename it, then set up again");
    else if (!configured()) s = QStringLiteral("Not set up");
    else if (!m_inUse) s = QStringLiteral("Paused while the app is not in use");
    else if (!m_online) s = unsent() ? QStringLiteral("Wi-Fi is off, changes not sent yet") : QStringLiteral("Waiting for Wi-Fi");
    else if (word == QLatin1String("first")) s = QStringLiteral("First copy of the vault is running");
    else if (word == QLatin1String("retry")) s = QStringLiteral("No connection to the server, trying again");
    else if (word == QLatin1String("starting")) {
        const QString last = lastLine(file("livesync.log"));
        s = last.contains(QLatin1String("Poll error")) || last.contains(QLatin1String("consecutive failures"))
                ? QStringLiteral("No connection to the server, trying again")
            : last.contains(QLatin1String("Polling mode")) || last.contains(QLatin1String("recovered")) ? QStringLiteral("Connected")
                                                                                                         : QStringLiteral("Connecting");
    } else s = QStringLiteral("Connecting");  // the client is about to start
    if (s != QLatin1String("Connected")) m_connected.invalidate();
    else if (!m_connected.isValid()) m_connected.start();
    if (m_connected.isValid() && m_connected.elapsed() > kSentMs && (!m_written.isValid() || m_written.elapsed() > kSentMs))
        QFile::remove(file("unsent"));
    if (m_word == QLatin1String("first") && word == QLatin1String("starting")) emit filesArrived();
    m_word = word;
    if (s != m_state) qInfo() << "LiveSync:" << s;
    m_state = s;
    emit changed();
}
