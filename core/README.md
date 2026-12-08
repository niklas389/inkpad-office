# inkcore

Toolkit-independent notebook engine for the InkPad notes app (C++17, no dependencies).
The Qt app (and the InkView test app) use it; it also builds and tests on a PC.

## Features

| reMarkable feature | inkcore | Notes |
| --- | --- | --- |
| Notebooks, pages, add/delete/move/duplicate page | yes | `Editor` |
| Layers (add, delete, rename, reorder, hide) | yes | |
| Pen styles | ballpoint, fineliner, marker, highlighter, pencil, calligraphy | pressure changes width (and darkness for pencil); calligraphy uses a 45 degree nib |
| Greys | any grey 0..255 per stroke | the screen shows 16 levels |
| Eraser: whole stroke | yes | `erase_strokes` |
| Eraser: area (cuts strokes) | yes | `erase_area`, cuts at 2-unit precision |
| Lasso select, move, resize, rotate, delete | yes | `select_lasso`, `transform_selection` |
| Copy and paste (also between pages) | yes | |
| Undo / redo | yes | 200 steps; page edits share unchanged strokes, so steps are cheap |
| Templates | blank, lined, grid, dots, Cornell | spacing per page |
| Export | PDF (vector, whole notebook), SVG and PNG (per page) | PDF opens in any reader; highlighter uses multiply blending |
| Stored pen data | x, y, pressure, tilt x/y, time per sample | enough for a later Samsung Notes (`.sdocx`) writer |
| Annotating PDFs / EPUBs | no | needs a PDF renderer; planned in the Qt app (Qt PDF is on the device) |
| Typed text, handwriting to text, search | no | MyScript on the device is licensed to PocketBook; an open recogniser would be a separate project |
| Folders, tags, thumbnails view | no | app layer |

## Storage format

One folder per notebook: `notebook.json` (title, page order, templates, layers) and
`pages/<page-id>.ink` (binary strokes, little endian, see `src/storage.cpp`).
One file per page keeps Syncthing conflicts local to a page. Writes are atomic.

## Build and test

```sh
cmake -S core -B build && cmake --build build -j && build/inkcore-tests
build/inkcore-export --demo /tmp/demo          # writes a 4-page demo notebook
build/inkcore-export /tmp/demo demo.pdf        # vector PDF
build/inkcore-export /tmp/demo page1.png 1     # screen-resolution PNG
```

Cross build for the device: add `-DCMAKE_CXX_COMPILER=arm-linux-gnueabihf-g++`.
Checked: 76 checks pass on x86-64 (also under AddressSanitizer and UBSan) and on armhf under qemu.
