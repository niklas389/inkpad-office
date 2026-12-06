#include "calendarstore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkReply>
#include <QSaveFile>
#include <QSettings>

namespace {
// Expanded window around today. Recurrences are expanded once per sync.
constexpr int kDaysBack = 400;
constexpr int kDaysAhead = 800;
}

CalendarStore::CalendarStore(const QString &dataDir, QObject *parent)
    : QObject(parent), m_dir(dataDir)
{
    QDir().mkpath(m_dir + QStringLiteral("/cache"));
    QSettings cfg(m_dir + QStringLiteral("/config.ini"), QSettings::IniFormat);
    m_url = cfg.value(QStringLiteral("proton/ics_url")).toString().trimmed();
    m_refreshMinutes = qMax(5, cfg.value(QStringLiteral("proton/refresh_minutes"), 30).toInt());

    m_timer.setInterval(m_refreshMinutes * 60 * 1000);
    connect(&m_timer, &QTimer::timeout, this, &CalendarStore::refresh);
    m_timer.start();

    loadCache();
    if (m_url.isEmpty())
        setStatus(QStringLiteral("No calendar link set. Put ics_url into %1/config.ini").arg(m_dir));
}

void CalendarStore::setStatus(const QString &s)
{
    m_status = s;
    qInfo().noquote() << "calendar:" << s;
    emit changed();
}

void CalendarStore::loadCache()
{
    QFile f(m_dir + QStringLiteral("/cache/proton.ics"));
    if (!f.open(QIODevice::ReadOnly))
        return;
    apply(f.readAll(), QFileInfo(f).lastModified());
    setStatus(QStringLiteral("Showing saved calendar"));
}

void CalendarStore::apply(const QByteArray &ics, const QDateTime &fetchedAt)
{
    const QDateTime today(QDate::currentDate(), QTime(0, 0));
    ParseResult r = parseIcs(ics, today.addDays(-kDaysBack), today.addDays(kDaysAhead));
    if (!r.error.isEmpty()) {
        setStatus(r.error);
        return;
    }
    m_events = std::move(r.events);
    m_calendarName = r.calendarName;
    m_lastSync = fetchedAt;
    ++m_revision;
    qInfo() << "calendar: parsed" << r.masterEvents << "events," << m_events.size() << "occurrences";
    emit changed();
}

void CalendarStore::refresh()
{
    if (m_url.isEmpty() || m_busy)
        return;
    QString url = m_url;
    // Proton shares links as webcal:// in some places.
    if (url.startsWith(QLatin1String("webcal://")))
        url.replace(0, 6, QStringLiteral("https"));
    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(30000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    m_busy = true;
    setStatus(QStringLiteral("Updating..."));
    QNetworkReply *reply = m_net.get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        m_busy = false;
        const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError) {
            // Never log the URL: it contains the calendar's decryption key.
            setStatus(QStringLiteral("Update failed (%1). Showing saved calendar.")
                          .arg(http ? QStringLiteral("HTTP %1").arg(http) : reply->errorString()));
            return;
        }
        const QByteArray body = reply->readAll();
        if (!body.contains("BEGIN:VCALENDAR")) {
            setStatus(QStringLiteral("Update failed: the link did not return a calendar."));
            return;
        }
        QSaveFile out(m_dir + QStringLiteral("/cache/proton.ics"));
        if (out.open(QIODevice::WriteOnly)) {
            out.write(body);
            out.commit();
        }
        apply(body, QDateTime::currentDateTime());
        setStatus(QStringLiteral("Up to date"));
    });
}

static QVariantMap toMap(const CalendarEvent &e)
{
    return {
        {QStringLiteral("title"), e.title},
        {QStringLiteral("location"), e.location},
        {QStringLiteral("description"), e.description},
        {QStringLiteral("start"), e.start},
        {QStringLiteral("end"), e.end},
        {QStringLiteral("allDay"), e.allDay},
    };
}

QVariantList CalendarStore::eventsBetween(const QDateTime &from, const QDateTime &to) const
{
    QVariantList out;
    for (const CalendarEvent &e : m_events) {
        if (e.start >= to)
            break; // sorted by start
        if (e.end > from || (e.end == e.start && e.start >= from))
            out.append(toMap(e));
    }
    return out;
}

QVariantList CalendarStore::countsPerDay(const QDateTime &from, int days) const
{
    const QDate first = from.date();
    QList<int> counts(days, 0);
    const QDateTime rangeStart(first, QTime(0, 0));
    const QDateTime rangeEnd = rangeStart.addDays(days);
    for (const CalendarEvent &e : m_events) {
        if (e.start >= rangeEnd)
            break;
        if (e.end <= rangeStart && !(e.end == e.start && e.start >= rangeStart))
            continue;
        // Count the event on every day it touches (end is exclusive).
        QDate d = qMax(e.start.date(), first);
        const QDateTime lastMoment = e.end > e.start ? e.end.addMSecs(-1) : e.start;
        const QDate last = qMin(lastMoment.date(), first.addDays(days - 1));
        for (; d <= last; d = d.addDays(1))
            ++counts[first.daysTo(d)];
    }
    QVariantList out;
    for (int c : counts)
        out.append(c);
    return out;
}
