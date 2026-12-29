#pragma once

#include "icsparser.h"

#include <QDateTime>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QVariantList>

// Keeps read-only ICS calendars (Proton share link and any other subscription) on the
// device: fetches them, caches the raw feeds for offline use and serves the merged,
// expanded events to QML. Config: [proton] ics_url (first calendar, kept for
// compatibility) and [calendar1], [calendar2], ... with name, ics_url, marker.
class CalendarStore : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QDateTime lastSync READ lastSync NOTIFY changed)
    Q_PROPERTY(QString calendarName READ calendarName NOTIFY changed)
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(bool configured READ configured NOTIFY changed)

public:
    // dataDir holds config.ini and the cache.
    explicit CalendarStore(const QString &dataDir, QObject *parent = nullptr);

    QString status() const { return m_status; }
    bool busy() const { return m_busy; }
    QDateTime lastSync() const { return m_lastSync; }
    QString calendarName() const { return m_calendarName; }
    int revision() const { return m_revision; }
    bool configured() const { return !m_sources.isEmpty(); }
    // name and marker of each calendar, in config order.
    Q_INVOKABLE QVariantList calendars() const;

    // Events overlapping [from, to), as maps: title, location, description, start, end,
    // allDay, uid, calendar (name), marker, icon (the calendar's tag).
    Q_INVOKABLE QVariantList eventsBetween(const QDateTime &from, const QDateTime &to) const;
    // Number of events per day for a range of days, starting at the date of `from`.
    Q_INVOKABLE QVariantList countsPerDay(const QDateTime &from, int days) const;
    Q_INVOKABLE void refresh();
    // Rereads config.ini (after the settings screen changed it) and updates.
    Q_INVOKABLE void reloadConfig();
    // Reread cache files the planner updated; periodic refresh on/off.
    Q_INVOKABLE void reloadIfChanged();
    void setAutoRefresh(bool on) { m_auto = on; on ? m_timer.start() : m_timer.stop(); }
    // Older than the update interval.
    bool refreshDue() const
    {
        return configured() && (!m_lastSync.isValid()
                                || m_lastSync.addMSecs(m_timer.interval()) <= QDateTime::currentDateTime());
    }

signals:
    void changed();

private:
    struct Source {
        QString configName;
        QString feedName; // the feed's X-WR-CALNAME
        QString name;     // shown: configName, else feedName, else "Calendar N"
        QString marker;   // optional short tag text, e.g. "A"
        QString icon;     // optional tag icon name (qml/icons/<name>.svg)
        QString url;
        QString cacheFile;
        QList<CalendarEvent> events;
        QDateTime fetchedAt;
        QString error;    // last update error, empty if fine
        bool loaded = false;
    };

    void readConfig();
    void loadCache(Source &s);
    bool apply(Source &s, const QByteArray &ics, const QDateTime &fetchedAt);
    void rebuild();
    void finishRefresh();
    void setStatus(const QString &s);

    QString m_dir;
    QList<Source> m_sources;
    int m_pending = 0;
    bool m_configPending = false;
    bool m_anyFetched = false;
    QNetworkAccessManager m_net;
    QTimer m_timer;
    bool m_auto = true; // periodic update allowed (off in the background)
    QVariantMap toMap(int index) const;
    QList<CalendarEvent> m_events;   // all calendars, sorted by start
    QList<int> m_eventSource;        // index into m_sources per event
    QString m_status;
    QString m_calendarName;
    QDateTime m_lastSync;
    bool m_busy = false;
    int m_revision = 0;
};
