// Bridge to PocketBook's InkView library for what Qt's pocketbook2 plugin does
// not provide: pen pressure / pen-vs-finger, and fast black-and-white ink
// updates (DynamicUpdateBW) that bypass Qt's slower repaint path.
#pragma once
#include <QString>
#include <QStringList>

struct PenInfo {
    bool valid = false;
    float pressure = 1;  // 0..1
    int devtype = 0;     // 1 finger, 2 pen (firmware 6.11, verified with inktest v3)
    int raw_tilt_x = 0, raw_tilt_y = 0;
    int x = 0, y = 0;    // screen pixels
    int slot = -1;       // InkView touch slot
    int flags = 0;       // raw word 7 (65537 seen for pen); probing for the side button
    int w9 = 0, w10 = 0, w11 = 0;  // raw words after the timestamp, unknown
};

namespace inkbridge {
bool available();                   // true on the device (pocketbook2 platform)
PenInfo pen();                      // latest sample of touch slot 0
// Latest sample of the InkView touch slot closest to a screen position
// (several fingers/palm/pen can be down at once, each in its own slot).
// Invalid if no active slot is within maxDist pixels.
PenInfo penAt(float sx, float sy, float maxDist = 60);
// Draw a black segment straight to the screen and refresh it with DynamicUpdateBW.
// Coordinates are screen pixels. No-op when not available().
void draw_segment(int x0, int y0, int x1, int y1, int width);
void draw_white_box(int x, int y, int w, int h);  // erase feedback
void flush();
void full_update();
// Whether the app is in use, from what InkView shares between all apps.
struct Use { bool front = true, locked = false, online = true; };
Use use();
void connect_wifi();  // as if chosen in the system's menu; returns at once
int panel_height();
void start_app(const QString &path, const QStringList &args, const QString &title);  // InkView NewTask                 // PocketBook status bar height at the bottom (0 off-device)                 // full refresh of the panel (clears ghosting)
// Direct access to the InkView screen buffer (8-bit grey), for fast updates
// of rendered content. Returns nullptr if the canvas does not look as expected.
struct Framebuffer { unsigned char *addr; int width, height, stride; };
const Framebuffer *framebuffer();
void mark(int x, int y, int w, int h);  // include an area in the next flush()                       // DynamicUpdateBW of the area drawn since last flush
}
