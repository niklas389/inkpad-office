# Calendar and task planning on the InkPad One: plan

Status: draft for review, 2026-12-05. No application code yet.

Confidence scale used below:
- **Certain**: verified in source code or official documentation.
- **Strong**: several consistent sources, not verified on the device.
- **Guess**: reasoning without direct evidence; must be checked.

## 1. Requirements (as understood)

1. Show the Proton Calendar on the InkPad One in a usable day, week and month view.
2. Plan tasks on the device (create, complete, schedule onto days).
3. Work offline; sync when Wi-Fi is available.
4. Replace the built-in PocketBook calendar, which cannot sync with external calendars.

Open points are listed in section 7.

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

Implication: **reading** Proton is solved by the ICS link, with a delay of up to 8 hours. **Writing** to Proton from the device has no supported path.

## 4. Options for writing events and storing tasks

| Option | How | Pro | Contra | Effort |
|---|---|---|---|---|
| A. Read-only Proton + local tasks | Device fetches ICS; tasks in local SQLite | Simple, no server | No new events from the device; tasks exist only on the device | Low |
| B. Read-only Proton + own CalDAV server (recommended) | Device fetches Proton ICS and syncs a second calendar plus tasks (VTODO) with a self-hosted CalDAV server (e.g. Radicale). Proton subscribes to that server's calendar as an ICS feed | Events created on the device appear in Proton (read-only there); tasks sync to phone and tablet through any CalDAV client (e.g. DAVx5 + Tasks.org on Android) | Needs a server reachable from the device; device-created events are a separate calendar in Proton; Proton refresh delay applies in that direction too | Medium |
| C. Unofficial Proton API | Helper service uses Proton's open-source Go client libraries to decrypt and write calendar events | True two-way sync with the main calendar | Unofficial, can break at any change, holds Proton credentials and keys on a server, possible terms-of-service conflict, Proton is rewriting Calendar in 2026 | High, fragile |
| D. Move off Proton Calendar | Use a CalDAV provider | Full two-way sync | Contradicts the stated choice of Proton | Not evaluated |

## 5. Recommended architecture (Option B)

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
| UI language | C++ against InkView directly; Rust via `inkview-rs` with the Slint backend | C++: libical, libcurl and sqlite are C libraries already on the device, and the SDK targets C/C++ | Guess; depends on SDK compatibility with the 1030 firmware |
| SDK version | 6.8, 6.10, or headers taken from the device's own `libinkview.so` | Match the firmware's `libinkview.so` exactly | Strong |
| Alternative host | KOReader plugin (Lua) | Not preferred: no official InkPad One build, weaker pen support, the planner would live inside a reader | Strong |

## 7. Questions and challenges

1. **Write-back**: is a read-only view of the main Proton calendar acceptable, with new events from the device landing in a separate calendar? If two-way editing of the main calendar is mandatory, only Option C or D can deliver it.
2. **Server**: is there a machine that can run Radicale permanently (NAS, VPS, home server)? This decides between Option A and B.
3. **Tasks today**: where are tasks kept now? Proton has none. If they live in another app, that app's sync format matters more than the calendar.
4. **Delay**: Proton's ICS link refreshes within up to 8 hours. For same-day changes made on the phone, the device will be out of date. Is that acceptable for a "primary" planner?
5. **Input**: should tasks and events be entered with handwriting? The device has no handwriting recognition for third-party apps (Guess), so input would be the on-screen keyboard unless a recognizer is added.
6. **Firmware facts from the dumps**: needed before any code: firmware version string, `/ebrmain/lib/libinkview.so` (exported symbols), and the contents of `/mnt/ext1/applications` and `/ebrmain/config`. These confirm the SDK level and the app install path.

## 8. Phases

| Phase | Output | Depends on |
|---|---|---|
| 0. Verification | "Hello world" `.app` running on the InkPad One; SDK version confirmed | Question 6 |
| 1. Read-only calendar | Proton ICS shown in day/week/month views, offline cache | Phase 0 |
| 2. Tasks | Local tasks; CalDAV VTODO sync if a server exists | Questions 2, 3 |
| 3. Device-created events | Second calendar via CalDAV, subscribed in Proton | Question 1, 2 |
| 4. Planner features | Drag tasks onto days, daily planning page, optional pen notes per day | Phases 1 to 3 |

## Sources

- PocketBook GPL source: https://github.com/pocketbook/rk3566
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
