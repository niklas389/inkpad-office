#include "calendarstore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkReply>
#include <QSaveFile>
#include <QSettings>

#include <algorithm>

namespace {
// Expanded window around today. Recurrences are expanded once per sync.
constexpr int kDaysBack = 400;
constexpr int kDaysAhead = 800;
}

CalendarStore::CalendarStore(const QString &dataDir, QObject *parent)
    : QObject(parent), m_dir(dataDir)
{
    QDir().mkpath(m_dir + QStringLiteral("/cache"));
    m_timer.callOnTimeout(this, &CalendarStore::refresh);
    readConfig();
}

void CalendarStore::readConfig()
{
    QSettings cfg(m_dir + QStringLiteral("/config.ini"), QSettings::IniFormat);
    QList<Source> sources;
    auto add = [&](const QString &section) {
        const QString url = cfg.value(section + QStringLiteral("/ics_url")).toString().trimmed();
        if (url.isEmpty())
            return;
        Source s;
        s.url = url;
        s.configName = cfg.value(section + QStringLiteral("/name")).toString().trimmed();
        s.marker = cfg.value(section + QStringLiteral("/marker")).toString().trimmed();
        s.icon = cfg.value(section + QStringLiteral("/icon")).toString().trimmed();
        s.cacheFile = m_dir + QStringLiteral("/cache/") + section + QStringLiteral(".ics");
        sources.append(s);
    };
    add(QStringLiteral("proton"));
    // [calendar1] ... [calendar20]; gaps are allowed.
    for (int i = 1; i <= 20; ++i)
        add(QStringLiteral("calendar%1").arg(i));
    m_sources = sources;

    const int minutes = qMax(5, cfg.value(QStringLiteral("proton/refresh_minutes"), 30).toInt());
    m_timer.setInterval(minutes * 60 * 1000);
    if (m_auto)
        m_timer.start();

    bool anyCache = false;
    for (Source &s : m_sources) {
        loadCache(s);
        anyCache |= s.loaded;
    }
    rebuild();
    if (m_sources.isEmpty())
        setStatus(QStringLiteral("No calendar link set. Put ics_url into %1/config.ini").arg(m_dir));
    else if (anyCache)
        setStatus(QStringLiteral("Showing saved calendar"));
}

void CalendarStore::reloadConfig()
{
    if (m_busy) {
        // Replies refer to sources by index; apply the new config once they are in.
        m_configPending = true;
        return;
    }
    readConfig();
    refresh();
}

void CalendarStore::setStatus(const QString &s)
{
    m_status = s;
    qInfo().noquote() << "calendar:" << s;
    emit changed();
}

void CalendarStore::reloadIfChanged()
{
    if (m_busy)
        return;
    bool any = false;
    for (Source &s : m_sources) {
        const QFileInfo fi(s.cacheFile);
        if (fi.exists() && (!s.loaded || fi.lastModified() > s.fetchedAt)) {
            loadCache(s);
            any = true;
        }
    }
    if (any) {
        rebuild();
        emit changed();
    }
}

void CalendarStore::loadCache(Source &s)
{
    QFile f(s.cacheFile);
    if (!f.open(QIODevice::ReadOnly))
        return;
    apply(s, f.readAll(), QFileInfo(f).lastModified());
}

bool CalendarStore::apply(Source &s, const QByteArray &ics, const QDateTime &fetchedAt)
{
    const QDateTime today(QDate::currentDate(), QTime(0, 0));
    ParseResult r = parseIcs(ics, today.addDays(-kDaysBack), today.addDays(kDaysAhead));
    if (!r.error.isEmpty()) {
        s.error = r.error;
        return false;
    }
    s.events = std::move(r.events);
    s.feedName = r.calendarName;
    s.fetchedAt = fetchedAt;
    s.loaded = true;
    qInfo() << "calendar: parsed" << r.masterEvents << "events," << s.events.size() << "occurrences";
    return true;
}

