# InkPad One device code

## Build

Requirements: Linux, `gcc-arm-linux-gnueabihf` (Debian/Ubuntu package), `e2fsprogs` (for `debugfs`), `p7zip-full`.

```sh
# 1. link-time sysroot from your rootfs dump (copies /usr/lib only, not committed)
device/sysroot/make-sysroot.sh /path/to/rootfs_a.7z.001
# 2. build
make -C device/inktest
```

The app is linked against the device's `libinkview.so`. Our own code uses the toolchain's glibc (2.39), which the device's glibc 2.41 runs. Checked: under `qemu-arm` with the dump as root, every symbol resolves and InkView starts (it then stops, because there is no PocketBook hardware).

## inktest.app (Phase 0)

Install: connect the InkPad over USB and copy `device/inktest/inktest.app` into the `applications` folder of the device storage (`/mnt/ext1/applications/`). Start it from the Apps list.

Screen:
- **Mode** (tap to cycle): the InkView call used for live ink.
  `DynamicUpdateBW` is what the stock notes app uses; the others are `DynamicUpdateA2`, `PartialUpdateBW`, `DynamicUpdate`, `PartialUpdate`.
- **Width**: maximum stroke width; actual width follows pen pressure.
- **Clear**, **Exit**.

Draw below the bar with the pen. 0.6 s after the pen lifts, the stroke area is redrawn in normal quality to remove ghosting.
Finger touches on the canvas are ignored once a pen has been seen (palm rejection test).

Log: `/mnt/ext1/inkpad-office/inktest.log` (visible over USB as `inkpad-office/inktest.log`). It records:
- the user and groups the app runs as, and the permissions of `/dev/input/*` (v1 found no readable input device: apps most likely run as user `reader`, uid 101, which is not in group `input`);
- all input devices it can open, the pen device and its pressure/tilt ranges and buttons;
- InkView's own touch data (pressure and device type: 1 = finger, 2 = pen), with raw values for the first points of each stroke, to confirm the data layout. This is the path the PocketBook Qt plugin uses (`GetTouchSection`), so it should work without access to `/dev/input`;
- per pen stroke: duration, reports per second, pressure and tilt range, pen or eraser;
- per drawn stroke: how long the refresh call took (average, max) for the selected mode;
- ignored finger touches.

What to report back:
1. The log file after a few strokes in each mode, including the side button and eraser.
2. Which mode feels fastest and cleanest compared with the stock notes app.
3. Optional: a slow-motion phone video (240 fps) of a fast stroke in the two best modes, to measure pen-to-ink latency.

Results so far (2026-12-05):
- v1/v2: apps run as uid 101 (`reader`), `/dev/input/event*` are `root:input 0660`, so direct access fails with Permission denied (verified).
- v2: InkView's touch data carries pen pressure (0 to about 3400 seen, likely 12-bit) and device type, but firmware 6.11 has two extra fields compared with the SDK 6.5 struct; v3 reads it as raw words (see `ivmin.h`).
- v3 (confirmed on device): word 6 is the device type (2 = pen, 1 = finger; finger strokes were rejected after the first pen stroke), pressure reaches about 3,300, words 4/5 vary with pen angle (likely tilt, units unknown), word 8 is a millisecond timestamp.
- Fastest live-ink calls: `DynamicUpdateBW` and `PartialUpdateBW` (~0.03 ms per call, user judgement on feel); `DynamicUpdateA2` blocks ~80 ms per call.

Known risks:
- Pen positions come from InkView pointer events; if the pen does not produce them, nothing is drawn but the log still records the pen (then I switch to reading positions from the pen device).
- Signatures in `ivmin.h` are from the public SDK 6.5; the device runs 6.11. The functions used have the same names on the device (checked with `nm`), not the same signatures (not checkable without SDK 6.11 headers).
