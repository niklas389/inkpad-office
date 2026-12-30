#include "inkbridge.h"

#include <QFile>
#include <QGuiApplication>
#include <QtDebug>
#include <QVector>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <vector>
#include <cstdlib>

extern "C" {
void FillArea(int x, int y, int w, int h, int color);
void DynamicUpdateBW(int x, int y, int w, int h);
void FullUpdate(void);
int PanelHeight(void);
int NewTask(const char *path, char *const args[], const char *appname, const char *name, void *icon, unsigned int flags);
void *GetLastTouchSection(unsigned int index);
unsigned int GetTouchContainerLength(unsigned int index);
int ScreenWidth(void);
struct icanvas_s { int width, height, scanline, depth, clipx1, clipx2, clipy1, clipy2; unsigned char *addr; };
struct icanvas_s *GetCanvas(void);
int ScreenHeight(void);
int IsTaskActive(void);
int get_keylock(void);
int QueryNetwork(void);
int NetConnectAsync(const char *name);
}

namespace inkbridge {

static int g_x0 = 1 << 30, g_y0 = 1 << 30, g_x1 = -1, g_y1 = -1;

bool available() {
    static int cached = -1;
    if (cached < 0) cached = QGuiApplication::platformName().startsWith(QLatin1String("pocketbook")) ? 1 : 0;
    return cached == 1;
}

static PenInfo fromWords(const int *w, int slot) {
    PenInfo p;
    if (!w || !w[0]) return p;
    p.valid = true;
    p.x = w[1];
    p.y = w[2];
    p.pressure = std::clamp(w[3] / 4095.0f, 0.0f, 1.0f);
    p.raw_tilt_x = w[4];
    p.raw_tilt_y = w[5];
    p.devtype = w[6];
    p.flags = w[7];
    p.w9 = w[9];
    p.w10 = w[10];
    p.w11 = w[11];
    p.slot = slot;
    return p;
}

PenInfo pen() {
    if (!available()) return PenInfo();
    return fromWords(static_cast<const int *>(GetLastTouchSection(0)), 0);
}

PenInfo penAt(float sx, float sy, float maxDist) {
    PenInfo best;
    if (!available()) return best;
    float bestD = maxDist * maxDist;
    for (int slot = 0; slot < 5; slot++) {
        // check the length first: GetLastTouchSection logs "NO TOUCH INFO" for empty slots
        if (GetTouchContainerLength(slot) == 0) continue;
        PenInfo p = fromWords(static_cast<const int *>(GetLastTouchSection(slot)), slot);
        if (!p.valid) continue;
        float dx = p.x - sx, dy = p.y - sy, d = dx * dx + dy * dy;
        if (d <= bestD) {
            bestD = d;
            best = p;
        }
    }
    return best;
}

static void fill(int x, int y, int w, int h, int color) {
    static const int sw = ScreenWidth(), sh = ScreenHeight();
    int x0 = std::max(0, x), y0 = std::max(0, y), x1 = std::min(sw, x + w), y1 = std::min(sh, y + h);
    if (x1 > x0 && y1 > y0) FillArea(x0, y0, x1 - x0, y1 - y0, color);
}

static void grow(int x, int y, int w, int h) {
    g_x0 = std::min(g_x0, x); g_y0 = std::min(g_y0, y);
    g_x1 = std::max(g_x1, x + w); g_y1 = std::max(g_y1, y + h);
}

void draw_segment(int x0, int y0, int x1, int y1, int width) {
    if (!available()) return;
    // Round-capped segment, filled row by row: one FillArea per pixel row
    // instead of square stamps, so live ink has round ends and even edges.
    const float r = std::max(0.75f, width * 0.5f), r2 = r * r;
    const float dx = float(x1 - x0), dy = float(y1 - y0), len2 = dx * dx + dy * dy;
    const int pad = (int)std::ceil(r);
    const int bx0 = std::min(x0, x1) - pad, bx1 = std::max(x0, x1) + pad;
    const int by0 = std::min(y0, y1) - pad, by1 = std::max(y0, y1) + pad;
    for (int y = by0; y <= by1; y++) {
        int run = -1;
        for (int x = bx0; x <= bx1 + 1; x++) {
            bool in = false;
            if (x <= bx1) {
                float px = float(x - x0), py = float(y - y0);
                float t = len2 > 0 ? std::clamp((px * dx + py * dy) / len2, 0.0f, 1.0f) : 0.0f;
                float ex = px - t * dx, ey = py - t * dy;
                in = ex * ex + ey * ey <= r2;
            }
            if (in && run < 0) run = x;
            if (!in && run >= 0) {
                fill(run, y, x - run, 1, 0x000000);
                run = -1;
            }
        }
    }
    grow(bx0, by0, bx1 - bx0 + 1, by1 - by0 + 1);
}

void draw_white_box(int x, int y, int w, int h) {
    if (!available()) return;
    fill(x, y, w, h, 0xffffff);
    grow(x, y, w, h);
}

const Framebuffer *framebuffer() {
    static int state = -1;
    static Framebuffer fb;
    if (state < 0) {
        state = 0;
        if (!available() && qEnvironmentVariableIsSet("INKNOTES_FAKEFB")) {
            // emulator test of the fast paths: a plain buffer stands in for the screen
            static std::vector<unsigned char> buf(1404 * 1872, 128);
            fb = Framebuffer{buf.data(), 1404, 1872, 1404};
            state = 1;
        } else if (available()) {
            const icanvas_s *c = GetCanvas();
            // layout from SDK 6.x; checked against the panel before use
            if (c && c->addr && c->depth == 8 && c->width == ScreenWidth() && c->height == ScreenHeight() &&
                c->scanline >= c->width && c->scanline < 4 * c->width) {
                fb = Framebuffer{c->addr, c->width, c->height, c->scanline};
                state = 1;
            }
            qInfo("inkbridge: canvas %s (%dx%d depth %d scanline %d)", state ? "usable" : "NOT usable",
                  c ? c->width : -1, c ? c->height : -1, c ? c->depth : -1, c ? c->scanline : -1);
        }
    }
    return state == 1 ? &fb : nullptr;
}

void mark(int x, int y, int w, int h) { grow(x, y, w, h); }

void start_app(const QString &path, const QStringList &args, const QString &title) {
    qInfo() << "start app" << path << args;
    if (!available()) return;
    // as the launcher does: argv[0] = path, then the arguments
    QList<QByteArray> store{path.toLocal8Bit()};
    for (const QString &a : args) store << a.toLocal8Bit();
    QVector<char *> argv;
    for (QByteArray &b : store) argv << b.data();
    argv << nullptr;
    const QByteArray appname = path.section('/', -1).toLocal8Bit(), name = title.toLocal8Bit();
    int rc = NewTask(store[0].constData(), argv.data(), appname.constData(), name.constData(), nullptr, 0);
    qInfo() << "NewTask ->" << rc;
}

int panel_height() {
    if (qEnvironmentVariableIsSet("INKNOTES_PANEL")) return qEnvironmentVariableIntValue("INKNOTES_PANEL");
    if (!available()) return 0;
    int h = PanelHeight();
    // the PocketBook status bar covers the bottom of every app window; the
    // launcher measured 136 px on the InkPad One
    int used = h > 0 && h < 400 ? h : 136;
    qInfo("inkbridge: PanelHeight() = %d, bottom inset %d", h, used);
    return used;
}

Use use() {
    Use u;
    if (available()) {
        u.front = IsTaskActive() != 0;
        u.locked = get_keylock() != 0;
        u.online = (QueryNetwork() & 0xf00) != 0;  // NET_CONNECTED
        if (!u.online) {  // the kernel knows too: is there a way out?
            QFile f(QStringLiteral("/proc/net/route"));
            const QList<QByteArray> lines = f.open(QIODevice::ReadOnly) ? f.readAll().split('\n') : QList<QByteArray>();
            for (qsizetype i = 1; i < lines.size(); i++) u.online |= lines[i].split('\t').value(1) == "00000000";
        }
    } else if (qEnvironmentVariableIsSet("INKNOTES_FAKEUSE")) {
        // tests: a file with any of the words "front", "locked", "online"
        QFile f(qEnvironmentVariable("INKNOTES_FAKEUSE"));
        const QByteArray w = f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        u = {w.contains("front"), w.contains("locked"), w.contains("online")};
    }
    return u;
}

void connect_wifi() {
    if (available()) qInfo() << "Wi-Fi asked for:" << NetConnectAsync(nullptr);  // on a thread of its own
}

void full_update() {
    if (!available()) return;
    g_x0 = g_y0 = 1 << 30;
    g_x1 = g_y1 = -1;
    FullUpdate();
}

void flush() {
    if (!available() || g_x1 < g_x0) return;
    static const int sw = ScreenWidth(), sh = ScreenHeight();
    // clip to the panel: InkView does not check update rectangles
    int x0 = std::max(0, g_x0), y0 = std::max(0, g_y0);
    int x1 = std::min(sw, g_x1), y1 = std::min(sh, g_y1);
    g_x0 = g_y0 = 1 << 30;
    g_x1 = g_y1 = -1;
    if (x1 <= x0 || y1 <= y0) return;
    DynamicUpdateBW(x0, y0, x1 - x0, y1 - y0);
}

}  // namespace inkbridge