void CalendarStore::rebuild()
{
    m_events.clear();
    m_eventSource.clear();
    QList<std::pair<const CalendarEvent *, int>> all;
    QStringList names;
    QDateTime oldest;
    for (int i = 0; i < m_sources.size(); ++i) {
        Source &s = m_sources[i];
        s.name = !s.configName.isEmpty() ? s.configName
               : !s.feedName.isEmpty()   ? s.feedName
                                         : QStringLiteral("Calendar %1").arg(i + 1);
        names << s.name;
    }
    for (int i = 0; i < m_sources.size(); ++i) {
        const Source &s = m_sources[i];
        for (const CalendarEvent &e : s.events)
            all.append({&e, i});
        if (s.loaded && (!oldest.isValid() || s.fetchedAt < oldest))
            oldest = s.fetchedAt;
    }
    std::stable_sort(all.begin(), all.end(),
                     [](const auto &a, const auto &b) { return a.first->start < b.first->start; });
    m_events.reserve(all.size());
    for (const auto &p : all) {
        m_events.append(*p.first);
        m_eventSource.append(p.second);
    }
    m_calendarName = names.join(QStringLiteral(", "));
    m_lastSync = oldest; // the least recently updated calendar
    ++m_revision;
    emit changed();
}

void CalendarStore::refresh()
{
    if (m_sources.isEmpty() || m_busy)
        return;
    m_busy = true;
    m_pending = m_sources.size();
    setStatus(QStringLiteral("Updating..."));
    for (int i = 0; i < m_sources.size(); ++i) {
        QString url = m_sources[i].url;
        // Calendar links are often shared as webcal://.
        if (url.startsWith(QLatin1String("webcal://")))
            url.replace(0, 6, QStringLiteral("https"));
        QNetworkRequest req{QUrl(url)};
        req.setTransferTimeout(30000);
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        QNetworkReply *reply = m_net.get(req);
        connect(reply, &QNetworkReply::finished, this, [this, reply, i] {
            reply->deleteLater();
            Source &s = m_sources[i];
            const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray body = reply->readAll();
            if (reply->error() != QNetworkReply::NoError) {
                // Never log the URL: share links contain the calendar's key.
                s.error = http ? QStringLiteral("HTTP %1").arg(http) : reply->errorString();
            } else if (!body.contains("BEGIN:VCALENDAR")) {
                s.error = QStringLiteral("no calendar");
            } else if (apply(s, body, QDateTime::currentDateTime())) {
                s.error.clear();
                QSaveFile out(s.cacheFile);
                if (out.open(QIODevice::WriteOnly)) {
                    out.write(body);
                    out.commit();
                }
                s.fetchedAt = QFileInfo(s.cacheFile).lastModified(); // see reloadIfChanged
            }
            if (--m_pending == 0) {
                finishRefresh();
                if (m_configPending) {
                    m_configPending = false;
                    reloadConfig();
                }
            }
        });
    }
}

void CalendarStore::finishRefresh()
{
    m_busy = false;
    QStringList failed;
    for (const Source &s : m_sources) {
        if (!s.error.isEmpty()) {
            failed << (m_sources.size() > 1 ? s.name + QStringLiteral(": ") + s.error : s.error);
        }
    }
    rebuild();
    if (failed.isEmpty())
        setStatus(QStringLiteral("Up to date"));
    else
        setStatus(QStringLiteral("Update failed (%1). Showing saved calendar.").arg(failed.join(QStringLiteral("; "))));
}

QVariantList CalendarStore::calendars() const
{
    QVariantList out;
    for (const Source &s : m_sources)
        out.append(QVariantMap{{QStringLiteral("name"), s.name}, {QStringLiteral("marker"), s.marker},
                               {QStringLiteral("icon"), s.icon}});
    return out;
}

QVariantMap CalendarStore::toMap(int index) const
{
    const CalendarEvent &e = m_events[index];
    const Source &s = m_sources[m_eventSource[index]];
    return {
        {QStringLiteral("title"), e.title},
        {QStringLiteral("uid"), e.uid},
        {QStringLiteral("calendar"), s.name},
        {QStringLiteral("marker"), s.marker},
        {QStringLiteral("icon"), s.icon},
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
    for (int i = 0; i < m_events.size(); ++i) {
        const CalendarEvent &e = m_events[i];
        if (e.start >= to)
            break; // sorted by start
        if (e.end > from || (e.end == e.start && e.start >= from))
            out.append(toMap(i));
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
