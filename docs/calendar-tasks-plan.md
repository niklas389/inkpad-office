# Calendar and task planning on the InkPad One: plan

Status: draft for review, revision 2 (2026-12-05), after analysis of the `rootfs_a` dump. No application code yet.

Confidence scale used below:
- **Certain**: verified in source code or official documentation.
- **Strong**: several consistent sources, not verified on the device.
- **Guess**: reasoning without direct evidence; must be checked.

## 1. Requirements (as understood)

1. Show the Proton Calendar on the InkPad One in a usable day, week and month view.
2. Plan tasks on the device (create, complete, schedule onto days).
3. Work offline; sync when Wi-Fi is available.
4. Replace the built-in PocketBook calendar, which cannot sync with external calendars.

Answers received (2026-12-05): a self-hosted server is available (always on); tasks are currently kept as Proton Calendar events; a refresh faster than 8 hours is wanted; using Proton's open-source code for direct sync should be evaluated.

## 2. Platform findings

| Finding | Confidence | Evidence |
|---|---|---|
| InkPad One is model `1030`: RK3566, 2 GB RAM, 32 GB, 10.3" 1404x1872 Mobius panel, active stylus | Certain | `pocketbook/rk3566` README, Android Authority, TechRadar |
| Kernel is arm64 Linux 5.10.226, but the **userspace is 32-bit ARM** (`BR2_arm=y`, `cortex_a55`, glibc 2.41, GCC 15.2) | Certain | `buildroot/configs/rockchip_1030_defconfig` |
| The PocketBook UI is closed source in `/ebrmain`, built on Qt with a custom platform plugin (`QT_QPA_PLATFORM=pocketbook2`) | Certain | `rootfs-overlay/etc/init.d/S90pbinit` |
| The E-Ink (EBC) display driver is shipped only as assembler files, so a custom kernel or a non-PocketBook display stack is impractical | Certain | README, `kernel/drivers/gpu/drm/rockchip/ebc-linux/` |
| The root file system is read-only ext2; updates go through signed `swupdate` packages | Certain | `etc/fstab`, `recovery-overlay/etc/swupdate.pk*` |
| Useful libraries already on the device: libical 3.0.20, sqlite 3.48, libcurl 8.12 with OpenSSL 3.5, libsoup3, jsoncpp | Certain | `userspace/rootfs/sources/` |
| Third-party apps run as `.app` binaries from the user storage (`/mnt/ext1/applications`) using the InkView C API (`libinkview`) | Strong for older models, Guess for the InkPad One firmware | MobileRead SDK wiki, inkview-rs |
| Current community SDK level is 6.10 (inkview-rs bindings, April 2026) | Strong | inkview crate changelog |
| No official KOReader build for the InkPad One; one community build reportedly works (June 2026) | Strong | MobileRead KOReader thread, post #606 |
| Built-in calendar "can't be synced to your external calendar"; pen latency about 20 to 25 ms | Strong | Expert Reviews, June 2026 |

### Verified in the `rootfs_a` dump (firmware 6.11.1437)

| Finding | Confidence | Evidence |
|---|---|---|
| Firmware version 6.11.1437 (`/usr/.version`), Buildroot 2021.11 `-gbda99a7fa` | Certain | dump |
| Device ships **Qt 6.10.3** (Core, Gui, Qml, Quick, QuickControls2, Network, Sql, Svg, WebEngine, and more) in `/ebrmain/lib` | Certain | dump |
| The built-in `calendar.app` and `notes.app` are **Qt Quick (QML) apps** that also link `libinkview.so`; Qt runs on the `pocketbook2` platform plugin, which wraps InkView's E-Ink update modes (Partial, DU4, A2, HQ), the system keyboard and the control panel | Certain | `readelf -d`, `libqpocketbook2.so` strings |
| `libinkview.so` exports 2,551 symbols incl. `InkViewMain`, `OpenScreen`, `PartialUpdate*`, `DynamicUpdateA2`, `OpenKeyboard` | Certain | `nm -D` |
| MyScript **iink** handwriting recognition libraries are on the device (`libiink.so`, `libMyScript*.so`) and used by `pb_notes_app.app` | Certain (presence); Guess (whether a third-party app may use them, licensing) | dump |
| Pen events reach Qt apps through the platform plugin | Guess | no tablet strings found in the plugin; needs a test |

