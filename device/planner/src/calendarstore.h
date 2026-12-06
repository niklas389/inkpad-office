#pragma once

#include "icsparser.h"

#include <QDateTime>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QVariantList>

// Keeps the Proton calendar (read-only ICS share link) on the device:
// fetches it, caches the raw feed for offline use and serves expanded events to QML.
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
    bool configured() const { return !m_url.isEmpty(); }

    // Events overlapping [from, to), as maps: title, location, description, start, end, allDay.
    Q_INVOKABLE QVariantList eventsBetween(const QDateTime &from, const QDateTime &to) const;
    // Number of events per day for a range of days, starting at the date of `from`.
    Q_INVOKABLE QVariantList countsPerDay(const QDateTime &from, int days) const;
    Q_INVOKABLE void refresh();

signals:
    void changed();

private:
    void loadCache();
    void apply(const QByteArray &ics, const QDateTime &fetchedAt);
    void setStatus(const QString &s);

    QString m_dir;
    QString m_url;
    int m_refreshMinutes = 30;
    QNetworkAccessManager m_net;
    QTimer m_timer;
    QList<CalendarEvent> m_events;
    QString m_status;
    QString m_calendarName;
    QDateTime m_lastSync;
    bool m_busy = false;
    int m_revision = 0;
};
