.pragma library
// UI texts. English is the key; other languages are looked up by locale prefix.

const de = {
    "Day": "Tag", "Week": "Woche", "Month": "Monat", "Tasks": "Aufgaben", "Today": "Heute",
    "All day": "Ganztägig", "Week %1": "KW %1", "synced %1": "aktualisiert %1", "Close": "Schließen",
    "No events": "Keine Termine", "+%1 more": "+%1 weitere", "New task": "Neue Aufgabe",
    "Save": "Speichern", "Delete": "Löschen", "Cancel": "Abbrechen", "Title": "Titel",
    "Notes": "Notizen", "Due": "Fällig", "No date": "Kein Datum", "Tomorrow": "Morgen",
    "Next week": "Nächste Woche", "Show done": "Erledigte zeigen", "Hide done": "Erledigte ausblenden",
    "Overdue": "Überfällig", "No tasks": "Keine Aufgaben", "List": "Liste", "due %1": "fällig %1",
    "%1 tasks": "%1 Aufgaben", "%1 not sent": "%1 nicht gesendet",
    "No task lists. Set [caldav] in config.ini and create a task list on the server.":
        "Keine Aufgabenlisten. [caldav] in config.ini eintragen und auf dem Server eine Aufgabenliste anlegen.",
    // Status texts from the C++ side
    "Up to date": "Kalender aktuell", "Showing saved calendar": "Gespeicherter Kalender",
    "Updating...": "Kalender wird aktualisiert …", "Tasks up to date": "Aufgaben aktuell",
    "Tasks: syncing...": "Aufgaben werden synchronisiert …", "Tasks: saved copy": "Aufgaben: gespeicherte Kopie",
    "(no title)": "(ohne Titel)", "Calendar": "Kalender", "Settings": "Einstellungen", "Language": "Sprache",
    "Device language": "Gerätesprache", "Start view": "Startansicht", "Week view hours": "Stunden in der Wochenansicht",
    "Calendars": "Kalender", "Edit": "Bearbeiten", "Add calendar": "Kalender hinzufügen",
    "Update every": "Aktualisieren alle", "Task server": "Aufgaben-Server", "Not set": "Nicht eingetragen",
    "Address of your CalDAV home folder, e.g. https://dav.example.org/niklas/":
        "Adresse deines CalDAV-Ordners, z. B. https://dav.example.org/niklas/",
    "User name": "Benutzername", "Password": "Passwort",
    "Changing the address removes tasks not yet sent.":
        "Eine neue Adresse verwirft noch nicht gesendete Aufgaben.",
    "Name": "Name", "Link (ICS or webcal)": "Link (ICS oder webcal)",
    "Tag text (optional, e.g. A)": "Markierungstext (optional, z. B. A)", "Tag icon": "Markierungssymbol",
    "Tasks: no server set ([caldav] in config.ini)": "Aufgaben: kein Server eingetragen ([caldav] in config.ini)",
    "Update failed: the link did not return a calendar.": "Aktualisierung fehlgeschlagen: Der Link liefert keinen Kalender."
};

// Texts with a variable part; %1 matches anything.
const dePatterns = [
    ["No calendar link set. Put ics_url into %1", "Kein Kalenderlink. ics_url in %1 eintragen"],
    ["Update failed (%1). Showing saved calendar.", "Aktualisierung fehlgeschlagen (%1). Gespeicherter Kalender."],
    ["Tasks: sync failed (%1)", "Aufgaben: Synchronisierung fehlgeschlagen (%1)"],
    ["Tasks: could not send changes (%1); will retry", "Aufgaben: Änderungen nicht gesendet (%1), neuer Versuch folgt"],
    ["Tasks up to date; changed elsewhere, server version kept: %1",
     "Aufgaben aktuell; anderswo geändert, Serverfassung behalten: %1"]
].map(p => {
    const i = p[0].indexOf("%1");
    return { pre: p[0].slice(0, i), post: p[0].slice(i + 2), out: p[1] };
});

function tr(localeName, s) {
    if (localeName.startsWith("de") && de[s] !== undefined)
        return de[s];
    if (localeName.startsWith("de")) {
        for (const p of dePatterns) {
            if (s.length >= p.pre.length + p.post.length && s.startsWith(p.pre) && s.endsWith(p.post))
                return p.out.replace("%1", s.slice(p.pre.length, s.length - p.post.length));
        }
    }
    return s;
}
