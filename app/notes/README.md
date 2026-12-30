# InkPad Notes (Qt app, test build)

Handwritten notebooks on the InkPad One, built on `core/` (inkcore) and the device's own Qt 6.10.

## Install

Copy `inkpad-notes.app` into `applications/` on the device storage and start "inkpad-notes" from the Apps list.
Notebooks are stored in `Notes/` on the device storage (one folder per notebook); PDF exports go to `Notes/Export/`.
Log: `inkpad-office/notes.log`.

## How it works

- Interface: Qt Quick, started with the recipe from the calendar probe (pocketbook2 platform, threaded software scene graph, setuid allowed, libinkview linked at start, explicitly sized window).
- Pen data: Qt's pocketbook2 plugin reports the pen as a finger with pressure 0/1, so pressure and pen-vs-finger are read from InkView's touch history (`GetLastTouchSection`, layout verified with inktest v3).
- Live ink: drawn straight to the screen with InkView `FillArea` + `DynamicUpdateBW` (the fast path from inktest), bypassing Qt's repaint; segments are filled as round-capped spans. While writing, nothing else touches the screen; about 0.9 s after the pen last lifted (`INKNOTES_SETTLE_MS`), the changed area is repainted through Qt with inkcore's anti-aliased rendering and the notebook is saved.
- Fast ink is always on (the bottom-bar toggle was removed in v19 at the user's request); `PageCanvas.fastInk` still exists for testing.
- Palm rejection: each Qt touch point is matched to the InkView touch slot at the same screen position (InkView coordinates are screen pixels, verified with inktest), which says pen or finger. Only the pen draws (v5; earlier versions let fingers draw until the first pen stroke, so a palm at app start left marks). A new touch is held back until it is identified: pen touches are replayed and drawn, finger and palm touches are dropped, and a pen that lands while a palm rests on the screen is followed instead of the palm. The self-test covers the two-point tracking (not the InkView part).
- Pen side button: held when the pen touches down, the stroke erases with the eraser last picked in the toolbar (default: Erase area). InkView reports the button as bit 0x20000 of touch word 7 (v6 log); there are no key or hover events for it.
- Erasers work live (Samsung Notes style): while the pen moves, strokes under the circle around the tip disappear, in steps of 30 ms (`INKNOTES_ERASE_MS`). The changed area and the circle are copied from the rendered page straight into the InkView screen buffer (`GetCanvas`, layout checked at start) and refreshed with DynamicUpdateBW; Qt repaints them in grey when the pen rests. `INKNOTES_FAKEFB=<png>` tests this path in the emulator. One gesture is one undo step (inkcore `Editor::begin_group`/`end_group`).
- View: the page image is the view itself (item size), rendered by inkcore at the display scale, so it is sharp at every zoom level and the fast paths copy it 1:1. Zoom 1x to 4x with a two-finger pinch/pan (engages only after clear finger movement and never while the pen draws; a black-and-white preview follows the fingers, the sharp re-render comes when a finger lifts). The fit button returns to the whole page.
- Refresh button: repaints the page and runs InkView `FullUpdate()` to clear ghosting.
- Templates: blank, lined, lined with both margins, dot grid, grid, Cornell, weekly planner (labels from a small built-in stroke font), each with small/medium/large spacing (45/60/80 units).
- Icons: taken at runtime from the device theme (InkView `GetResource`, names from Line.pbt, see `themeicons.cpp`), so they match the stock apps; active = white icon on a black disc like the stock tools. `icons/make-icons.py` writes thin SVG fallbacks (emulator, missing names, fineliner).
- Bottom inset: the PocketBook status bar covers the bottom of the window (136 px on the InkPad One); the UI keeps clear of InkView `PanelHeight()` (136 if it reports 0; `INKNOTES_PANEL` overrides).
- Library folders: any directory under `Notes/` without `notebook.json` is a folder (top-level `Export/` excluded). Folders first, then notebooks; create, rename (notebook = title, folder = directory), move (into any folder, not into itself), delete (folders only when empty). Names come from a QML TextInput that asks the PocketBook keyboard (`Qt.inputMethod.show()`); `INKNOTES_LIBTEST=1` exercises the operations.
- Page overview (tap the page number): thumbnails of all pages (`image://thumb/<page>/<rev>`, rendered on the GUI thread). Tap opens a page; press and hold selects one for move left/right, duplicate, new page after, delete.
- Lasso: Cut, Copy, Paste (on another page the strokes keep their position), Rotate, and a resize handle at the bottom-right corner of the selection (scales about the top-left corner). Links inside the selection move and scale with it, in the same undo step.
- Planner links (lasso, then Link): a calendar day or an open task from the planner's `cache/tasks.json`. A chip next to the strokes opens the planner with `--view day --date D` or `--view tasks --task <id>` (InkView `NewTask`); a finger or pen tap shorter than 0.8 s counts. Links are stored per page in `notebook.json` ("links").
- PDF import (Library, Import PDF): lists PDFs on `/mnt/ext1` (`INKNOTES_PDF_ROOT`), copies the file into a new notebook as `source.pdf`, one page per PDF page (width 1404, height from the PDF). Pages are rendered with Qt PDF (device `libQt6Pdf`) and multiplied under the ink. Export of such notebooks rasterises at 200 dpi.
- Command line (for the launcher): `--open <notebook folder>`, `--new [<library folder>]`. Saving writes `thumb.png` (300 px wide, page last worked on).
- Single instance: a new start (or the launcher) connects to the local socket `inkpad-notes` and sends `quit\n`; the running copy saves and quits, so `--open`/`--new` always apply. Normal quit saves too.
- Remembered settings (`/mnt/ext1/inkpad-office/notes.ini`, `INKNOTES_SETTINGS`): last tool, size per tool, last eraser, and the template last picked, which new notebooks start with.
- House button (top left of the library's top level only, theme icon `home`): saves and quits, so the system shows the home screen. (`state/last_notebook` in notes.ini is reopened at start if set; the button now always clears it.)
- Crash reports: on a fatal signal, `notes.log` gets the fault address, PC, LR and code pointers from the stack as `module+offset` (the binary exports its symbols for this).

## Obsidian vault: FineNotes notebooks, ordinary notes, LiveSync

"Obsidian vault" on the library's top level opens `Vault/` on the device storage (`INKNOTES_VAULT`).

- **FineNotes notebooks** (FineNotes 3 layout, "device pages") open in the normal editor. `finenotes/engine.ts` wraps FineNotes' own model code (v3.2.0, bundled into `finenotes/finenotes.js` by `finenotes/build.sh <FineNotes folder>`), run by QuickJS-ng (`quickjs/`, see its README for why not Qt's engine) on a thread of its own (`fnengine.cpp`). The InkPad is one more FineNotes device: it only ever writes `<page>.<device>.md` and `_meta.<device>.md`; FineNotes merges them. The device id is in `inkpad-office/finenotes.ini`, never in the vault.
- What the app cannot edit (pictures, text boxes, sticky notes, tables, graphs, equations, tape, PDF pages) is drawn under the ink and left as it is (`vaultnotebook.cpp`). Graphs and equations show as labelled boxes. Notebooks in an older format, newer than this FineNotes, still syncing, or set read-only open view only, with the reason in the tool bar.
- Other devices' changes are looked for every 4 s while the pen rests. If the notebook took more than 1.5 s to read, a message asks for a tap on refresh instead. A reload empties the undo history.
- **Ordinary notes** are shown page by page, view only (`markdownview.cpp`): links, pictures from the vault, tables, callouts, highlights. Math stays as text; web links do nothing.
- **Links in FineNotes notebooks** follow a finger's tap (the pen only on view-only pages, where it cannot write): linked ink, links in text boxes, links in PDF pages. `#page=3`, `#Page 3`, links to a spot and named regions lead to their page (`pageOf` in `finenotes/engine.ts`); "Back" returns. A tap within 1.5 s of the pen counts as the hand. Links cannot be made here.
- **LiveSync**: `livesync/livesync.sh` runs Self-hosted LiveSync's command line client (Node, armhf) only while the app is in use and Wi-Fi is connected: in front (`IsTaskActive`), not locked, touched within 2 minutes. Any open connection would keep Wi-Fi on, and Wi-Fi keeps the InkPad awake. The app writes its wish to `want` (`run`, `send`, `stop`). `send` follows when something was written and not yet surely sent (file `unsent`): the client keeps running until it has been connected for 12 s, 45 s at most, then the script ends as well. Anything not sent is found by the client's scan at its next start. A first copy goes on without touches or when locked, but stops when another app is in front, and then starts over. The app never switches Wi-Fi on by itself; the sync page and vault notebooks have a button for it. If the system says "not in front" or "locked" while the app is being touched, only the time since the last touch counts from then on. If there are more files than the system can watch, the client looks every 10 s instead (file `polling`). It lives in `applications/inkpad-livesync/` (script, `node`, `client/dist`, `client/node_modules`). State, settings and log: `inkpad-office/livesync/`. Set-up reads `inkpad-office/livesync-setup.txt` (setup URI, passphrase) once and deletes it; the first copy only goes into an empty vault folder.
- Tests: `INKNOTES_FAKEUSE=<file>` with the words `front`, `locked`, `online` stands in for the system, `INKNOTES_SYNC_IDLE_S` shortens the 2 minutes; `INKNOTES_VAULTTEST=<notebook>` with `INKNOTES_STEPS=draw,erase,...` edits a notebook as a person would; `INKNOTES_TOUR=<prefix>` takes screenshots of the vault's screens and, if a setup file is there, sets LiveSync up.

Licence: `finenotes/` contains FineNotes code (GPL-3.0-or-later), so the app as a whole may only be passed on under the GPL.

## Build

```sh
aqt install-qt linux desktop 6.10.3 linux_gcc_64 -O ~/qt     # headers, moc, rcc
make -C app/notes QT_HOST=~/qt/6.10.3/gcc_64 DEVICE_ROOT=<extracted rootfs>
```

## Checked in emulation (qemu-arm, device libraries, offscreen platform, 1404x1872)

Starts, lists notebooks, opens one, renders the page (~220 ms for a full page under emulation), and a scripted self-test (`INKNOTES_SELFTEST=1`) draws with two tools, erases an area, lasso-selects and moves strokes, and saves. `INKNOTES_FEATTEST=<prefix>` checks the v14 features (resize, links, cut/paste across pages, page operations, PDF export, import and annotation) and saves screenshots. The InkView paths (live ink, pen data) only run on the device.
