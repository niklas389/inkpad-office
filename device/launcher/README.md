# InkPad launcher (milestone 1.3)

Replaces the stock home screen. `monitor.app` starts `system/bin/bookshelf.app` from the device drive instead of the stock home screen (see `docs/home-screen.md`). Plan: `docs/launcher-plan.md`.

M1 content: bottom dock, app grid, "All apps" page, KOReader "continue reading" tile, configuration file. The calendar and task widgets are a placeholder until milestone 3.

## Install

1. Connect USB. Copy the `system` folder from the zip onto the root of the device drive and merge it. This replaces the earlier test file `system/bin/bookshelf.app`. The old `system/bin/home-override.log` can be deleted.
2. Optional: rename `system/config/inkpad-launcher.json.example` to `inkpad-launcher.json` and edit it. Without it, defaults are used.
3. Eject and reboot.

## Undo

- Temporary: create an empty file `system/inkpad-launcher/disable` and reboot. The stock home screen is used until the file is deleted.
- Permanent: delete `system/bin/bookshelf.app`.
- Automatic: if the launcher starts 3 times within 2 minutes without running for 30 s, it hands over to the stock home screen.

## Device test for M1

1. After reboot the new home screen appears.
2. Dock: KOReader starts. Press Home: the launcher comes back and "Continue reading" shows the book you had open.
3. Tap "Continue reading": KOReader should open that book directly.
4. Settings and Library (grid) start; Home returns to the launcher each time.
5. "All apps" lists your apps from `applications/` and the PocketBook apps; tapping one starts it.
6. Leave the launcher open for a few minutes: the clock updates; note any flashing or ghosting.
7. Open the Library, then use the home gesture (swipe up from the bottom) and the Library's home button once each.
8. Send `system/inkpad-launcher/launcher.log`.

If the dock is still covered by the status bar, set `"bottom_inset"` (pixels) in `system/config/inkpad-launcher.json`.

## On the device (M2)

- Menu (⋮, top right): "Show or hide apps" opens All apps with hidden apps struck through; tap an app to hide or show it. Holding an app on the All apps page does the same. The change is written to `hidden` in the config file.
- "Reload configuration" reads the config file again. "Restart launcher" exits; the system starts the launcher again within a few seconds, which also loads a newly copied binary.
- Menu > "Launcher settings" picks the app started at boot (`boot_app` in the config). It starts at boot. If it is not running 10 s later, it is started once more; if that fails too, the launcher shows a notice. An app you close yourself is not restarted.
- Hold an app (home page, dock or All apps) for its menu: set an icon, use the default icon, choose a category, hide or show it.
- Icons: copy PNG or BMP files to `system/inkpad-launcher/icons/` over USB, then pick one in the app menu. `<name>_pressed.png`/`.bmp` (or `-pressed`, `_f`) next to `<name>.png`/`.bmp` is shown while the tile is pressed. Stock apps use the system theme's icons unless you set one. Saved under `icons` in the config.
- All apps has category tabs. Defaults: Reading, Productivity, Media, Games, System; apps in none are under Other. New categories can be typed in the category menu. Saved under `categories` in the config.
- The home page is a grid set by `home` in the config (see `config/inkpad-launcher.json.example`).
- `launcher.log` is recreated within a second if it is deleted.

## Build

```sh
make DEVICE_ROOT=<extracted rootfs> QT_HOST=~/qt/6.10.3/gcc_64        # device binary
make host QT_HOST=~/qt/6.10.3/gcc_64                                  # PC build
make dist DEVICE_ROOT=<extracted rootfs> QT_HOST=~/qt/6.10.3/gcc_64   # zip for the device drive
```

Screenshot on a PC, with a copy of the device folders under `<root>`:

```sh
LAUNCHER_ROOT=<root> QT_QPA_PLATFORM=offscreen LAUNCHER_SCREENSHOT=home.png ./build/host/inkpad-launcher
```
