# Note taking on the InkPad One: plan

Status: draft for review, 2026-12-05.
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
| Userland is hard-float (`armhf`), glibc 2.41, vendor UI library `libinkview.so` needs an executable stack | KOReader issue #15018 (third-party reports) | Likely; confirm from the rootfs dump |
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

## 3. Assumptions worth challenging

1. **"The built-in notes app is unusable."** The reviewer measured 20 to 25 ms pen latency and called note taking "solid". If the problem is features (palm rejection, organisation, export, sync) rather than ink feel, the latency engineering in Phase 0 shrinks and the work moves to the app layer. What exactly fails for you?
2. **"Read-only `.sdocx` on the InkPad needs an app."** It does not. `sdocx-cli note.sdocx -o note.pdf` on a PC or phone produces a vector PDF that the stock reader opens today. This makes the baseline a sync script, not device code.
3. **"I will sync Samsung Notes files myself."** Without Samsung Cloud, Samsung Notes keeps notes in app-private storage; getting `.sdocx` out usually means a manual "Save as file" per note. Confidence: Likely. Check how you would export them in bulk before building on it.
4. **"Cross-device means Samsung Notes."** Two-way stroke editing depends on a writer that does not exist and that Samsung can break with any app update. If Samsung Notes on the tablet is negotiable, an open, cross-platform format avoids that risk entirely. If it is not negotiable, InkPad to tablet can start as PDF import (strokes arrive as a flat background, not editable).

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

- **Language and build**: C++17, cross-compiled for `arm-linux-gnueabihf` against the device's glibc (taken from the rootfs dump), dependencies bundled. Rust is the alternative if the `sdocx` crate is linked in-process (`armv7-unknown-linux-gnueabihf`). Confidence: Strong that either builds; Likely that C++ with InkView is simpler, since the SDK is a C API.
- **Ink pipeline**: dedicated thread reads the pen device, draws pressure-width segments into an 8-bit grey buffer, and pushes the bounding box of each new segment with `GU | DRAFT`; on pen-up, the stroke area is redrawn with `TEXT` quality to remove ghosting. This is the standard e-ink note-taking technique. Confidence: Strong for the technique, Guess for the latency it reaches here.
- **Storage**: own append-only format per notebook (pages, strokes with x, y, pressure, tilt, timestamp in float). It keeps the data a superset of what `.sdocx` stores, so a later writer loses nothing. Confidence: Strong.
- **Samsung import**: `sdocx-cli` as a separate process (renders to PDF or PNG), which also keeps the app outside the GPL-3.0 if that matters. Linking the crate instead makes the app GPL-3.0. Run it on the device or on the sync host.
- **Samsung export**: Phase 2 PDF; Phase 3 an `.sdocx` writer, contributed upstream to `twangodev/sdocx` if accepted.

## 5. Phases

| Phase | Output | Exit criterion |
| --- | --- | --- |
| 0. Spikes | Toolchain matching the device; "hello" app launched from Apps; pen event logger (rate, pressure and tilt ranges); ink demo via InkView and via `/dev/ebc` | Measured pen-to-pixel latency for both paths (slow-motion phone video), and a choice between them |
| 1. Read-only Samsung notes | Script: `.sdocx` folder to PDF folder, run on PC or phone | Your real notes open on the InkPad with acceptable fidelity |
| 2. Notes app MVP | Notebooks and pages, pen with pressure, eraser (button), undo, lasso later, templates, palm rejection, PDF export | You use it instead of the stock app for two weeks |
| 3. `.sdocx` writer (stretch) | Append InkPad strokes to a Samsung-created note, then create notes from scratch | Samsung Notes on the Tab opens and edits the result |

Phase 1 is independent of Phases 0 and 2 and can start immediately.

## 6. Needed from you

1. What fails in the stock notes app (ink feel, features, organisation, export)?
2. From the dumps: only the root file system / system partition (for glibc, `libinkview.so`, how apps are packaged). Do not share the user-data partition; it can hold account tokens.
3. Samsung Notes version on the Tab (Settings > Apps > Samsung Notes) and 3 to 5 sample `.sdocx` files, including one with several pen types.
4. Whether the PocketBook SDK 6.11 can be requested from PocketBook support in your name.
5. Whether Samsung Notes on the tablet is fixed, or open to change (assumption 4).

## Sources

- PocketBook GPL source: https://github.com/pocketbook/rk3566
- sdocx toolkit: https://github.com/twangodev/sdocx
- KOReader InkPad One support: https://github.com/koreader/koreader/issues/15018
- Expert Reviews: https://www.expertreviews.co.uk/technology/tablets-ereaders/pocketbook-inkpad-one-review
- Galaxus review: https://www.galaxus.de/en/page/pocketbook-inkpad-one-linux-based-e-ink-tablet-tested-42544
