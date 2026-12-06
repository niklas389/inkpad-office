// Bridge to PocketBook's InkView library for what Qt's pocketbook2 plugin does
// not provide: pen pressure / pen-vs-finger, and fast black-and-white ink
// updates (DynamicUpdateBW) that bypass Qt's slower repaint path.
#pragma once

struct PenInfo {
    bool valid = false;
    float pressure = 1;  // 0..1
    int devtype = 0;     // 1 finger, 2 pen (firmware 6.11, verified with inktest v3)
    int raw_tilt_x = 0, raw_tilt_y = 0;
};

namespace inkbridge {
bool available();                   // true on the device (pocketbook2 platform)
PenInfo pen();                      // latest touch sample from InkView
// Draw a black segment straight to the screen and refresh it with DynamicUpdateBW.
// Coordinates are screen pixels. No-op when not available().
void draw_segment(int x0, int y0, int x1, int y1, int width);
void draw_white_box(int x, int y, int w, int h);  // erase feedback
void flush();                       // DynamicUpdateBW of the area drawn since last flush
}
