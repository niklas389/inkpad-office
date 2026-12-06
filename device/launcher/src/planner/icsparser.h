#pragma once

#include <QDateTime>
#include <QList>
#include <QString>

// One concrete occurrence of a calendar event (recurrences are expanded).
struct CalendarEvent
{
    QString uid;
    QString title;
    QString location;
    QString description;
    QDateTime start; // local time; for all-day events: local midnight of the first day
    QDateTime end;   // exclusive; for all-day events: local midnight after the last day
    bool allDay = false;
};

struct ParseResult
{
    QList<CalendarEvent> events; // sorted by start
    QString calendarName;
    QString error; // empty on success
    int masterEvents = 0;
};

// Parses an iCalendar document and expands recurring events into occurrences
// that overlap [rangeStart, rangeEnd).
ParseResult parseIcs(const QByteArray &ics, const QDateTime &rangeStart, const QDateTime &rangeEnd);
