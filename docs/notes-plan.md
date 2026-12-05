# Note taking on the InkPad One: plan

Status: draft for review, updated 2026-12-05 with the rootfs_a dump, the Samsung Notes 4.4.49.69 APK and your answers.
Confidence scale used below: **Verified** (checked in source or a primary document), **Strong** (several independent sources agree), **Likely** (one source or solid inference), **Guess** (reasoned, not checked).

## 1. Goal

Handwritten note taking on the PocketBook InkPad One at the level of a reMarkable, with notes shared with Samsung Notes on a Galaxy Tab S9+. Files are synced by the user; Samsung Cloud is not used.

- Baseline: Samsung Notes files (`.sdocx`) can be read on the InkPad.
- Stretch: notes written on the InkPad can be opened and edited as strokes in Samsung Notes.

## 2. Findings

### 2.1 Device platform

| Fact | Evidence | Confidence |
| --- | --- | --- |
| Model code `1030`, Rockchip RK3566 (4x Cortex-A55), Linux 5.10.226, U-Boot 2017.09 | `pocketbook/rk3566` README, `kernel/arch/arm64/boot/dts/rockchip/1030.dts` | Verified |
| Userland is **32-bit ARM** (Buildroot `BR2_arm=y`, `BR2_cortex_a55=y`) on a 64-bit kernel | `buildroot/configs/rockchip_1030_defconfig` | Verified |
| Userland is hard-float (`armhf`, loader `/lib/ld-linux-armhf.so.3`), glibc 2.41, libstdc++ 6.0.34 (GCC 15) | rootfs_a dump | Verified |
| 10.3 in, 1872 x 1404, 226 ppi, 16 grey levels, 2 GB RAM, 32 GB storage | Expert Reviews, Galaxus | Strong |
| Firmware U1030.6.11.x; PocketBook SDK 6.10 / 6.11 obtainable from PocketBook support | KOReader issue #15018 | Likely |
| Third-party apps launch from the Apps list without jailbreak (KOReader does) | KOReader issue #15018 | Strong |

### 2.2 Pen input

| Fact | Evidence | Confidence |
| --- | --- | --- |
| Touch and pen share one Ilitek controller on I2C1 (address 0x41); no Wacom EMR digitizer is wired up (the EMR line is commented out) | `1030.dts` | Verified |
| The driver registers a **separate pen input device** with `ABS_X/Y`, `ABS_PRESSURE`, `ABS_TILT_X/Y`, `BTN_TOOL_PEN`, `BTN_TOOL_RUBBER` (eraser via invert), `BTN_STYLUS` (barrel button) | `kernel/drivers/input/touchscreen/ilitek/ilitek_main.c:641-695, 1195-1230` | Verified |
| Pressure and tilt ranges come from controller firmware at runtime, not from source | same | Verified (ranges unknown until read on device) |
| Stylus 2 is an active, battery-powered pen; side button acts as eraser; no palm rejection in stock app | Expert Reviews, Galaxus | Strong |
| Stock app pen latency 20 to 25 ms | Expert Reviews (single measurement) | Likely |

Consequence: a custom app can read the pen from `/dev/input/eventN` with pressure, tilt and eraser, and can implement palm rejection itself by ignoring touch while the pen is in range.

### 2.3 Display path

The E-Ink driver (`kernel/drivers/gpu/drm/rockchip/ebc-linux/`) is shipped as assembler, but its userspace API is in source (`ebc_uapi.h`, Verified):

- Buffers are dequeued, drawn and enqueued with a **dirty rectangle** (`EBC_IOC_DEQUEUE_BUF`, `EBC_IOC_ENQUEUE_BUF`, `struct ebc_area`).
- Waveform is chosen per update: mode `GC`/`GU`/`GLD`/`IN` and quality `DRAFT` ("fastest black and white update, high ghosting"), `UI`, `TEXT`, `IMAGE`.
- `EBC_IOC_SET_EXCLUSIVE` exists for exclusive access.

`GU` + `DRAFT` on a small dirty rectangle is the equivalent of the A2 mode that low-latency ink needs. Two ways to reach it:

1. **InkView SDK** (proprietary, keeps app lifecycle, sleep, menus consistent with the system). Whether it exposes a DRAFT/A2 partial update is not checked: Guess that it does (older SDKs have `DynamicUpdate`-style calls).
2. **Direct `/dev/ebc` ioctls** for the ink layer only. Lowest latency, but must not fight InkView for the panel. Confidence that this works alongside InkView: Guess.

### 2.4 Samsung Notes format (`.sdocx`)

