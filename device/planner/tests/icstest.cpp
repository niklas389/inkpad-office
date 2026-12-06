// Host test for the ICS parser: prints occurrences and checks expected results.
// Run with TZ=Europe/Berlin (see Makefile target "test").
#include "icsparser.h"

#include <QFile>
#include <QTextStream>
#include <cstdio>

static int failures = 0;
static void check(bool ok, const char *what)
{
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        ++failures;
}

int main(int argc, char **argv)
{
    QFile f(argv[1]);
    if (!f.open(QIODevice::ReadOnly))
        return 2;
    const QDateTime from(QDate(2026, 11, 1), QTime(0, 0));
    const QDateTime to(QDate(2027, 1, 1), QTime(0, 0));
    const ParseResult r = parseIcs(f.readAll(), from, to);
    for (const auto &e : r.events)
        std::printf("%s  %s  %s%s\n", qPrintable(e.start.toString(Qt::ISODate)),
                    qPrintable(e.end.toString(Qt::ISODate)), qPrintable(e.title),
                    e.allDay ? "  [all day]" : "");

    auto find = [&](const QString &title, const QDateTime &start) {
        for (const auto &e : r.events)
            if (e.title == title && e.start == start)
                return &e;
        return static_cast<const CalendarEvent *>(nullptr);
    };
    auto local = [](int y, int m, int d, int h, int mi) { return QDateTime(QDate(y, m, d), QTime(h, mi)); };

    check(r.error.isEmpty(), "parses without error");
    check(r.calendarName == "Test calendar", "calendar name");
    check(find("Weekly team meeting", local(2026, 11, 2, 9, 0)), "weekly occurrence 2 Nov 09:00 (CET, after DST end)");
    check(!find("Weekly team meeting", local(2026, 11, 23, 9, 0)), "EXDATE 23 Nov removed");
    check(!find("Weekly team meeting", local(2026, 11, 30, 9, 0)), "overridden occurrence 30 Nov removed");
    check(find("Weekly team meeting (moved)", local(2026, 11, 30, 14, 0)), "override on 30 Nov 14:00");
    check(find("Weekly team meeting", local(2026, 12, 28, 9, 0)), "weekly occurrence 28 Dec");
    const CalendarEvent *trip = find("Trip", local(2026, 12, 3, 0, 0));
    check(trip && trip->allDay && trip->end == local(2026, 12, 6, 0, 0), "all-day trip 3-5 Dec, end exclusive");
    check(find("Call (UTC)", local(2026, 12, 2, 18, 0)), "UTC 17:00 shown as 18:00 local");
    check(!find("Cancelled thing", local(2026, 12, 1, 11, 0)), "cancelled event skipped");
    const CalendarEvent *bday = find("Birthday", local(2026, 12, 4, 0, 0));
    check(bday && bday->allDay, "yearly all-day birthday in 2026");
    const CalendarEvent *call = find("Call (UTC)", local(2026, 12, 2, 18, 0));
    check(call && call->description == "Line one\nLine two", "description unescaped");
    int weekly = 0;
    for (const auto &e : r.events)
        if (e.uid == "weekly@test") ++weekly;
    // Mondays 2 Nov .. 28 Dec = 9, minus EXDATE = 8 (incl. the moved one).
    check(weekly == 8, "weekly count in range is 8");
    std::printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
