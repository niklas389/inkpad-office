# Launcher plan (rev 2)

Replaces the stock home screen through `/mnt/ext1/system/bin/bookshelf.app` (see `home-screen.md`). Status: answers received 2026-12-06; M1 in progress (`device/launcher`).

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

## 6. Decisions (user, 2026-12-06)

1. Widgets are interactive: tick off tasks, tap a calendar item to open it in the planner, refresh buttons.
2. Calendar range is configurable: today, today and tomorrow, or the next 7 days.
3. Grid layout from a config file now; on-device editing later (M4).
4. "Continue reading" tile for KOReader's last book in M1. Deeper KOReader integration must stay possible (keep KOReader access in one module).

## 7. M1 technical choices

- Starting apps: `OpenBook(path, params, 0)` for apps, as the stock home screen starts Settings; `NewTask(path, argv, appname, title, NULL, 0)` with `argv = {path, book, NULL}` for KOReader with a book. Before starting, `FindTaskByAppName` + `SetActiveTask` switch to an already running instance. Signatures checked against the stock home screen's call sites (Strong); `argv[0]` convention not verified (Guess), M1 logs the result.
- Continue reading: `lastfile` from `koreader/settings.reader.lua`, progress from the book's sidecar (`<book>.sdr/metadata.<ext>.lua`, `percent_finished`).
- Safety: if `system/inkpad-launcher/disable` exists, or the launcher started 3 times within 2 minutes without running 30 s, it hands over to the stock home screen (`exec /ebrmain/bin/bookshelf.app`). QML load failure does the same.

## 8. Device test of M1 (2026-12-06)

Works: launcher starts at boot, apps start, Settings' house button returns home.

Problems:
- Home gesture (swipe up) and the Library's "home" button do not return to the launcher. Both likely send monitor the "open main menu" request (`OpenMainMenu`, message `0x106`; monitor handler at `0x20230`), which reaches the stock home screen's task through monitor's task manager. Hypothesis: the Qt plugin registers the task with its own flags (the probe got `0x80`), replacing the home flags monitor sets (`0x4110`/`0x4190`). To check in `launcher.log` ("Starting task ... flags").
- Dock covered by the system status bar. M1.1 keeps `PanelHeight()` (or the unavailable screen area) free at the bottom; `bottom_inset` in the config overrides it.

Later: app icons.

## 9. Home gesture findings (2026-12-06)

