# InkPad launcher (milestone 1.3)

Replaces the stock home screen. `monitor.app` starts `system/bin/bookshelf.app` from the device drive instead of the stock home screen (see `docs/home-screen.md`). Plan: `docs/launcher-plan.md`.

M1 content: bottom dock, app grid, "All apps" page, KOReader "continue reading" tile, configuration file. The calendar and task widgets are a placeholder until milestone 3.

## Install

1. Connect USB. Copy the `system` folder from the zip onto the root of the device drive and merge it. This replaces the earlier test file `system/bin/bookshelf.app`. The old `system/bin/home-override.log` can be deleted.
2. Optional: rename `system/config/inkpad-launcher.json.example` to `inkpad-launcher.json` and edit it. Without it, defaults are used.
3. Eject and reboot.

## Undo

- Temporary: create an empty file `system/inkpad-launcher/disable` and reboot. The stock home screen is used until the file is deleted.
- Permanent: delete `system/bin/bookshelf.app`.
- Automatic: if the launcher starts 3 times within 2 minutes without running for 30 s, it hands over to the stock home screen.

## Device test for M1

1. After reboot the new home screen appears.
2. Dock: KOReader starts. Press Home: the launcher comes back and "Continue reading" shows the book you had open.
3. Tap "Continue reading": KOReader should open that book directly.
4. Settings and Library (grid) start; Home returns to the launcher each time.
5. "All apps" lists your apps from `applications/` and the PocketBook apps; tapping one starts it.
6. Leave the launcher open for a few minutes: the clock updates; note any flashing or ghosting.
7. Open the Library, then use the home gesture (swipe up from the bottom) and the Library's home button once each.
8. Send `system/inkpad-launcher/launcher.log`.

If the dock is still covered by the status bar, set `"bottom_inset"` (pixels) in `system/config/inkpad-launcher.json`.

## On the device (M2)

- Menu (⋮, top right): "Show or hide apps" opens All apps with hidden apps struck through; tap an app to hide or show it. Holding an app on the All apps page does the same. The change is written to `hidden` in the config file.
- "Reload configuration" reads the config file again. "Restart launcher" exits; the system starts the launcher again within a few seconds, which also loads a newly copied binary.
- Menu > "Launcher settings" picks the app started at boot (`boot_app` in the config). It starts at boot. If it is not running 10 s later, it is started once more; if that fails too, the launcher shows a notice. An app you close yourself is not restarted.
- Hold an app (home page, dock or All apps) for its menu: set an icon, use the default icon, choose a category, hide or show it.
- Icons: copy PNG or BMP files to `system/inkpad-launcher/icons/` over USB, then pick one in the app menu. `<name>_pressed.png`/`.bmp` (or `-pressed`, `_f`) next to `<name>.png`/`.bmp` is shown while the tile is pressed. Stock apps use the system theme's icons unless you set one. Saved under `icons` in the config.
- All apps has category tabs. Defaults: Reading, Productivity, Media, Games, System; apps in none are under Other. New categories can be typed in the category menu. Saved under `categories` in the config.
- The home page is a grid set by `home` in the config (see `config/inkpad-launcher.json.example`).
- `launcher.log` is recreated when the home screen comes back if it was deleted, and starts afresh above 512 KB.

## M6.1: weather sub-views and a column style

- Details page tiles with "›" open sub-views: Sun (sun path with the current position,
  daylight left, UV index by hour, sunrise/sunset of the week), Air quality (European
  AQI with scale, US AQI, PM2.5/PM10/NO2/O3/SO2/CO, next 24 h; Open-Meteo air quality
  API, cached in `weather-cache.json.air`) and Precipitation (rain chance by hour,
  amounts by day). Nine tiles: wind, humidity (dew point), UV, precipitation, pressure,
  visibility, feels like, air quality, sun.
- Weather widget style (weather settings > Widget): days as rows (default) or as
  columns under the hours (`widgets.weather_style`: "list" | "columns").

## M6: weather details, compact widget headers

- Tapping the weather widget opens a details page (current conditions with feels-like,
  high/low; next hours with rain chance; 7 days with temperature range bars; wind,
  humidity, UV, precipitation, pressure/visibility, sunrise/sunset). Its gear button opens
  the weather settings; before a place is set the widget opens the settings directly.
- Widget headers: update = round refresh icon, Notes "new notebook" = plus icon. The
  calendar's range buttons moved to its settings (hold the calendar title, or Edit home
  screen > select the calendar > Settings…); the title says "Today" / "Calendar · N days".
- Icons: `icons/make-ui-icons.py` (thin-line, black and `_white` variants).

## M5: taps, status line, clock and weather

- Taps on calendar events open the Planner's day view with the event
  (`--view day --date D --event UID`), taps on tasks open the task editor (`--task`),
  the widget titles open the Planner (Calendar: day or week view, Tasks: task view)
  and InkPad Notes. A pressed row turns grey.
- Probable cause of "taps do nothing" (M4): NewTask does nothing when the app is already
  running, so the options were lost. The launcher now asks a running Planner or InkPad
  Notes to quit over its single-instance socket ("inkpad-planner", "inkpad-notes":
  line "quit") and starts it again with the options. Other running apps are brought to
  the front. Lists scroll only after a drag of 48 px, so a shaky tap is not a drag.
- The status line is gone; problems (and hints such as "No room there") show as a
  bubble above the dock for 8 s (tap to close).
