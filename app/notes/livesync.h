// Self-hosted LiveSync beside the app: its own command line client, run by
// livesync/livesync.sh for as long as the app is open (and half a minute more).
#pragma once
#include <QObject>
#include <QString>
#include <QTimer>

class LiveSync : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool installed READ installed CONSTANT)              // the client was copied to the device
    Q_PROPERTY(bool configured READ configured NOTIFY changed)      // set up with a server
    Q_PROPERTY(QString state READ state NOTIFY changed)             // for people
    Q_PROPERTY(bool setupFileFound READ setupFileFound NOTIFY changed)
    Q_PROPERTY(QString setupFile READ setupFile CONSTANT)
public:
    explicit LiveSync(const QString &vault, QObject *parent = nullptr);
    bool installed() const;
    bool configured() const;
    bool setupFileFound() const;
    QString state() const { return m_state; }
    QString setupFile() const { return m_dir + QStringLiteral("/livesync-setup.txt"); }
    void start();                       // if it is set up
    Q_INVOKABLE void setUp();           // from the setup file, which is removed
    Q_INVOKABLE void check();           // looks at the client's state now

signals:
    void changed();
    void filesArrived();                // first copy finished

private:
    void launch();
    QString m_vault, m_dir, m_home, m_state, m_word;
    QTimer m_timer;
};
