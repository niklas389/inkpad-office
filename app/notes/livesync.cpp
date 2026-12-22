#include "livesync.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QtDebug>

LiveSync::LiveSync(const QString &vault, QObject *parent) : QObject(parent), m_vault(vault) {
    m_dir = qEnvironmentVariable("INKNOTES_LOG_DIR", QStringLiteral("/mnt/ext1/inkpad-office"));
    m_home = qEnvironmentVariable("INKNOTES_LIVESYNC", QStringLiteral("/mnt/ext1/applications/inkpad-livesync"));
    m_timer.setInterval(4000);
    connect(&m_timer, &QTimer::timeout, this, &LiveSync::check);
    check();
}

bool LiveSync::installed() const { return QFile::exists(m_home + QStringLiteral("/livesync.sh")); }
bool LiveSync::configured() const { return QFile::exists(m_dir + QStringLiteral("/livesync/settings.json")); }
bool LiveSync::setupFileFound() const { return QFile::exists(setupFile()); }

void LiveSync::start() {
    if (installed() && configured()) launch();
}

void LiveSync::launch() {
    // detached: it outlives the app by a little, to send the last changes
    const QStringList args{m_home + QStringLiteral("/livesync.sh"), m_dir + QStringLiteral("/livesync"), m_vault,
                           QString::number(QCoreApplication::applicationPid())};
    qint64 pid = 0;
    const bool ok = QProcess::startDetached(QStringLiteral("/bin/sh"), args, m_dir, &pid);
    qInfo() << "LiveSync client started:" << ok << pid;
    m_timer.start();
}

void LiveSync::setUp() {
    if (!installed() || !setupFileFound()) return check();
    QDir().mkpath(m_dir + QStringLiteral("/livesync"));
    const QString to = m_dir + QStringLiteral("/livesync/setup.txt");
    QFile::remove(to);
    if (!QFile::rename(setupFile(), to)) return;
    QFile::remove(m_dir + QStringLiteral("/livesync/status"));
    launch();
    check();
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
    QFile f(m_dir + QStringLiteral("/livesync/status"));
    const QString word = f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).section(' ', 0, 0).trimmed() : QString();
    QString s;
    if (!installed()) s = QStringLiteral("Not installed");
    else if (word == QLatin1String("setup")) s = QStringLiteral("Reading the setup");
    else if (word == QLatin1String("badsetup")) s = QStringLiteral("The setup URI or its passphrase was not accepted");
    else if (word == QLatin1String("notempty")) s = QStringLiteral("The vault folder is not empty: rename it, then set up again");
    else if (!configured()) s = QStringLiteral("Not set up");
    else if (word == QLatin1String("first")) s = QStringLiteral("First copy of the vault is running");
    else if (word == QLatin1String("retry")) s = QStringLiteral("No connection to the server, trying again");
    else if (word == QLatin1String("starting")) {
        const QString last = lastLine(m_dir + QStringLiteral("/livesync/livesync.log"));
        s = last.contains(QLatin1String("Poll error")) || last.contains(QLatin1String("consecutive failures"))
                ? QStringLiteral("No connection to the server, trying again")
            : last.contains(QLatin1String("Polling mode")) || last.contains(QLatin1String("recovered")) ? QStringLiteral("Connected")
                                                                                                         : QStringLiteral("Connecting");
    } else s = QStringLiteral("Stopped");
    if (m_word == QLatin1String("first") && word == QLatin1String("starting")) emit filesArrived();
    m_word = word;
    if (s != m_state) qInfo() << "LiveSync:" << s;
    m_state = s;
    emit changed();
}
