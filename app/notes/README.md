# InkPad Notes (Qt app, first test build)

Handwritten notebooks on the InkPad One, built on `core/` (inkcore) and the device's own Qt 6.10.

## Install

Copy `inkpad-notes.app` into `applications/` on the device storage and start "inkpad-notes" from the Apps list.
Notebooks are stored in `Notes/` on the device storage (one folder per notebook); PDF exports go to `Notes/Export/`.
Log: `inkpad-office/notes.log`.

## How it works

- Interface: Qt Quick, started with the recipe from the calendar probe (pocketbook2 platform, threaded software scene graph, setuid allowed, libinkview linked at start, explicitly sized window).
- Pen data: Qt's pocketbook2 plugin reports the pen as a finger with pressure 0/1, so pressure and pen-vs-finger are read from InkView's touch history (`GetLastTouchSection`, layout verified with inktest v3).
- Live ink: drawn straight to the screen with InkView `FillArea` + `DynamicUpdateBW` (the fast path from inktest), bypassing Qt's repaint. When the pen lifts, the stroke is saved and the page area is re-rendered in grey by inkcore and shown through Qt.
- "Fast ink: off" in the bottom bar disables the InkView path (fallback if it misbehaves); then ink appears only after lifting the pen.
- Palm rejection: after the first pen stroke, finger touches on the page are ignored.

## Build

```sh
aqt install-qt linux desktop 6.10.3 linux_gcc_64 -O ~/qt     # headers, moc, rcc
make -C app/notes QT_HOST=~/qt/6.10.3/gcc_64 DEVICE_ROOT=<extracted rootfs>
```

## Checked in emulation (qemu-arm, device libraries, offscreen platform, 1404x1872)

Starts, lists notebooks, opens one, renders the page (~220 ms for a full page under emulation), and a scripted self-test (`INKNOTES_SELFTEST=1`) draws with two tools, erases an area, lasso-selects and moves strokes, and saves. The InkView paths (live ink, pen data) only run on the device.
