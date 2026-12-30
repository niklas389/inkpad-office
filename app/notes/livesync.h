// Self-hosted LiveSync beside the app: its own command line client, run by
// livesync/livesync.sh. It runs only while the app is in use (in front, not
// locked, touched in the last minutes) and Wi-Fi is on: its connection would
// otherwise keep Wi-Fi on, and Wi-Fi keeps the InkPad from sleeping.
#pragma once
#include <QElapsedTimer>
#include <QFile>
#include <QObject>
#include <QString>
#include <QTimer>

class LiveSync : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool installed READ installed CONSTANT)              // the client was copied to the device
    Q_PROPERTY(bool configured READ configured NOTIFY changed)      // set up with a server
    Q_PROPERTY(QString state READ state NOTIFY changed)             // for people
    Q_PROPERTY(bool online READ online NOTIFY changed)
    Q_PROPERTY(bool unsent READ unsent NOTIFY changed)              // changes still only on this device
    Q_PROPERTY(bool setupFileFound READ setupFileFound NOTIFY changed)
    Q_PROPERTY(QString setupFile READ setupFile CONSTANT)
public:
    explicit LiveSync(const QString &vault, QObject *parent = nullptr);
    bool installed() const;
    bool configured() const;
    bool setupFileFound() const;
    QString state() const { return m_state; }
    QString setupFile() const { return m_dir + QStringLiteral("/livesync-setup.txt"); }
    bool online() const { return m_online; }
    bool unsent() const { return QFile::exists(file("unsent")); }
    void start();
    void leave();                       // the app ends
    void written();                     // the app wrote into the vault
    Q_INVOKABLE void setUp();           // from the setup file, which is removed
    Q_INVOKABLE void connectWifi();     // only when asked to: Wi-Fi costs battery
    Q_INVOKABLE void check();           // looks at the client's state now

signals:
    void changed();
    void filesArrived();                // first copy finished
    void inUseChanged(bool inUse);      // in front, unlocked, touched lately

protected:
    bool eventFilter(QObject *o, QEvent *e) override;  // any touch counts as use

private:
    void tick();
    void ask(const char *want);         // tells the script; starts it for "run"
    bool scriptRuns() const;
    QString file(const char *name) const { return m_dir + QStringLiteral("/livesync/") + QLatin1String(name); }
    QString m_vault, m_dir, m_home, m_state, m_word;
    QByteArray m_want;
    QTimer m_timer;
    QElapsedTimer m_input, m_launched, m_written, m_connected;
    int m_idleMs;
    int m_away = 0;                     // looks in a row at which the app was not in front, or locked
    bool m_inUse = true, m_online = true;
    bool m_doubt = false;               // the system said "not in front" or "locked" while the app was touched
};