- Test with `disable` (launcher binary execs the stock home, same path and PID): the gesture works. So monitor accepts a home screen on user storage; the launcher lacks a reaction the stock app has.
- Task flags of the launcher are `0xc190`, same as the stock home (Certain, M1 log).
- Gesture path (Certain, disassembly): `iv_global_gesture_handler` in the foreground app → action → `OpenMainMenu()` → `SendGlobalRequest(66)` = `hw_ipcrequest(0x512, 66)` to monitor (or message `0x106` without multitasking). The stock home uses PocketBook's `libframework2`, which registers request listeners (`SetRequestListener(84/88, …)`); request 66 handling not yet traced.
- M1.2 adds: Qt platform event logging set programmatically, and a 1 s poll of the active task (`GetActiveTask`) to see whether monitor switches to the launcher on the gesture.
- KOReader metadata location read from `settings.reader.lua` (`document_metadata_folder`: doc, dir, hash).
- Full gesture chain (Certain, disassembly): `SendGlobalRequest(66)` → monitor sends event 149 (`EVT_GLOBALREQUEST`, param 66) to `taskmgr.app` (PID at shm `0x439c`) → taskmgr action table entry `0x42` (`gka_mmnu`) → `SetActiveTask(-2, 0)` → `hw_task_foreground` → monitor message `0x507` → `set_active_task_internal(-2)`: task `-2` is replaced by the home PID at shm `0x4394`, then subtask 0 of that task is looked up and the task is brought to front (`EVT_BACKGROUND` 152 to the old task, `EVT_FOREGROUND` 151 to the new one). The function logs `set_active_task_internal(%d)` to `/dev/kmsg`.
- So the failure is in that last step for the launcher's task. Candidates: the home PID slot no longer holds the launcher's PID, or the launcher's task has no subtask 0. M1.2's active-task poll and `dmesg` after a swipe can tell them apart.
- M1.2 crashed about 1 s after start: `GetActiveTask` is `void GetActiveTask(int *task, int *subtask)` (two output pointers), not one; the missing second argument made it write to a random address. Fixed in M1.3, which also logs fatal signals. The crash-loop guard handed over to the stock home screen as designed.
- KOReader sidecar found ("doc" mode) but without `percent_finished` for that CBZ; M1.3 falls back to `last_page` / `doc_pages`.
- M1.3 device test: swipe-up from KOReader still does nothing; Library home button also does nothing (low priority, user does not use the Library). No crash.
- taskmgr's `gka_mmnu` handler is unconditional: log line, then `SetActiveTask(-2, 0)` (Certain, disassembly at taskmgr `0x5ed8`).
- `set_active_task_internal` (monitor `0x29350`) returns without switching when: the home PID slot is 0; the home task is already in front with subtask 0; the task lookup (`0x2e7e8`) fails; or subtask 0 is not found (`0x2e81c`). It logs `set_active_task_internal(%d)` to `/dev/kmsg` on entry; task switches are logged as `switch tasks %s(%i) -> %s(%i)` in `/tmp/monitor.tlog`.
- Monitor message `0x514` (InkView `SignalTaskStarted`) from the home PID logs "Bookshelf started, allowing all tasks restart". No stock binary imports `SignalTaskStarted`, so its relevance is unclear (Guess).
- M1.4 (diagnostic): mirrors `/tmp/monitor.tlog` to `system/inkpad-launcher/monitor.tlog` and logs `/dev/kmsg` lines with `set_active`/`task` to `launcher.log`, to see where the gesture stops.
- KOReader sidecar of the test CBZ contains only `doc_path`: KOReader had not written progress yet (it saves on close or on its periodic save; a task switch does not close the book). The tile shows no percentage until it does (Strong evidence, file content).
- M3 input (2026-12-06, from the planner thread): planner branch `claude/project-thread-lfjiiz` commit `366ed84`. `CalendarStore(dataDir)` merges several read-only ICS calendars (`[proton] ics_url`, `[calendar1]`..`[calendar20]` with `ics_url`, optional `name`, `marker`; caches `cache/proton.ics`, `cache/calendarN.ics`), loads caches without network, same `eventsBetween`/`countsPerDay` signatures. Event maps carry `calendar`; title gets the marker prefix. `calendars()` returns name and marker. Tasks: `TaskStore`, `cache/tasks.json`.
- M1.4 device log (kmsg is readable by uid 101; `/tmp/monitor.tlog` does not exist): each swipe-up produced `task_sendevent task=0 ev=149 par1=66`. The global request goes to task 0, so **taskmgr.app was not running** with the launcher as home (Certain, kernel log). No `register_task` for taskmgr appears after the launcher started.
- Monitor's supervisor starts taskmgr (`0x2fa9c`) behind time and flag checks; monitor message `0x514` from the home PID logs "Bookshelf started, allowing all tasks restart". M1.5 calls InkView `SignalTaskStarted()` (sends `0x514`) 0.5 s after start. Whether this is the missing gate is a hypothesis (Guess, moderate): no stock binary imports that function, so the stock home may send `0x514` by another route.
- M1.5 device test: `SignalTaskStarted` sent without error, but every swipe still sends `ev=149 par1=66` to task 0, from KOReader and from the stock settings app. So the taskmgr PID slot stays 0 (Certain). Monitor starts taskmgr in the supervisor (`0x316f4` → `0x2fa9c`, path `/ebrmain/bin/taskmgr.app` or the user-storage override, PID stored at shm `0x439c`) behind a per-slot restart countdown (`0x2a780`, slot 3). Why it is not running with the launcher is open.
- M1.6 (diagnostic): reads the whole kmsg ring buffer from boot and logs `.app` processes at 3, 15 and 60 s and after each gesture. With the `disable` file, a forked child logs the same for 180 s next to the stock home (`stock-diag.log`), for a side-by-side comparison.
- M1.6 comparison (Certain, kernel logs): with the stock home, monitor launches `reader_controller.app`, `control_panel_mgr.app`, `taskmgr.app` and `taskmgr_visualizer.app` about 1 s after the home's first frame; the gesture then goes to taskmgr (`taskmgr:dismiss0`) and `set_active_task_internal(-2)` brings home to front. With the launcher, none of them start.
- Cause (Certain, disassembly): monitor's taskmgr starter (`0x2fa9c`) only runs once flag `+0x24` (set by `MSG_START_SERVICES`, 0x600) or `+0x28` (`MSG_START_TASKMGR`, 0x602) is set; `0x601` is `MSG_LAST_OPEN_OPENED`. The stock home sends `iv_ipc_cmd(0x600, 0)` once after its first frame (bookshelf.app `0x1a980`). `iv_ipc_cmd(cmd, p)` = `hw_ipcrequest(cmd, p, 0, 0, 0, 100)`.
- M1.7 sends `iv_ipc_cmd(0x600, 0)` 0.5 s after start (replaces the M1.5 `SignalTaskStarted` call).
- Theme file format (Certain, decoded): `/usr/themes/Line.pbt` = "PocketBookTheme\x01" + header; index entries `u32 raw_size, u32 file_offset, u32 zlib_size` followed by `name:4\0` padded to 4 bytes; each resource is a zlib-compressed ibitmap (u16 width, height, depth, scanline + rows). App icons are 122x122, 8-bit: `<name>` = thin black lines (~3 px) on white, no background; `<name>_f` (focused/pressed) = white lines on a black circle. Launcher icons for Planner and InkPad Notes follow that style.