- Widgets `clock_digital` (time and date), `clock_analog` (redrawn every minute) and
  `weather` (Open-Meteo: now, next hours every 3 h, next days; shows what fits the
  widget's size). Tap the weather widget (or Settings… in the editor) to search a
  place, switch °C/°F and update. Config: `"weather": {"name", "latitude", "longitude",
  "units"}`; last forecast cached in `system/inkpad-launcher/weather-cache.json`.
  Updates: at start, when home comes back after 30 min, every 30 min while home is in
  front. Icons: `icons/make-weather-icons.py`.
- Calendar tags (grey chip with icon and/or marker, from the Planner's `icon=`/`marker=`)
  use the Planner's `Tag.qml` and icons (copied, `icons/tags/`).
- When the Planner's settings screen changes `config.ini`, the widgets reload it.

## Editing the home screen on the device (M4)

Menu ⋮ > "Edit home screen", hold an empty spot of the home page, or hold an app >
"Edit home screen and dock". Changes apply with "Done" (saved to the config file's `home`
and `dock` keys) or are dropped with "Cancel".

- Grid: Columns and Rows − / + (shrinking stops while an item would fall outside).
- Tap an empty cell: add a widget (Calendar, Tasks, Notes, Continue reading) or an app.
- Tap an item to select it: arrows move it, Wider/Narrower/Taller/Shorter resize it,
  Icon… sets an app's icon, Remove takes it off. With an item selected, tapping an empty
  cell moves it there. Moves and sizes that would overlap another item are refused.
- Dock: tap an app to select it (◀ ▶ to reorder, Icon…, Remove), "+ Add" adds an app
  (up to 6). The All apps button cannot be removed.

## Notes widget (M4)

Recently changed notebooks of InkPad Notes (`/mnt/ext1/Notes`, nested folders, newest
first) with folder, date, page count and the notebook's `thumb.png` preview (written by
InkPad Notes v14 and later). Tap a notebook to open it (`--open <folder>`), "New notebook"
creates one (`--new`). A notes app that is already running is only brought to the front.

## Calendar and task widgets (M3)

The `calendar` and `tasks` widgets show the Planner's data. They read the Planner's
folder `/mnt/ext1/applications/inkpad-planner` (`config.ini` and `cache/`), so set up the
calendars (`[proton]`, `[calendar1]`...) and the task server (`[caldav]`) there once.

- Calendar: today, 2 days or 7 days (buttons in the widget, saved as
  `widgets.calendar_days`). Update fetches the calendars. Tap an event to open the Planner.
- Tasks: open tasks of all lists, overdue and dated first, then undated. Tap the box to
  tick a task off; it stays visible ticked so a wrong tap can be undone. Update syncs with
  the server; changes made offline are sent at the next sync. Tap a task to open the Planner.
- Updates run 5 s after start, when the home screen comes back and its data is older than
  30 min, and periodically while the home screen is in front (Planner's
  `refresh_minutes`), never while another app is in front.
- The Planner and the launcher share `cache/tasks.json`; each reloads it when the other
  changed it before it changes a task.
- The calendar/task code is a copy of the Planner's (`src/planner/`, from branch
  `claude/project-thread-lfjiiz`, commit 1482446), unchanged; copy it again after changes there.
- Tapping an event opens the Planner on that day (`--view day --date`), a task in the Planner's task editor (`--task <id>`). A running Planner quits and the new start takes over (Planner 76b2aa6), so the options always apply.

## Build

Needs libical headers (`apt install libical-dev`; path in `ICAL_INC`).

```sh
make DEVICE_ROOT=<extracted rootfs> QT_HOST=~/qt/6.10.3/gcc_64        # device binary
make host QT_HOST=~/qt/6.10.3/gcc_64                                  # PC build
make dist DEVICE_ROOT=<extracted rootfs> QT_HOST=~/qt/6.10.3/gcc_64   # zip for the device drive
```

Screenshot on a PC, with a copy of the device folders under `<root>`:

```sh
LAUNCHER_ROOT=<root> QT_QPA_PLATFORM=offscreen LAUNCHER_SCREENSHOT=home.png ./build/host/inkpad-launcher
```

## M6.3: less battery use in the background

- The diagnostics from M1 are off by default: the checks every second (task in front,
  copy of monitor's log and the kernel log to `monitor.tlog` / `launcher.log`), the
  InkView event lines (`qt.qpa`) and, with the `disable` file, `stock-diag.log`. To get
  them back for fault finding, set `"debug_log": true` in the config and restart the
  launcher (menu > Restart launcher); set it to `false` afterwards. An old
  `monitor.tlog` can be deleted.
- The normal `launcher.log` (starts, launches, errors) stays on.
- The widgets' minute clocks stop while another app is in front and are put right when
  home comes back. If the launcher starts behind another app, its periodic updates stay
  off until home is in front.

## M6.2: apps open in front, task switcher gesture

- Apps started with arguments (calendar event, task, day view, notebook) are now started
  with `TASK_MAKEACTIVE` (0x80). Before, the device started them in the background
  (`register_task ... []` in the log), so a tap on an event seemed to do nothing.
- At start the launcher enables the global gestures the way the stock home screen does
  (`iv_global_gesture_set_state(0,1)`, `(1,1)`, `iv_global_gesture_set_action(1,3)`),
  meant to bring back the task switcher (swipe up and hold). Set `LAUNCHER_NO_GESTURES=1`
  to skip this.
