# Phase 0: verification on the device and the server

Goal: prove the two foundations before any planner code is written.

1. A third-party Qt 6 QML app runs on the InkPad One on the stock PocketBook Qt stack, and the pen and the touch panel deliver usable input events.
2. A CalDAV server is running and holds tasks.

## 1. Device probe (`device/probe`)

### What it does

- Shows Qt version, platform plugin, screen size and DPI.
- Logs every press/release of finger, pen and mouse events with the device name, type and pressure, and counts move events per type.
- Lets you draw with the pen in the lower area (tests how fast strokes appear with the default refresh).
- "Test HTTPS" fetches `https://www.example.com/` (tests TLS and certificate trust on the device).
- "Exit" closes the app.
- Writes everything to `/mnt/ext1/inkpad-probe.log` (the root of the device storage over USB).

### Install

1. Connect the InkPad over USB.
2. Copy `inkpad-probe.app` into the `applications` folder on the device storage (`/mnt/ext1/applications/`, the same folder as KOReader).
3. Eject, open the app list on the device and start "inkpad-probe".

Alternative over SSH (you have root): copy the file to `/mnt/ext1/applications/`, `chmod +x`, and start it from the shell. The probe sets `QT_QPA_PLATFORM=pocketbook2` itself if the variable is missing.

### Test sequence

1. Start the app; note whether the screen is drawn correctly.
2. Tap "Test HTTPS" once.
3. Tap the drawing area with a finger, then draw with the pen, then press the pen's side button while touching the screen.
4. Draw a fast stroke and a slow stroke; note the visible delay.
5. Tap "Exit".
6. Copy `inkpad-probe.log` from the device storage and attach it here.

### Expected outcomes and what they mean

| Observation | Meaning |
|---|---|
| App does not appear in the list | The launcher does not scan `/mnt/ext1/applications` on this firmware; then start it over SSH and we look for the right registration (`/ebrmain/config/desktop/apps/apps.json`). |
| Screen stays black or the app exits at once | The `pocketbook2` plugin needs an initialisation that PocketBook's own apps do through InkView; the log shows the error. |
| Pen events are `Tablet*` with pressure | Best case: pen and finger can be told apart. |
| Pen events are only `Touch*` or `Mouse*` | Pen and finger look the same to Qt; palm rejection would need the raw input device (`evdev`). |
| Strokes appear only after lifting the pen | The plugin's default refresh is too slow for writing; a fast-update mode (A2/DU) is needed for ink. |

## How the probe is built

- Compiler: Ubuntu `g++-arm-linux-gnueabihf` (GCC 13). Its output runs against the device's newer glibc 2.41 and libstdc++ (GCC 15).
- Qt headers, `moc` and `rcc`: a host Qt 6.10.3 (`aqt install-qt linux desktop 6.10.3 linux_gcc_64`). Same version as the device's Qt 6.10.3.
- Linking: directly against the device's own `libQt6*.so` from the `rootfs_a` dump. Every imported symbol was checked to exist in the device libraries.
- `libinkview.so` is linked directly (as in PocketBook's own apps). It is marked as needing an executable stack, and glibc 2.41 refuses to load such a library later through `dlopen()`, which is how Qt loads the `pocketbook2` plugin. Found in the first device test (2026-12-05): "cannot enable executable stack as shared object requires".
- Known risk: Qt feature flags in the host headers (`qconfig.h`) may differ from the device build. This does not matter for the probe; it matters if the planner uses optional features. Confidence: Strong.
- Emulation test: the binary starts under `qemu-arm` with the device root as library root, loads the device's QtQuick modules and runs its event loop on the `offscreen` platform. The real `pocketbook2` plugin cannot run in emulation (no E-Ink hardware), so the device test is still required.

Build:

```sh
sudo apt install g++-arm-linux-gnueabihf
pip install aqtinstall && aqt install-qt linux desktop 6.10.3 linux_gcc_64 -O ~/qt
# extract rootfs_a.img (debugfs -R "rdump / <dir>" rootfs_a.img)
make -C device/probe QT_HOST=~/qt/6.10.3/gcc_64 DEVICE_ROOT=<dir>
```

Emulated run:

```sh
qemu-arm -L <dir> -E QT_QPA_PLATFORM=offscreen -E QT_QUICK_BACKEND=software \
  -E QML_IMPORT_PATH=<dir>/usr/qml device/probe/build/inkpad-probe.app
```

## 2. CalDAV server (`server/caldav`)

Follow `server/caldav/README.md`. The configuration was tested locally with Radicale 3.9.3: requests without login are refused (401), a task list can be created and a VTODO stored and listed.

Report back: the public HTTPS URL of the server (no password), and whether the `Tasks` list and the `InkPad` calendar exist.

## Results on the device (2026-12-06, firmware 6.11.1437)

Build 6 runs and draws. Five fixes were needed, all now in `device/probe`:

| Build | Symptom on the device | Cause | Fix |
|---|---|---|---|
| 1 | `pocketbook2` plugin "found but could not be loaded" | `libinkview.so` requires an executable stack; glibc 2.41 refuses to `dlopen()` it later | Link `libinkview.so` into the executable |
| 2-4 | Silent abort after `OpenTheme` | Qt fatal error; the plugin replaces Qt's message handler and discards the message | Re-install own handler after `QGuiApplication`, chain to the plugin's |
| 4 | (cause of the abort) | Apps run with different real and effective user IDs (log shows uid 101); Qt refuses setuid unless allowed. Built-in apps also select the software scene graph and the threaded render loop | `setSetuidAllowed(true)`, `setGraphicsApi(Software)`, `QSG_RENDER_LOOP=threaded`, as in `calendar.app` |
| 5 | Runs, screen blank, "QPainter::begin: Paint device returned engine == 0" | `visibility: Window.FullScreen` without a size gives no drawable surface | `width: Screen.width; height: Screen.height`, as in `calendar.app`'s root `Window` |
| 6 | Works | | |

Measured: window 1404x1872, 227 dpi, frames rendered on demand. Input arrives only as `TouchBegin/TouchEnd` from one device, `touch_screen` (type TouchScreen, pointer Finger, pressure 1 or 0); no tablet events. Confirmed by the user's test with pen and finger: **Qt cannot tell the pen from a finger** through the `pocketbook2` plugin (no pressure, no tablet events).

User observations: HTTPS test succeeded (TLS and certificate trust work). Strokes appear while drawing but **very slowly** with the QML `Canvas` path, much slower than a raw InkView test app using `DynamicUpdateBW`/`PartialUpdateBW`.

Consequences:
- Calendar and task UI: Qt/QML is suitable (taps, scrolling, text).
- Handwriting: needs a native ink layer (raw input device for pen pressure and palm rejection, InkView fast update modes), not QML `Canvas`. Relevant for any handwritten input in the planner and for the notes app.

The startup recipe for every future app on this device is the one in `device/probe/main.cpp` and the root `Window` in `Main.qml`.
