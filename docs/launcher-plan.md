# Launcher plan (draft, rev 1)

Replaces the stock home screen through `/mnt/ext1/system/bin/bookshelf.app` (see `home-screen.md`). Status: plan only, awaiting answers to section 6.

## 1. Verified on device (2026-12-06, firmware 6.11.1437)

`home-override.log` from the override test:

| Item | Value | Meaning |
|---|---|---|
| Started at boot | yes, one start | Override path works (Certain) |
| Arguments | `-i` | Launcher must accept and ignore it |
| User | `uid=101(reader)`, group 3003 | Same user as all apps; 3003 is likely `inet` (network) |
| Parent | `init` (ppid 1) | monitor detaches the task; it tracks it by PID, so the launcher must not fork away |
| Environment | `QT_QPA_PLATFORM=pocketbook2`, `HOME=/` | Same as the Qt probe |

Not yet tested: restart after the home task exits, and Home key behaviour with a Qt home task. Both are covered in milestone M1.

## 2. Scope

- Bottom dock: fixed shortcuts (default: KOReader, Planner, Notes, Settings, All apps).
- Main area, top: calendar widget (today and the next days) and task widget (open tasks).
- Main area, bottom: configurable grid of apps.
- "All apps" page: every app from `/mnt/ext1/applications` and the stock `view.json` list, so nothing becomes unreachable.
- Out of scope: book library, store, PocketBook cloud.

## 3. Architecture

- Qt 6.10.3 QML, same build and startup recipe as `device/probe` and `device/planner` (`docs/phase0.md`: linked `libinkview`, software scene graph, threaded render loop, setuid allowed, root `Window` sized to `Screen`).
- Starting apps: through InkView's task API (`NewTask` / `OpenTask`, `FindTaskByAppName`, `SetActiveTask`), the same calls the stock home screen imports. This keeps the task manager, Home key and back navigation working. Plain `fork`/`exec` is the fallback. (Strong; signatures to confirm against SDK 6.x headers.)
- Widget data: reuse `CalendarStore` / ICS parser from `device/planner` as a shared library. The launcher reads the planner's local cache only; no network code in the launcher. Widgets refresh on start, on returning to foreground, and once per hour.
- Configuration: `/mnt/ext1/system/config/inkpad-launcher.json` (dock entries, grid columns and order, widget settings). Missing or invalid file: built-in defaults, never a crash.
- Display: full refresh on page change, partial refresh for widget updates, to limit ghosting and flashing.
- Robustness: if the QML fails to load, show a plain InkView fallback list of apps instead of exiting (an exiting home task would restart in a loop).

## 4. Milestones

| ID | Content | Device test |
|---|---|---|
| M1 | Skeleton: dock and static grid, starts KOReader and stock Settings via the task API; log of Home key and foreground events | Home key, task switch, exit and restart behaviour |
| M2 | App discovery, "All apps" page, JSON configuration | Every installed app starts |
| M3 | Calendar and task widgets from the planner cache (needs planner phase 1) | Data matches the planner |
| M4 | On-device editing of the grid (long press, move, remove) | |

Install for every milestone: copy `bookshelf.app` (and its folder) to `system/bin/`. Undo: delete it.

## 5. Risks

| Risk | Mitigation |
|---|---|
| Launcher crashes in a loop | Fallback InkView list; USB delete; logs in `system/bin/launcher.log` |
| Home key does not bring a Qt home task to front | Test in M1 first; fall back to handling `iv_foreground_event` explicitly |
| Low-memory killer ends the launcher | Restarted by monitor; keep the launcher small; widgets load lazily |
| Firmware update removes the override | Check after every OTA; stock home returns, nothing breaks |

## 6. Open questions

1. Widgets: show only, or also act (tick off a task, open a day in the planner)?
2. Calendar widget range: today only, today and tomorrow, or the next 7 days?
3. Grid editing: is a JSON file enough at first (M2), with on-device editing later (M4)?
4. Should a "continue reading" tile for KOReader's last book be on the main screen? (KOReader's history file is readable.)
