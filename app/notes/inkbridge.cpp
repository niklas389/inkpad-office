#include "inkbridge.h"

#include <QGuiApplication>
#include <algorithm>
#include <cstdlib>

extern "C" {
void FillArea(int x, int y, int w, int h, int color);
void DynamicUpdateBW(int x, int y, int w, int h);
void *GetLastTouchSection(unsigned int index);
}

namespace inkbridge {

static int g_x0 = 1 << 30, g_y0 = 1 << 30, g_x1 = -1, g_y1 = -1;

bool available() {
    static int cached = -1;
    if (cached < 0) cached = QGuiApplication::platformName().startsWith(QLatin1String("pocketbook")) ? 1 : 0;
    return cached == 1;
}

PenInfo pen() {
    PenInfo p;
    if (!available()) return p;
    const int *w = static_cast<const int *>(GetLastTouchSection(0));
    if (!w || !w[0]) return p;
    p.valid = true;
    p.pressure = std::clamp(w[3] / 4095.0f, 0.0f, 1.0f);
    p.raw_tilt_x = w[4];
    p.raw_tilt_y = w[5];
    p.devtype = w[6];
    return p;
}

static void grow(int x, int y, int w, int h) {
    g_x0 = std::min(g_x0, x); g_y0 = std::min(g_y0, y);
    g_x1 = std::max(g_x1, x + w); g_y1 = std::max(g_y1, y + h);
}

void draw_segment(int x0, int y0, int x1, int y1, int width) {
    if (!available()) return;
    width = std::max(1, width);
    int n = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
    int step = width > 2 ? width / 2 : 1;
    for (int i = 0; i <= n; i += step) {
        int x = n ? x0 + (x1 - x0) * i / n : x0;
        int y = n ? y0 + (y1 - y0) * i / n : y0;
        FillArea(x - width / 2, y - width / 2, width, width, 0x000000);
    }
    FillArea(x1 - width / 2, y1 - width / 2, width, width, 0x000000);
    grow(std::min(x0, x1) - width, std::min(y0, y1) - width, std::abs(x1 - x0) + 2 * width + 1,
         std::abs(y1 - y0) + 2 * width + 1);
}

void draw_white_box(int x, int y, int w, int h) {
    if (!available()) return;
    FillArea(x, y, w, h, 0xffffff);
    grow(x, y, w, h);
}

void flush() {
    if (!available() || g_x1 < g_x0) return;
    DynamicUpdateBW(std::max(0, g_x0), std::max(0, g_y0), g_x1 - std::max(0, g_x0), g_y1 - std::max(0, g_y0));
    g_x0 = g_y0 = 1 << 30;
    g_x1 = g_y1 = -1;
}

}  // namespace inkbridge
