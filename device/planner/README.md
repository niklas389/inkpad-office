# InkPad planner (device app)

Phase 1: read-only calendar from the Proton Calendar share link, with day, week and
month views for the E-Ink screen. Tasks (CalDAV) follow in a later phase.

## Install

1. Copy `inkpad-planner.app` to `applications/` on the device storage.
2. Create `applications/inkpad-planner/config.ini` from `config.ini.example` and set `ics_url`.
3. Start "inkpad-planner" from the app list. The first start downloads the calendar;
   later starts show the saved copy at once and update in the background.

Files on the device (`applications/inkpad-planner/`): `config.ini`, `cache/proton.ics`
(the last downloaded calendar), `planner.log`. The log never contains the link.

## Use

- Day / Week / Month switch the view; ◀ ▶ move by one period; Today jumps back.
- Month: tap a day to open it. Week: tap a day header to open the day.
- Tap an event for details. ⟳ updates now. ✕ closes the app.

## Build and test

```sh
make test   # parser tests on the host (recurrences, EXDATE, overrides, time zones, all-day)
make host   # host build for UI work; screenshots:
PLANNER_DATA_DIR=/tmp/pdata PLANNER_VIEW=week PLANNER_DATE=2026-12-02 \
  PLANNER_SCREENSHOT=/tmp/week.png QT_QPA_PLATFORM=offscreen ./build/host/inkpad-planner
make QT_HOST=... DEVICE_ROOT=...   # device binary, build/device/inkpad-planner.app
```

The device build follows the start-up recipe in `docs/phase0.md`. Two device-specific
build details: libical on the device uses a 32-bit `time_t` (`-U_TIME_BITS`), and the
device Qt cannot read zstd-compressed resources (`rcc --compress-algo zlib`).
