# Replacing the InkPad One home screen

Research only. Nothing has been changed on the device. Source: `rootfs_a` dump, firmware 6.11.1437 (Buildroot 2021.11, `VERSION=-gbda99a7fa`), static analysis of `monitor.app`, `bookshelf.app`, `libinkview.so`.

Confidence scale: **Certain** = read directly from disassembly or files. **Strong** = consistent evidence, not tested on device. **Guess** = plausible, unverified.

## 1. Findings

### 1.1 Which binary is the home screen

| Binary | Task name given by monitor | Role | Confidence |
|---|---|---|---|
| `/usr/bin/bookshelf.app` | `@Main_menu` | Home screen (sources `desktop/home/src/...`, `AppDataManager`, `@AddToHomeScreen`) | Certain |
| `/usr/bin/explorer.app` → `sreader/explorer-3` | `@Library` | Library | Certain |

`/ebrmain` is a symlink to `/usr`. Note: the earlier lead that `explorer.app` is the home screen is incorrect; it is the library.

### 1.2 How the home screen is started

Boot chain: `S90pbinit` → `/ebrmain/bin/monitor.app` (runs as root, never exits). `monitor.app` starts and supervises every UI task.

`monitor.app` routine at `0x2f5e4` (start home screen), decoded:

1. `access("/ebrmain/bin/bookshelf.app", F_OK)` must succeed, else abort.
2. If `hw_safemode()` (byte 6 of the shared hardware state, same as `libinkview` `hw_safemode`) is **0**:
   `access("/mnt/ext1/system/bin/bookshelf.app", X_OK)`; if it succeeds, **that file is launched instead of the stock binary**.
3. In safe mode the stock binary is always used.
4. Launched with task name `@Main_menu`, PID kept in the shared state (offset `0x4394`).

The same pattern exists for `explorer.app` (`0x2f710`), `scanner.app` and `taskmgr.app`. (Certain)

Callers:
- Boot (`0x87e0`–`0x880c`): if no last book is opened, home is started with argument `-i`. (Certain)
- Periodic supervisor (`0x315fc`): if the home task is not running, it is started again. The library is pre-started later. (Certain that it re-launches; interval not measured.)

Consequences:
- A file at `/mnt/ext1/system/bin/bookshelf.app` (user storage, FAT32, the partition exported over USB) replaces the home screen **without touching rootfs**. (Certain from code; not yet tested on device.)
- If the replacement exits or crashes, monitor restarts it. A broken replacement therefore produces a restart loop, not a brick. (Strong)
- OTA writes the inactive rootfs slot only, so the override in userdata survives OTA, unless PocketBook removes the feature in a future `monitor.app`. (Strong)
- Factory reset runs `rm -rf /mnt/ext1/system`, which removes the override. (Certain)
- `libinkview` and `settings.app` also contain `/mnt/ext1/system/bin` next to `/ebrmain/bin` (`${SYSTEM_APPLICATION_PATH}`), so user overrides seem to be a general firmware mechanism. (Guess; not traced.)

### 1.3 Officially supported customisation (no override)

`bookshelf.app` reads user files that merge with `/ebrmain/config/desktop/*`:

- `/mnt/ext1/system/config/desktop/view.json`: application list. User apps must use an ID starting with `U_`, path relative to `/mnt/ext1`, optional icon BMP. PocketBook apps can be hidden (`"visible": "0"`). Groups and sort order are configurable. (Certain; format documented in the stock file's `_comment`.)
- `/mnt/ext1/system/config/desktop/apps.json`: the app shortcut bar on the home screen (stock: Library, Notes, Bookstore, Browser, Apps). (Strong; stock default read, user override path found in binary.)

This can put KOReader, the calendar and notes apps on the home bar and hide store apps. It cannot remove the recent-books and store areas of the home screen. (Strong)

### 1.4 Other hooks found

| Hook | What it does | Usable? |
|---|---|---|
| `/mnt/secure/runonce/*.sh` | Run once at boot as user `sreader`, then deleted (gated by a global.cfg check, `0x1e788`) | Needs root to write `/mnt/secure`; one-shot, not a launcher hook |
| `/mnt/secure/services.disable` | Read by the supervisor; disables some services | Not analysed in detail |
| `dropbear` on USB RNDIS `192.168.205.1:22` | monitor starts or stops `/usr/bin/dropbear_service` from a state bit (`0x1ee6c`) | Trigger bit not identified. Possible rescue path, unverified |
| `S85zero` / `rename.sh` | Factory/service mode | Not part of normal boot (from boot-chain notes) |

USB mass storage switching (`ins_usb_mod.sh` / `rm_usb_mod.sh`, `USB->PC`) is handled inside `monitor.app`, not in the home screen. (Strong)

## 2. Options, least to most invasive

### A. Configure the stock home screen (`view.json`, `apps.json`)
- Effort: low. Root: no. Survives OTA: yes. Brick risk: none.
- Result: KOReader and own apps one tap away; store and unused apps hidden. The PocketBook home layout remains.

### B. User-storage override `/mnt/ext1/system/bin/bookshelf.app` (recommended)
- Effort: low (wrapper script) to medium (own launcher). Root: no. Rootfs unchanged. Survives OTA: yes (Strong).
- Variant B1: wrapper that `exec`s KOReader. Boot and the Home key lead to KOReader; exiting KOReader brings it back through the supervisor.
- Variant B2: own minimal launcher (InkView C or Qt, same toolchain as `device/`) listing KOReader, calendar, notes, Settings, Wi-Fi, USB.
- Risks:
  - Restart loop if the file starts but exits at once (for example a script error). Recovery below.
  - Home key semantics: monitor tracks the home task by PID. A wrapper must `exec` (not fork) so the PID stays the same. KOReader restarts itself inside `koreader.sh`, which keeps the PID. (Strong)
  - The low-memory handler in monitor can kill tasks; if it kills the home task, KOReader restarts and loses its in-memory state. (Guess)
  - monitor passes `-i` and possibly other arguments; the replacement must ignore unknown arguments. (Certain for `-i`)
  - monitor sets a different internal flag for a user-storage binary (stack slot `0x10`, `1` = stock, `0` = override). Meaning unknown. (Certain that it differs; effect unknown)

### C. Replace `bookshelf.app` in rootfs_a
- Root: yes (rootfs remounted ro by `S81pbdevices`). Lost on every OTA. No functional benefit over B, because B does the same through a supported path. Not recommended.

### D. Replace `monitor.app` or change `S90pbinit`
- monitor handles power, sleep, USB storage, task switching, the panel and low memory. Replacing it means rebuilding all of that. Boot failure here is a real brick risk (no `panic=` on the cmdline, A/B fallback only counts boot attempts, not a hung UI). Not recommended.

## 3. Recovery paths for option B

In order of preference:
1. Connect USB, choose PC connection, delete or rename `system/bin/bookshelf.app` on the device drive. Works as long as monitor and the USB prompt still run. (Strong; prompt not tested with a broken home screen)
2. Safe mode: when `hw_safemode()` is set, monitor ignores the override and does not reopen the last book. How to enter safe mode on this device is **not identified** (likely a key held at boot). (Certain that it exists; trigger unknown)
3. Root shell the user already has, then `rm /mnt/ext1/system/bin/bookshelf.app`.
4. Factory reset (deletes `/mnt/ext1/system`, all settings).

## 4. Assumptions worth checking

- **KOReader as home loses the app launcher.** KOReader on PocketBook cannot start other InkView apps out of the box. The calendar and notes apps from this project, and the full Settings app, would then only be reachable through the swipe-down panel (partial) or a KOReader plugin. B2 avoids this.
- **The override has not been tested on device.** Section 5 is a harmless first test.
- **Safe mode trigger unknown.** Before relying on any override, confirm that USB rescue works.

## 5. Proposed first device test (requires approval)

Wrapper that logs and then starts the stock home screen, so the device behaves as before:

```sh
#!/bin/sh
# /mnt/ext1/system/bin/bookshelf.app
echo "$(date) pid $$ uid $(id -u) args: $*" >> /mnt/ext1/system/bin/home-override.log
exec /ebrmain/bin/bookshelf.app "$@"
```

Expected: log line at boot with `-i`; home screen unchanged; Home key works. Remove the file to undo. Second step: replace the `exec` target with KOReader's launcher (path to confirm on device: `/mnt/ext1/applications/koreader.app`).

## 6. Decision and launcher outline (2026-12-06)

Decided by the user: option B2, a custom launcher at `/mnt/ext1/system/bin/bookshelf.app`. The override test (section 5) is approved; package in `device/home-override-test/`.

Requested layout:
- Dock at the bottom with fixed app shortcuts.
- Main area: calendar and task widgets plus a configurable grid of apps.

Override test result (2026-12-06): started at boot with `-i` as `uid=101(reader)`, parent `init`; stock home unaffected. Detailed plan: `launcher-plan.md`.

Outline:
- Toolkit: Qt Quick on the `pocketbook2` QPA plugin, shared with the calendar app. Not blocked: taps, text and HTTPS work in Qt; only live pen ink is slow (see docs/phase0.md in PR 1 for the startup recipe).
- Calendar/task widgets read the same local data as the calendar app (ICS cache and CalDAV VTODO), so the launcher needs no network code of its own.
- Configuration in a JSON file on user storage (dock entries, grid size and order, widget slots); apps are discovered from `/mnt/ext1/applications` and the stock `view.json` list.
- Fixed entries for Settings, Library fallback and USB, so stock functions stay reachable.
- Must ignore unknown arguments (`-i`) and never fork away from the PID monitor started.

## 7. Addresses (monitor.app, firmware 6.11.1437)

| Address | Content |
|---|---|
| `0x2f5e4` | Start home (`bookshelf.app`, `@Main_menu`) with user override |
| `0x2f710` | Start library (`explorer.app`, `@Library`) with user override |
| `0x315fc` | Supervisor; restarts home when not running |
| `0x87e0`–`0x880c` | Boot: open last book or start home with `-i` |
| `0x8990` | Safe mode suppresses opening the last book |
| `0x1e7a0` | `/mnt/secure/runonce/*.sh` as `sreader` |
| `0x27c80` / `0x27c90` | `dropbear_service start` / `stop` |
| `libinkview.so 0xd4834` | `hw_safemode()` = byte 6 of the shared hardware state |