| Fact | Evidence | Confidence |
| --- | --- | --- |
| [twangodev/sdocx](https://github.com/twangodev/sdocx) (Rust, also WASM and CLI) parses and renders `.sdocx` to SVG, PNG and PDF; active (last commit 2026-12-04, v1.x) | repository | Verified |
| It is **read-only**: no writer API exists | `crates/sdocx/src/lib.rs` exposes only `parse*` | Verified |
| Licence is **GPL-3.0** | `LICENSE` | Verified |
| Stroke samples (x, y, pressure, timestamp, tilt) are decoded; 11 of 44 pen types have faithful renderers, the rest use generic strokes | `docs/rendering-support.md` | Verified |
| The archive layout, record encoding and all integrity hashes (object, layer, page SHA-256 chains, `note.note` trailer) are documented and reproduced on 7,182 objects | `docs/file-format.md` | Verified |
| Reverse engineering is pinned to Samsung Notes 4.4.45.37 | `docs/file-format.md` | Verified |
| A writer that Samsung Notes accepts is achievable for "plain pen strokes on a page" | inference from the documented hashes and writer paths | Guess (medium); the only proof is Samsung Notes opening the file |

### 2.5 Findings from the rootfs_a dump

| Fact | Evidence | Confidence |
| --- | --- | --- |
| **Qt 6.10.3** (armhf, hard-float, built with Clang 20.1.8) ships on the device, including Qt Quick, Widgets, Svg and Pdf, with PocketBook's own platform plugins `libqpocketbook2.so` / `libqpocketbook2egl.so` | `/usr/lib/libQt6*`, `/usr/plugins/platforms/` | Verified |
| `libinkview.so` exports `PartialUpdateHandwrite`, `DynamicUpdateA2`, `ExitUpdateA2`, `IsInA2Update`, `hw_get_pen_battery_capacity`, `_device_has_activepen` | `nm -D` | Verified (signatures still need the SDK headers) |
| `librkebc.so` exposes an OSD overlay path (`rkebc_client_init_osd`, `rkebc_client_transmit_osd_buf`) next to normal buffer commits | `nm -D` | Verified that it exists; Guess that the stock app uses it for live ink |
| The stock notes app `pb_notes_app.app` (87 MB) is Qt 6 + Skia + **MyScript iink** (handwriting recognition) and refuses to save without a PocketBook account ("Notes won't be saved in demo mode. Sign in to save them.") | strings, `readelf -d` | Verified |
| `notes.app` and `calendar.app` are also Qt Quick apps; `scribble.app` is plain InkView | `readelf -d` | Verified |

Consequence: our app can be a **Qt 6 app that links the device's own Qt** and uses the PocketBook platform plugin for windowing, input and refresh, with InkView calls for the handwriting update mode. No GUI toolkit has to be shipped.

## 3. Assumptions and answers

1. **What fails in the stock app:** forced account login, app functionality and missing features (your answer). Ink latency is therefore not the main problem; the stock app already reaches 20 to 25 ms on the same hardware path. Phase 0 only has to show that we reach the same.
2. **Read-only `.sdocx` needs no device app.** `sdocx-cli note.sdocx -o note.pdf` on the always-on server produces PDFs the stock reader opens.
3. **Getting the files out:** the tablet is rooted, so no manual export is needed. Samsung Notes 4.4.49.69 keeps notes as `.sdocx` files under an `SDocData` folder in its app storage, indexed by `databases/sdoc.db` (table `sdoc`, columns `filePath`, `absolutePath`, `lastModifiedAt`, `isDeleted`). Evidence: strings in the APK. Confidence: Likely; check with `su -c 'find /data/data/com.samsung.android.app.notes -name "*.sdocx" | head'`.
4. **Samsung Notes stays on the tablet (your answer).** Two-way editing therefore needs an `.sdocx` writer. Root also opens a second route for InkPad to tablet: a small agent on the tablet copies files into place, instead of relying on Samsung Notes' import.
5. **Talking to Samsung's sync service from the InkPad: not recommended.** The API is undocumented and authenticated with your Samsung account, so the InkPad would hold a Samsung account token; Samsung can change it at any time, and it may breach their terms. Pulling files from the rooted tablet gives the same result with none of that. Confidence that the cloud route would work long term: Guess, low.

## 4. Recommended architecture

```
 Galaxy Tab S9+                Sync (user-chosen)            InkPad One
 Samsung Notes  --.sdocx-->   folder (Syncthing,     -->   Notes app (C++17, armhf)
                <-- .pdf /     WebDAV, USB)                  - pen: evdev reader thread
                    .sdocx                                   - ink: DRAFT partial updates
                                                              - UI/lifecycle: InkView SDK
                                                              - store: own stroke format
                                                              - import: sdocx -> raster/vector
                                                              - export: PDF, later .sdocx
```

- **Language and build**: C++17 with Qt 6.10 (Qt Quick for the UI shell), cross-compiled for `arm-linux-gnueabihf` against the device's own glibc 2.41, libstdc++ and Qt libraries copied from the rootfs dump as a sysroot. Nothing large is bundled. Confidence: Strong that it builds; Likely that the PocketBook platform plugin accepts a third-party Qt app (KOReader does not use it, so there is no precedent yet).
- **Ink pipeline**: dedicated thread reads the pen device, draws pressure-width segments into an 8-bit grey buffer, and pushes the bounding box of each new segment with `GU | DRAFT`; on pen-up, the stroke area is redrawn with `TEXT` quality to remove ghosting. This is the standard e-ink note-taking technique. Confidence: Strong for the technique, Guess for the latency it reaches here.
- **Storage**: own append-only format per notebook (pages, strokes with x, y, pressure, tilt, timestamp in float). It keeps the data a superset of what `.sdocx` stores, so a later writer loses nothing. Confidence: Strong.
- **Tablet side (rooted)**: a small script or Termux job pulls new or changed `.sdocx` files from `SDocData` (using `sdoc.db` for titles and deletions) to the always-on server.
- **Server side**: Syncthing or WebDAV between server and InkPad; `sdocx-cli` converts to PDF on the server for Phase 1.
- **Samsung import on the InkPad**: `sdocx-cli` as a separate process (renders to PDF or PNG), which also keeps the app outside the GPL-3.0 if that matters. Linking the crate instead makes the app GPL-3.0. Run it on the device or on the sync host.
- **Samsung export**: Phase 2 PDF; Phase 3 an `.sdocx` writer, contributed upstream to `twangodev/sdocx` if accepted.

## 5. Phases

| Phase | Output | Exit criterion |
| --- | --- | --- |
| 0. Spikes | Toolchain matching the device; "hello" app launched from Apps; pen event logger (rate, pressure and tilt ranges); ink demo via InkView and via `/dev/ebc` | Measured pen-to-pixel latency for both paths (slow-motion phone video), and a choice between them |
| 1. Read-only Samsung notes | Tablet pull script (root) + server conversion `.sdocx` to PDF + transport to the InkPad | Your real notes open on the InkPad with acceptable fidelity |
| 2. Notes app MVP | Notebooks and pages, pen with pressure, eraser (button), undo, lasso later, templates, palm rejection, PDF export | You use it instead of the stock app for two weeks |
| 3. `.sdocx` writer (stretch) | Append InkPad strokes to a Samsung-created note, then create notes from scratch | Samsung Notes on the Tab opens and edits the result |

Phase 1 is independent of Phases 0 and 2 and can start immediately.

### Phase 0 results (2026-12-05, inktest v1 to v3 on the device)

- Apps run as uid 101 and cannot open `/dev/input` (Permission denied). Pen data comes through InkView's touch history instead, the same source the PocketBook Qt plugin uses. Verified.
- That data gives pen pressure (up to about 3,300 seen), pen versus finger, and two values that are likely tilt. Firmware 6.11 adds two fields compared with the public SDK 6.5 struct. Verified.
- Palm rejection by device type works. Verified.
- Live ink: `DynamicUpdateBW` (used by the stock app) and `PartialUpdateBW` feel fastest; `DynamicUpdateA2` blocks about 80 ms per call. Measured call times; pen-to-ink latency not measured with a camera.

## 6. Needed from you

Received: rootfs_a dump, Samsung Notes 4.4.49.69 APK, boot chain notes, answers.

1. Sample `.sdocx` files: not needed now. They are needed to validate Phase 1; with root, a copy of the `SDocData` folder is the simplest sample set.
2. The output of `su -c 'find /data/data/com.samsung.android.app.notes -name "*.sdocx" | head'` on the tablet, to confirm the storage path.
3. The PocketBook SDK 6.11 headers, if PocketBook support will send them; otherwise the InkView function signatures have to be taken from older public SDKs and checked by experiment.
4. How you prefer files to reach the InkPad: Syncthing, WebDAV from your server, or USB.

## Sources

- PocketBook GPL source: https://github.com/pocketbook/rk3566
- sdocx toolkit: https://github.com/twangodev/sdocx
- KOReader InkPad One support: https://github.com/koreader/koreader/issues/15018
- Expert Reviews: https://www.expertreviews.co.uk/technology/tablets-ereaders/pocketbook-inkpad-one-review
- Galaxus review: https://www.galaxus.de/en/page/pocketbook-inkpad-one-linux-based-e-ink-tablet-tested-42544