Implication: a third-party app can use the **same stack as PocketBook's own calendar**: Qt 6.10 + QML on the `pocketbook2` plugin. That is much faster to develop than a raw InkView UI and gets E-Ink refresh handling for free. It requires a Qt 6.10.3 armhf cross build whose ABI matches the device; the sysroot can be built from the dump. (Strong; not yet tested.)

Implication: the app must be a 32-bit ARM (armhf) InkView application that uses the stock display stack. No root access or firmware change is required for that, which keeps the device updatable.

## 3. Proton Calendar findings

| Finding | Confidence | Evidence |
|---|---|---|
| Proton Calendar has no CalDAV, read or write | Strong | Proton UserVoice request still open; Mailfence (June 2026); not mentioned in Proton's 2026 roadmap |
| Proton Bridge does not expose calendars | Strong | No mention in Proton documentation or roadmap |
| A calendar can be shared as a **read-only ICS link** ("Full view" includes title, description, location, participants). Paid plan, web app only, up to 5 links per calendar | Certain | proton.me/support/share-calendar-via-link |
| ICS link changes can take **up to 8 hours** to appear | Certain | same page |
| The link contains the decryption key: anyone with it can read the calendar | Certain | same page |
| Proton Calendar can **subscribe to external ICS URLs** (read-only inside Proton) | Strong (page found, not read in full) | proton.me/support/subscribe-to-external-calendar |
| Proton Calendar is being rewritten in 2026 (offline mode); no API announced | Strong | Proton roadmap, April 2026 |
| Proton has no task/to-do feature | Strong | Not in product or roadmap |
| A third-party CalDAV bridge (hydroxide PR #339) was rejected by its maintainer | Certain | GitHub |

| Proton's official Go client library `ProtonMail/go-proton-api` (MIT, last commit 2026-12-02) implements calendar **reading with full decryption**: `GetCalendars`, `GetCalendarKeys`, `GetCalendarPassphrase`, `GetAllCalendarEvents`, `CalendarEventPart.Decode` | Certain | source code |
| The same library has **no** create, update or delete for calendar events | Certain | source code |
| Event creation and its encryption are implemented in Proton's web client (`ProtonMail/WebClients`, GPL-3.0) and would have to be ported | Strong (not inspected) | |

Implication: **reading** Proton is possible in two ways: the ICS link (supported, up to 8 hours delay) or `go-proton-api` on the user's server (unofficial use of an official library, refresh every few minutes). **Writing** to Proton has no supported path; it needs a port of the web client's event encryption.

## 4. Options for writing events and storing tasks

| Option | How | Pro | Contra | Effort |
|---|---|---|---|---|
| A. Read-only Proton + local tasks | Device fetches ICS; tasks in local SQLite | Simple, no server | No new events from the device; tasks exist only on the device | Low |
| B. Read-only Proton + own CalDAV server (recommended) | Device fetches Proton ICS and syncs a second calendar plus tasks (VTODO) with a self-hosted CalDAV server (e.g. Radicale). Proton subscribes to that server's calendar as an ICS feed | Events created on the device appear in Proton (read-only there); tasks sync to phone and tablet through any CalDAV client (e.g. DAVx5 + Tasks.org on Android) | Needs a server reachable from the device; device-created events are a separate calendar in Proton; Proton refresh delay applies in that direction too | Medium |
| C. Unofficial Proton API | Helper service uses Proton's open-source Go client libraries to decrypt and write calendar events | True two-way sync with the main calendar | Unofficial, can break at any change, holds Proton credentials and keys on a server, possible terms-of-service conflict, Proton is rewriting Calendar in 2026 | High, fragile |
| C1. Proton gateway, read (recommended) | Server service built on `go-proton-api`: logs in once, pulls and decrypts events every few minutes, serves them over CalDAV next to a normal CalDAV store for tasks | Minutes instead of hours; no secret ICS link; uses Proton's own library | Unofficial API use: Proton can change it, login may need CAPTCHA or 2FA handling, account keys live on the server | Medium |
| C2. Proton gateway, write | C1 plus event create/update/delete, ported from WebClients | Edit the main calendar from the device | Highest effort and breakage risk; an encryption bug could corrupt events; Calendar is being rewritten in 2026 | High |
| D. Move off Proton Calendar | Use a CalDAV provider | Full two-way sync | Contradicts the stated choice of Proton | Not evaluated |

## 5. Decided architecture (revision 3, 2026-12-05): Option B

Decision by the user: no Proton API. Proton is read through its "Full view" share link (ICS, read-only, up to 8 hours delay). Everything editable (tasks as VTODO, events created on the device) lives on a self-hosted CalDAV server. Proton subscribes to the device calendar as an ICS feed if it should appear there. Option C1 (gateway) stays documented below as an upgrade path if the delay becomes a problem; the device app is identical in both cases except for the Proton source.

## 5a. Superseded: revision 2 (Option C1, then B for writes, C2 later)

Reason for the change: the user has an always-on server and wants faster refresh than 8 hours. `go-proton-api` makes reading with decryption a moderate task; writing is a separate, riskier step that can be added later.

```
 Proton API ◄──go-proton-api (read, every ~5 min)── Gateway on user's server
                                                    - CalDAV: Proton calendars (read-only)
                                                    - CalDAV: tasks (VTODO) + "InkPad" calendar (read/write)
                                                    - later: write-back to Proton (C2)
                                                           ▲
                                                           │ CalDAV, HTTPS
                                                           ▼
                                             InkPad One app (Qt 6.10 QML, armhf)
                                             - SQLite cache, offline-first
                                             - day / week / month / task views
 Phone/tablet CalDAV clients ◄── tasks, InkPad calendar ──┘
```

The device app speaks only CalDAV, so it does not depend on Proton and can stay unchanged if Proton later offers CalDAV or the gateway is replaced. The ICS link remains a fallback if the Proton login breaks.

### Earlier recommendation (revision 1, Option B)

```
 Proton Calendar ──(ICS link, read-only, ≤8 h)──────────────┐
        ▲                                                   ▼
        │ subscribes (ICS)                         InkPad One app (InkView, armhf)
        │                                          - libcurl fetch, libical parse
 Self-hosted CalDAV (Radicale) ◄──CalDAV two-way──► - SQLite cache, offline-first
   - "InkPad" calendar (VEVENT)                     - day / week / month / task views
   - task lists (VTODO)                             - pen and touch input
        ▲
        └── phone / tablet CalDAV clients (DAVx5, Tasks.org, Thunderbird)
```

Device app components:
1. **Sync core** (C++ library, testable on a desktop): ICS fetch, CalDAV (`PROPFIND`, `REPORT`, `PUT` with ETags), libical parsing, recurrence expansion, SQLite cache. No UI dependency.
2. **UI shell**: InkView application with views designed for E-Ink (no animation, partial refresh, large touch targets). Language choice in section 6.
3. **Credentials**: Proton ICS URL and CalDAV password in a file on the device storage, readable only by the app. The ICS URL must be treated as a secret.

Server: one small Radicale instance (container or package) on a NAS, VPS or home server, behind HTTPS. If no server exists, Option A is the fallback and B can be added later without changing the UI.

## 6. Technical choices still open

| Choice | Candidates | Current lean | Confidence |
|---|---|---|---|
| UI stack | Qt 6.10 QML on `pocketbook2` (as the built-in apps); raw InkView C/C++; Rust `inkview-rs` + Slint | **Qt 6.10 QML**, C++ core | Strong (built-in apps use it); third-party launch untested |
| SDK version | Headers matching firmware 6.11 `libinkview.so`; community SDK 6.10 | 6.10 headers, checked against the 2,551 exported symbols | Strong |
| Gateway language | Go (uses `go-proton-api` directly) | Go | Certain that the library is Go |
| Alternative host | KOReader plugin (Lua) | Not preferred: no official InkPad One build, weaker pen support, the planner would live inside a reader | Strong |

## 7. Questions and challenges

Decided 2026-12-05: tasks are real CalDAV tasks (VTODO) on the user's server, not Proton events. Write-back to Proton (C2) is therefore not needed for tasks.

Revision 2 status: questions 2 and 6 are answered; 1, 3 and 4 are partly answered (see section 1). Remaining:
- **Tasks as Proton events**: should the new task list stay inside Proton (tasks stored as events, visible everywhere Proton is) or move to CalDAV VTODO (real tasks with due dates and completion, but not visible in the Proton apps)? The first needs write-back (C2).
- **Account risk**: the gateway holds keys that decrypt the whole Proton account's calendars. A dedicated Proton account sharing its calendars would limit that, if the plan allows sharing.

Original questions (revision 1):

1. **Write-back**: is a read-only view of the main Proton calendar acceptable, with new events from the device landing in a separate calendar? If two-way editing of the main calendar is mandatory, only Option C or D can deliver it.
2. **Server**: is there a machine that can run Radicale permanently (NAS, VPS, home server)? This decides between Option A and B.
3. **Tasks today**: where are tasks kept now? Proton has none. If they live in another app, that app's sync format matters more than the calendar.
4. **Delay**: Proton's ICS link refreshes within up to 8 hours. For same-day changes made on the phone, the device will be out of date. Is that acceptable for a "primary" planner?
5. **Input**: should tasks and events be entered with handwriting? The device has no handwriting recognition for third-party apps (Guess), so input would be the on-screen keyboard unless a recognizer is added.
6. **Firmware facts from the dumps**: needed before any code: firmware version string, `/ebrmain/lib/libinkview.so` (exported symbols), and the contents of `/mnt/ext1/applications` and `/ebrmain/config`. These confirm the SDK level and the app install path.

## 8. Phases

| Phase | Output | Depends on |
|---|---|---|
| 0. Verification | Qt 6.10.3 armhf cross toolchain from the dump; "hello world" QML `.app` running on the InkPad One with pen and touch | none |
| 0b. Gateway read | `go-proton-api` login and decrypted event list on the user's server | none |
| 1. Read-only calendar | Proton ICS shown in day/week/month views, offline cache. **Done; works on the device (2026-12-05).** | Phase 0 |
| 2. Tasks | CalDAV VTODO lists, offline queue, tasks in day and month views, German labels. **Built and tested against a local Radicale and under emulation (2026-12-06); not yet tested on the device or against the real server.** | Server address |
| 3. Device-created events | Second calendar via CalDAV, subscribed in Proton | Question 1, 2 |
| 4. Planner features | Drag tasks onto days, daily planning page, optional pen notes per day | Phases 1 to 3 |

## Sources

- PocketBook GPL source: https://github.com/pocketbook/rk3566
- Proton Go client: https://github.com/ProtonMail/go-proton-api
- Proton web clients: https://github.com/ProtonMail/WebClients
- Proton calendar sharing link: https://proton.me/support/share-calendar-via-link
- Proton external calendar subscription: https://proton.me/support/subscribe-to-external-calendar
- Proton 2026 roadmap: https://proton.me/blog/2026-spring-summer-roadmaps
- Mailfence on Proton and CalDAV: https://blog.mailfence.com/proton-calendar-support-caldav/
- hydroxide PR #339: https://github.com/emersion/hydroxide/pull/339
- inkview-rs: https://github.com/simmsb/inkview-rs, changelog https://docs.rs/crate/inkview/latest/source/CHANGELOG.md
- PocketBook SDK (historic): https://wiki.mobileread.com/wiki/SDK_PocketBook
- KOReader on PocketBook thread: https://www.mobileread.com/forums/showthread.php?p=4591862
- Android Authority launch article: https://www.androidauthority.com/pocketbook-inkpad-one-launch-3639730
- TechRadar: https://www.techradar.com/tablets/ereaders/the-inkpad-one-is-a-new-linux-powered-rival-to-the-kindle-scribe
- Expert Reviews: https://www.expertreviews.co.uk/technology/tablets-ereaders/pocketbook-inkpad-one-review
