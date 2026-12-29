#pragma once

#include <QDate>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

class QNetworkReply;

// Task lists on a CalDAV server (VTODO), kept offline-first on the device.
//
// Local changes are applied at once and recorded as pending; sync() first sends
// pending changes (PUT/DELETE with ETag checks), then reloads every list. If the
// server changed a task in the meantime (HTTP 412), the server version wins and the
// status line says so. The raw VTODO is kept and edited in place, so properties
// written by other clients (e.g. Tasks.org) are preserved.
class TaskStore : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList lists READ lists NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool configured READ configured NOTIFY changed)
    Q_PROPERTY(int pending READ pendingCount NOTIFY changed)
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(QDateTime lastSync READ lastSync NOTIFY changed)

public:
    explicit TaskStore(const QString &dataDir, QObject *parent = nullptr);

    QVariantList lists() const;
    QString status() const { return m_status; }
    bool busy() const { return m_busy; }
    bool configured() const { return m_home.isValid() && !m_home.isEmpty(); }
    int pendingCount() const;
    int revision() const { return m_revision; }
    QDateTime lastSync() const { return m_lastSync; }

    // Open tasks of a list (completed ones at the end if requested), sorted by due date.
    Q_INVOKABLE QVariantList tasksOf(const QString &listId, bool includeCompleted) const;
    // Open tasks due on a day; with includeOverdue also open tasks due earlier.
    Q_INVOKABLE QVariantList tasksDue(const QDate &day, bool includeOverdue) const;
    // Open tasks due within [from, to) per day, for the month and week views.
    Q_INVOKABLE QVariantList countsPerDay(const QDate &from, int days) const;

    // `due` is a date (from QML: a Date, or null for none).
    // One task as a map (see tasksOf), or an empty map if the id is unknown.
    Q_INVOKABLE QVariantMap taskById(const QString &taskId) const;
    Q_INVOKABLE QString add(const QString &listId, const QString &title, const QVariant &due);
    Q_INVOKABLE void setCompleted(const QString &taskId, bool completed);
    Q_INVOKABLE void update(const QString &taskId, const QString &title, const QString &notes,
                            const QVariant &due);
    Q_INVOKABLE void remove(const QString &taskId);
    Q_INVOKABLE void sync();
    // Rereads [caldav] from config.ini (after the settings screen changed it).
    Q_INVOKABLE void reloadConfig();

    // The launcher and the planner share cache/tasks.json. Reload it when the
    // other program changed it (call before showing or changing tasks), and let the
    // launcher switch the periodic sync off while another app is in front.
    Q_INVOKABLE void reloadIfChanged();
    void setAutoSync(bool on) { m_auto = on; on ? m_timer.start() : m_timer.stop(); }
    // Older than the update interval, or changes are waiting to be sent.
    bool syncDue() const
    {
        return configured() && (pendingCount() > 0 || !m_lastSync.isValid()
                                || m_lastSync.addMSecs(m_timer.interval()) <= QDateTime::currentDateTime());
    }

signals:
    void changed();

private:
    enum class Pending { None, Put, Delete };

    struct Task
    {
        QString id;      // local id: list id + "/" + resource name
        QString listId;
        QString href;    // resource path on the server
        QString etag;    // empty for tasks not yet on the server
        QByteArray ics;  // full VCALENDAR text
        Pending pending = Pending::None;
        // Parsed fields (derived from ics)
        QString uid, title, notes;
        QDate due;
        bool completed = false;
        int priority = 0;
    };
    struct TaskList
    {
        QString id;     // collection path
        QString name;
        QString color;
    };

    static void parseFields(Task &t);
    void readConfig();
    QVariantMap toMap(const Task &t) const;
    Task *find(const QString &id);

    void load();
    void save() const;
    void setStatus(const QString &s);
    void finishSync(const QString &message);

    // Sync steps
    QNetworkRequest request(const QUrl &url) const;
    void discoverLists();
    void pushNext();
    void pullNext();

    QString m_dir;
    QUrl m_home;
    QString m_user, m_password;
    QNetworkAccessManager m_net;
    QTimer m_timer;
    bool m_auto = true; // periodic sync allowed (off in the background)
    QList<TaskList> m_lists;
    QList<Task> m_tasks;
    QString m_status;
    QDateTime m_lastSync;
    bool m_busy = false;
    int m_revision = 0;
    mutable QDateTime m_fileStamp; // mtime and size of tasks.json at last load/save
    mutable qint64 m_fileSize = -1;
    // Sync state
    QStringList m_pullQueue;
    QStringList m_conflicts;
    QString m_syncError;
};
