#include "icsparser.h"

#include <QHash>
#include <QSet>
#include <QTimeZone>

#include <algorithm>

extern "C" {
#include <ical.h>
}

// Note on ABI: the device's libical is built with a 32-bit time_t. The build disables
// glibc's 64-bit time_t (-U_TIME_BITS) so that icaltime_span matches.

namespace {

QString text(const char *s)
{
    return s ? QString::fromUtf8(s) : QString();
}

// Resolves the time zone of a DATE-TIME property: the VTIMEZONE in the feed first,
// then libical's system zone database (/usr/share/zoneinfo on the device).
icaltimetype resolveZone(icaltimetype t, icalproperty *prop, icalcomponent *root)
{
    if (t.is_date || icaltime_is_utc(t) || t.zone || !prop)
        return t;
    icalparameter *tzid = icalproperty_get_first_parameter(prop, ICAL_TZID_PARAMETER);
    if (!tzid)
        return t; // floating time: interpreted as local time below
    const char *id = icalparameter_get_tzid(tzid);
    icaltimezone *zone = icalcomponent_get_timezone(root, id);
    if (!zone)
        zone = icaltimezone_get_builtin_timezone(id);
    if (!zone)
        zone = icaltimezone_get_builtin_timezone_from_tzid(id);
    if (zone)
        t.zone = zone;
    return t;
}

QDateTime toLocal(icaltimetype t)
{
    if (t.is_date)
        return QDateTime(QDate(t.year, t.month, t.day), QTime(0, 0));
    if (t.zone || icaltime_is_utc(t)) {
        icaltimetype u = icaltime_convert_to_zone(t, icaltimezone_get_utc_timezone());
        return QDateTime(QDate(u.year, u.month, u.day), QTime(u.hour, u.minute, u.second),
                         QTimeZone::UTC)
            .toLocalTime();
    }
    // Floating time: wall-clock time in the device's zone.
    return QDateTime(QDate(t.year, t.month, t.day), QTime(t.hour, t.minute, t.second));
}

icaltimetype fromQt(const QDateTime &dt)
{
    const QDateTime u = dt.toUTC();
    icaltimetype t = icaltime_null_time();
    t.year = u.date().year();
    t.month = u.date().month();
    t.day = u.date().day();
    t.hour = u.time().hour();
    t.minute = u.time().minute();
    t.second = u.time().second();
    t.zone = icaltimezone_get_utc_timezone();
    return t;
}

QString recurrenceKey(const QString &uid, const QDateTime &start)
{
    return uid + QLatin1Char('|') + start.toUTC().toString(Qt::ISODate);
}

} // namespace

