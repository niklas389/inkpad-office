# Obsidian on the InkPad One (feasibility test)

Runs the unmodified official Obsidian arm64 build on the InkPad One and tests
whether handwriting (FineNotes) can feel immediate.

## How it works

```
 InkPad system (32-bit)                 arm64 environment (chroot, 64-bit)
 ┌───────────────────────┐  shared     ┌────────────────────────────────────┐
 │ obsidian.app (bridge) │  screen     │ Xvfb: virtual screen               │
 │  copies changed areas │◄─ file ─────│ Obsidian (official AppImage)       │
 │  to E-Ink, draws live │             │   + your plugins                   │
 │  pen strokes itself   │◄─ socket ──►│ agent.py: changed areas, input     │
 └───────────────────────┘             └────────────────────────────────────┘
```

- `env/` – `env.sh` (run as root on the device) mounts `system.sqfs` (Debian
  trixie arm64, read-only) and `home.img` (ext4, holds Obsidian, its profile and
  the vault), then starts Xvfb, the agent and Obsidian as uid 101.
  The kernel is 64-bit with 4K pages; it has no user namespaces, so the chroot
  and the loop mounts need root. `/mnt/ext1` is FAT and cannot hold Obsidian's
  profile (no symbolic links), which is why there is a home image.
- `agent/agent.py` – inside the environment. Reports changed screen areas
  (XDamage) and injects pen, touch and text through Obsidian's DevTools port on
  127.0.0.1 (`Input.dispatchMouseEvent` with `pointerType: "pen"` and pressure).
  It asks FineNotes' extension API (`app.plugins.plugins.finenotes.api`) where
  the pages are and which pen is selected. Obsidian's files are not modified.
- `bridge/` – `obsidian.app`, an InkView app. While the pen writes on a
  FineNotes page it draws the stroke straight to the screen (`DynamicUpdateBW`,
  as InkPad Notes does) and holds back Obsidian's slower picture until the pen
  has rested (`ink_hold_ms`). Then Obsidian's picture replaces the live ink.

## Install (test)

1. Unzip the package into `applications/` on the device storage, so that
   `applications/obsidian/env.sh` exists, and move `obsidian.app` up into
   `applications/`.
2. As root on the device: `sh /mnt/ext1/applications/obsidian/env.sh start`
   (first start creates `home.img`, 2 GB, and unpacks Obsidian: a few minutes).
3. Open **Obsidian** from the Apps list.
4. Before connecting USB storage or when done: `sh .../env.sh stop`.

`env.conf` holds start settings (UI scale, dialog scale). `env.sh status` lists processes with their memory and copies the logs to
`applications/obsidian/logs/`. The bridge logs to
`inkpad-office/obsidian-bridge.log`. Settings: `bridge.ini.example`.

## Direct version (fewer layers)

`obsidian-direct.app` is the same InkView app with a small display server
(Wayland compositor, `bridge/wlc.c`) built in. Obsidian connects to it directly:

```
first version:   InkView app <-> agent <-> X server (Xvfb) / DevTools <-> Obsidian
direct version:  InkView app (display server) <-> Obsidian
```

* Obsidian draws into shared memory that the app reads; no virtual X screen.
* Pen (with pressure, tablet protocol), fingers (multi-touch) and keys go from
  the app straight to Obsidian as real input devices. Dialogs, dropdown lists
  and second windows need no special handling.
* The agent only remains for two read-only things: where the FineNotes pages
  are (for live ink) and when a stroke was saved. Without it everything else
  still works.
* Obsidian starts when the app opens and is asked to close when the app exits;
  the home gesture leaves both running.

Start with `sh env.sh stop; sh env.sh start direct` (or `OBS_MODE=direct` in
`env.conf`) and open "obsidian-direct" from the Apps list. Needs
`lib/libwayland-server.so.0` (32-bit ARM, from Debian, MIT licence; fetched by
`bridge/get-wayland.sh`) and `session-direct.sh` in the storage folder.

Host test: `make -C bridge sim-direct` (fake InkView) or `make -C bridge wltest`
(display server alone), then start Obsidian with `--ozone-platform=wayland
--disable-gpu` and `WAYLAND_DISPLAY` set to the socket.

## Updating Obsidian

Obsidian's own updater (new `obsidian-x.y.z.asar` in its profile) works as on
any Linux PC. For an installer update, put the new
`Obsidian-x.y.z-arm64.AppImage` into the folder and run `env.sh install`.

## Tests without the device

- `make -C bridge sim` builds the bridge against a fake InkView (`ivstub.c`)
  with scripted pen input; refresh calls go to stderr, the screen to PGM files.
- The agent and the bridge were run against Obsidian 1.15.1 (x86-64) with
  FineNotes 3.2.0 on Xvfb. The arm64 environment was started under qemu-user up
  to Obsidian's main process (qemu cannot run Chromium's child processes).
