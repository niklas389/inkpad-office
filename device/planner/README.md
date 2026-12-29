# InkPad planner (device app)

Calendar and tasks for the E-Ink screen.

- Calendar (phase 1): read-only, from the Proton Calendar share link plus any number of other
  ICS links (`[calendar1]`, `[calendar2]`, ... in `config.ini`); day, week and month views.
- Tasks (phase 2): real VTODO tasks on your own CalDAV server, readable and editable from
  any CalDAV client (phone, Thunderbird, DAVx5 + Tasks.org). Works offline: changes made
  without a connection are queued and sent at the next sync.

## Install

1. Copy `inkpad-planner.app` to `applications/` on the device storage.
2. Create `applications/inkpad-planner/config.ini` from `config.ini.example`; set `ics_url`
   and the `[caldav]` section.
3. Start "inkpad-planner" from the app list. The first start downloads the calendar;
   later starts show the saved copy at once and update in the background.

Files on the device (`applications/inkpad-planner/`): `config.ini`, `cache/proton.ics` and
`cache/calendarN.ics` (the last downloaded calendars), `cache/tasks.json` (tasks plus changes not yet sent),
`planner.log`. The log never contains the link or the password.

## Use

- Day / Week / Month switch the view; ◀ ▶ move by one period; Today jumps back.
- Month: tap an event for details, anywhere else in a day to open that day. Week: tap a day header to open the day.
- Tap an event for details. ⟳ updates calendar and tasks now. The house (top left) returns to the home screen.
- Battery: while another app is in front, the planner does not update anything. When it
  comes back, it updates calendars and tasks that are older than their update interval,
  and tasks if changes wait to be sent. A change made just before leaving is still sent.
- Tasks: one button per list. Tap the box to complete a task; tap the text to edit,
  set a due date or delete it. "Show done" lists completed tasks too.
- The day view lists the tasks due that day (today: overdue ones as well); the month
  view shows the number of open tasks per day (☐ 2).
- The status bar shows "↑" on tasks and a count of changes not yet sent.
- If a task was changed both here and elsewhere, the server version wins and the status
  bar names the task.

## Settings

⚙ opens the settings: language (device language by default), start view, week view
hours, calendars (name, link, tag text and icon; add and remove), update interval and the
task server. Changes are written to `config.ini` at once. Saving rewrites the file, so
comments in it are lost.

## Start options

`inkpad-planner.app --view day|week|month|tasks --date YYYY-MM-DD` opens a view on a date
(the home screen widgets use this); `--event <uid>` with `--date` opens that event's
popup; `--task <id>` opens a task (id as in `cache/tasks.json`;
links from the notes app). Starting the planner while it runs asks the running copy to
quit, so the new options apply. The launcher shares `cache/tasks.json` and the calendar
caches; both programs reread them before changing tasks and when they come to the front.

## Build and test

```sh
make test   # parser tests on the host (recurrences, EXDATE, overrides, time zones, all-day)
make tasksync  # task sync tests against a throw-away Radicale (pip install radicale bcrypt)
make host   # host build for UI work; screenshots:
PLANNER_DATA_DIR=/tmp/pdata PLANNER_VIEW=week PLANNER_DATE=2026-12-02 \
  PLANNER_SCREENSHOT=/tmp/week.png  # PLANNER_VIEW: day|week|month|tasks|newtask QT_QPA_PLATFORM=offscreen ./build/host/inkpad-planner
make QT_HOST=... DEVICE_ROOT=...   # device binary, build/device/inkpad-planner.app
```

The device build follows the start-up recipe in `docs/phase0.md`. Two device-specific
build details: libical on the device uses a 32-bit `time_t` (`-U_TIME_BITS`), and the
device Qt cannot read zstd-compressed resources (`rcc --compress-algo zlib`).