ParseResult parseIcs(const QByteArray &ics, const QDateTime &rangeStart, const QDateTime &rangeEnd)
{
    ParseResult result;
    icalcomponent *root = icalparser_parse_string(ics.constData());
    if (!root) {
        result.error = QStringLiteral("The calendar feed could not be parsed.");
        return result;
    }
    icalcomponent *cal = root;
    if (icalcomponent_isa(root) != ICAL_VCALENDAR_COMPONENT)
        cal = icalcomponent_get_first_component(root, ICAL_VCALENDAR_COMPONENT);
    if (!cal) {
        icalcomponent_free(root);
        result.error = QStringLiteral("The feed contains no VCALENDAR.");
        return result;
    }
    for (icalproperty *p = icalcomponent_get_first_property(cal, ICAL_X_PROPERTY); p;
         p = icalcomponent_get_next_property(cal, ICAL_X_PROPERTY)) {
        if (qstrcmp(icalproperty_get_x_name(p), "X-WR-CALNAME") == 0)
            result.calendarName = text(icalproperty_get_x(p));
    }

    // Pass 1: modified occurrences (RECURRENCE-ID) replace the generated ones.
    QSet<QString> overridden;
    for (icalcomponent *ev = icalcomponent_get_first_component(cal, ICAL_VEVENT_COMPONENT); ev;
         ev = icalcomponent_get_next_component(cal, ICAL_VEVENT_COMPONENT)) {
        icalproperty *rid = icalcomponent_get_first_property(ev, ICAL_RECURRENCEID_PROPERTY);
        if (!rid)
            continue;
        const icaltimetype t = resolveZone(icalproperty_get_recurrenceid(rid), rid, cal);
        overridden.insert(recurrenceKey(text(icalcomponent_get_uid(ev)), toLocal(t)));
    }

    const icaltimetype from = fromQt(rangeStart);
    const icaltimetype to = fromQt(rangeEnd);

    for (icalcomponent *ev = icalcomponent_get_first_component(cal, ICAL_VEVENT_COMPONENT); ev;
         ev = icalcomponent_get_next_component(cal, ICAL_VEVENT_COMPONENT)) {
        if (icalcomponent_get_status(ev) == ICAL_STATUS_CANCELLED)
            continue;
        icalproperty *dtstartProp = icalcomponent_get_first_property(ev, ICAL_DTSTART_PROPERTY);
        if (!dtstartProp)
            continue;
        ++result.masterEvents;

        CalendarEvent base;
        base.uid = text(icalcomponent_get_uid(ev));
        base.title = text(icalcomponent_get_summary(ev));
        base.location = text(icalcomponent_get_location(ev));
        base.description = text(icalcomponent_get_description(ev));
        if (base.title.isEmpty())
            base.title = QStringLiteral("(no title)");

        const icaltimetype dtstart = resolveZone(icalproperty_get_dtstart(dtstartProp), dtstartProp, cal);
        base.allDay = dtstart.is_date;

        // Duration from DTEND or DURATION; defaults per RFC 5545 3.6.1.
        qint64 durationSecs = base.allDay ? 86400 : 0;
        if (icalproperty *endProp = icalcomponent_get_first_property(ev, ICAL_DTEND_PROPERTY)) {
            const icaltimetype dtend = resolveZone(icalproperty_get_dtend(endProp), endProp, cal);
            durationSecs = toLocal(dtstart).secsTo(toLocal(dtend));
        } else if (icalproperty *durProp = icalcomponent_get_first_property(ev, ICAL_DURATION_PROPERTY)) {
            durationSecs = icaldurationtype_as_int(icalproperty_get_duration(durProp));
        }
        if (durationSecs < 0)
            durationSecs = 0;

        const bool isOverride = icalcomponent_get_first_property(ev, ICAL_RECURRENCEID_PROPERTY);
        const bool recurring = !isOverride
            && (icalcomponent_get_first_property(ev, ICAL_RRULE_PROPERTY)
                || icalcomponent_get_first_property(ev, ICAL_RDATE_PROPERTY));

        auto addOccurrence = [&](const QDateTime &start) {
            CalendarEvent e = base;
            e.start = start;
            // All-day events: count days, so DST changes do not shift the end.
            e.end = base.allDay ? start.addDays(qMax<qint64>(1, durationSecs / 86400))
                                : start.addSecs(durationSecs);
            if (e.end > rangeStart && e.start < rangeEnd)
                result.events.append(e);
        };

        if (!recurring) {
            addOccurrence(toLocal(dtstart));
            continue;
        }

        // Expand RRULE/RDATE minus EXDATE. Each occurrence gets the master's local
        // wall-clock time in its own zone, so DST is handled by libical.
        icalproperty *rruleProp = icalcomponent_get_first_property(ev, ICAL_RRULE_PROPERTY);
        QSet<QString> exdates;
        for (icalproperty *x = icalcomponent_get_first_property(ev, ICAL_EXDATE_PROPERTY); x;
             x = icalcomponent_get_next_property(ev, ICAL_EXDATE_PROPERTY))
            exdates.insert(toLocal(resolveZone(icalproperty_get_exdate(x), x, cal)).toUTC().toString(Qt::ISODate));

        auto consider = [&](const icaltimetype &occ) {
            const QDateTime start = toLocal(occ);
            if (exdates.contains(start.toUTC().toString(Qt::ISODate)))
                return;
            if (overridden.contains(recurrenceKey(base.uid, start)))
                return;
            addOccurrence(start);
        };

        if (rruleProp) {
            const icalrecurrencetype rule = icalproperty_get_rrule(rruleProp);
            icalrecur_iterator *it = icalrecur_iterator_new(rule, dtstart);
            if (it) {
                // Skip ahead cheaply where libical supports it; then iterate with a hard cap.
                icaltimetype jumpTo = from;
                jumpTo.zone = nullptr;
                if (!dtstart.is_date) {
                    icaltimetype f = icaltime_convert_to_zone(from, const_cast<icaltimezone *>(dtstart.zone ? dtstart.zone : icaltimezone_get_utc_timezone()));
                    f.zone = dtstart.zone;
                    jumpTo = f;
                } else {
                    jumpTo.is_date = 1;
                }
                // Start a little earlier so long events that began before the range are kept.
                icaltime_adjust(&jumpTo, -31, 0, 0, 0);
                if (icaltime_compare(jumpTo, dtstart) > 0)
                    icalrecur_iterator_set_start(it, jumpTo);
                for (int n = 0; n < 5000; ++n) {
                    icaltimetype occ = icalrecur_iterator_next(it);
                    if (icaltime_is_null_time(occ))
                        break;
                    occ.zone = dtstart.zone;
                    occ.is_date = dtstart.is_date;
                    if (icaltime_compare(icaltime_convert_to_zone(occ, icaltimezone_get_utc_timezone()), to) >= 0
                        && !occ.is_date)
                        break;
                    if (occ.is_date && QDate(occ.year, occ.month, occ.day) >= rangeEnd.date())
                        break;
                    consider(occ);
                }
                icalrecur_iterator_free(it);
            }
        } else {
            consider(dtstart);
        }
        for (icalproperty *r = icalcomponent_get_first_property(ev, ICAL_RDATE_PROPERTY); r;
             r = icalcomponent_get_next_property(ev, ICAL_RDATE_PROPERTY)) {
            const icaldatetimeperiodtype rd = icalproperty_get_rdate(r);
            if (!icaltime_is_null_time(rd.time))
                consider(resolveZone(rd.time, r, cal));
        }
    }

    icalcomponent_free(root);

    std::sort(result.events.begin(), result.events.end(), [](const CalendarEvent &a, const CalendarEvent &b) {
        if (a.start != b.start)
            return a.start < b.start;
        if (a.allDay != b.allDay)
            return a.allDay;
        return a.title < b.title;
    });
    // Remove exact duplicates (an occurrence can come from both RRULE and RDATE).
    result.events.erase(std::unique(result.events.begin(), result.events.end(),
                                    [](const CalendarEvent &a, const CalendarEvent &b) {
                                        return a.uid == b.uid && a.start == b.start;
                                    }),
                        result.events.end());
    return result;
}
