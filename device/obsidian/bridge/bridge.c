/*
 * obsidian.app: shows Obsidian on the InkPad One and gives it pen and touch.
 *
 * Obsidian (the unmodified official arm64 build) runs in its own environment
 * and draws into a virtual screen whose pixels are a shared file. An agent
 * next to it (agent/agent.py) reports changed areas and takes input lines
 * over a unix socket. This app
 *   - copies changed areas to the E-Ink screen;
 *   - forwards pen and finger input;
 *   - while the pen writes on a page of the handwriting plugin, draws the
 *     stroke itself, straight to the screen (the same way as InkPad Notes),
 *     and holds back Obsidian's own, slower picture of it until the pen rests.
 *     Pen-to-ink delay therefore does not depend on Obsidian.
 *
 * Log: /mnt/ext1/inkpad-office/obsidian-bridge.log
 * Settings: bridge.ini next to the app (key=value), see cfg_load().
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "iv.h"

#ifdef WAYLAND
#include "wlc.h"
#endif

#define APP_DIR "/mnt/ext1/applications/obsidian"
#define LOG_DIR "/mnt/ext1/inkpad-office"
#define BAR_H 64
#define MAX_RECTS 24
#define MAX_ZONES 64

typedef struct { int x0, y0, x1, y1; } rect; /* x1,y1 exclusive */

/* ---------- settings ---------- */

static struct {
    char run_dir[128];
    char fast_update[20];   /* dynamic | dynamic_bw | a2 | partial | partial_bw */
    char settle_update[20]; /* partial | full | none */
    int fast_interval_ms;   /* at most one fast refresh per interval */
    int settle_ms;          /* quiet time before the quality refresh */
    int big_area_pct;       /* larger changes skip the fast refresh */
    int ink_hold_ms;        /* pen rest before Obsidian's picture replaces live ink */
    int ink_min_width;
    int ink_width_pct;      /* live ink width relative to the plugin's pen width */
    int palm_ms;            /* ignore fingers this long after the pen */
    int poll_ms;
    int live_ink;           /* 0 = always wait for Obsidian (to compare) */
    int log_points;
    int log_touch;          /* log every touch down and up with its slot and device */
    int touch_history;      /* read all pen records since the last look, not only the newest */
    int scale_pct;          /* direct mode: size of Obsidian's interface, 175 = 1.75 */
    int stuck_ms;           /* a contact without any event this long is released */
} cfg = {
    "/tmp/obs/run", "dynamic", "partial", 120, 450, 30, 700, 2, 100, 300, 20, 1, 0, 1, 0, 175, 5000,
};

static FILE *g_log;

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static void logf_(const char *fmt, ...)
{
    if (!g_log)
        return;
    va_list ap;
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    fprintf(g_log, "%02d:%02d:%02d ", tm.tm_hour, tm.tm_min, tm.tm_sec);
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

static void cfg_load(void)
{
    const char *path = getenv("OBS_BRIDGE_INI");
    FILE *f = fopen(path ? path : APP_DIR "/bridge.ini", "r");
    if (!f)
        return;
    char line[256], k[64], v[160];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || sscanf(line, " %63[^= ] = %159[^\r\n]", k, v) != 2)
            continue;
#define S(name) if (!strcmp(k, #name)) snprintf(cfg.name, sizeof cfg.name, "%s", v)
#define I(name) if (!strcmp(k, #name)) cfg.name = atoi(v)
        S(run_dir); S(fast_update); S(settle_update);  /* over-long values are cut */
        I(fast_interval_ms); I(settle_ms); I(big_area_pct); I(ink_hold_ms);
        I(ink_min_width); I(ink_width_pct); I(palm_ms); I(poll_ms); I(live_ink); I(log_points); I(log_touch); I(touch_history); I(scale_pct); I(stuck_ms);
#undef S
#undef I
    }
    fclose(f);
    if (cfg.poll_ms < 5)
        cfg.poll_ms = 5;
}

/* ---------- rectangles ---------- */

static int r_valid(rect r) { return r.x1 > r.x0 && r.y1 > r.y0; }
static rect r_none(void) { rect r = {1 << 30, 1 << 30, -1, -1}; return r; }

static rect r_union(rect a, rect b)
{
    if (!r_valid(a)) return b;
    if (!r_valid(b)) return a;
    rect r = {a.x0 < b.x0 ? a.x0 : b.x0, a.y0 < b.y0 ? a.y0 : b.y0,
              a.x1 > b.x1 ? a.x1 : b.x1, a.y1 > b.y1 ? a.y1 : b.y1};
    return r;
}

static rect r_clip(rect a, rect b)
{
    rect r = {a.x0 > b.x0 ? a.x0 : b.x0, a.y0 > b.y0 ? a.y0 : b.y0,
              a.x1 < b.x1 ? a.x1 : b.x1, a.y1 < b.y1 ? a.y1 : b.y1};
    return r;
}

static int r_has(rect r, int x, int y) { return x >= r.x0 && x < r.x1 && y >= r.y0 && y < r.y1; }

/* ---------- screen ---------- */

static struct {
    unsigned char *addr;
    int w, h, stride;
    int ok;
} g_cv;
static int g_sw, g_sh, g_panel;
static rect g_view; /* where Obsidian shows on the panel */

static void canvas_init(void)
{
    g_sw = ScreenWidth();
    g_sh = ScreenHeight();
    int ph = PanelHeight();
    g_panel = ph > 0 && ph < 400 ? ph : 136;
    icanvas *c = GetCanvas();
    if (c && c->addr && c->depth == 8 && c->width == g_sw && c->height == g_sh &&
        c->scanline >= c->width && c->scanline < 4 * c->width) {
        g_cv.addr = c->addr;
        g_cv.w = c->width;
        g_cv.h = c->height;
        g_cv.stride = c->scanline;
        g_cv.ok = 1;
    }
    logf_("screen %dx%d, PanelHeight %d (using %d), canvas %s (depth %d scanline %d)", g_sw, g_sh, ph,
          g_panel, g_cv.ok ? "usable" : "NOT usable", c ? c->depth : -1, c ? c->scanline : -1);
    g_view.x0 = 0;
    g_view.y0 = BAR_H;
    g_view.x1 = g_sw;
    g_view.y1 = g_sh - g_panel;
}

/* ---------- Obsidian's screen (Xvfb -fbdir file, XWD format) ---------- */

static struct {
    const unsigned char *map;
    size_t len;
    const unsigned char *px;
    int w, h, stride, bpp;
} g_fb;

static uint32_t be32(const unsigned char *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

#ifdef WAYLAND
/* Direct mode: this app is the display server. Obsidian's picture is the
 * compositor's grey screen shadow; nothing is read from a file. */
static int g_wl_ok;
static int fb_open(void)
{
    if (!g_wl_ok || wlc_clients() == 0)
        return 0;
    g_fb.px = wlc_screen();
    g_fb.w = g_view.x1 - g_view.x0;
    g_fb.h = g_view.y1 - g_view.y0;
    g_fb.stride = g_fb.w;
    g_fb.bpp = 8;
    g_fb.map = g_fb.px;
    return 1;
}
#else
static int fb_open(void)
{
    char path[200];
    if (g_fb.map)
        return 1;
    snprintf(path, sizeof path, "%s/Xvfb_screen0", cfg.run_dir);
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return 0;
    struct stat st;
    if (fstat(fd, &st) < 0 || st.st_size < 200) {
        close(fd);
        return 0;
    }
    void *m = mmap(NULL, st.st_size, PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED)
        return 0;
    const unsigned char *p = m;
    uint32_t hs = be32(p), w = be32(p + 16), h = be32(p + 20), bpp = be32(p + 44),
             bpl = be32(p + 48), nc = be32(p + 76);
    size_t off = hs + (size_t)nc * 12;
    if (bpp != 32 || off + (size_t)bpl * h > (size_t)st.st_size) {
        logf_("screen file not usable: %ux%u bpp %u bytes/line %u header %u colors %u size %ld", w, h,
              bpp, bpl, hs, nc, (long)st.st_size);
        munmap(m, st.st_size);
        return 0;
    }
    g_fb.map = p;
    g_fb.len = st.st_size;
    g_fb.px = p + off;
    g_fb.w = w;
    g_fb.h = h;
    g_fb.stride = bpl;
    g_fb.bpp = bpp;
    logf_("Obsidian screen %dx%d mapped", g_fb.w, g_fb.h);
    return 1;
}
#endif

/* copy an area of Obsidian's screen (its coordinates) to the canvas as grey */
static rect blit(rect r)
{
    rect lim = {0, 0, g_fb.w, g_fb.h};
    r = r_clip(r, lim);
    rect vis = {0, 0, g_view.x1 - g_view.x0, g_view.y1 - g_view.y0};
    r = r_clip(r, vis);
    if (!r_valid(r) || !g_cv.ok || !g_fb.map)
        return r_none();
    /* only pixels that really change count: Obsidian often repaints a whole
     * pane for a small change, and E-Ink should refresh as little as possible */
    int cx0 = 1 << 30, cx1 = -1, cy0 = 1 << 30, cy1 = -1;
    for (int y = r.y0; y < r.y1; y++) {
        int bytes = g_fb.bpp / 8;
        const unsigned char *s = g_fb.px + (size_t)y * g_fb.stride + (size_t)r.x0 * bytes;
        unsigned char *d = g_cv.addr + (size_t)(y + g_view.y0) * g_cv.stride + r.x0 + g_view.x0;
        int first = -1, last = -1;
        for (int x = r.x0; x < r.x1; x++, s += bytes, d++) {
            unsigned char v = bytes == 1 ? *s : (unsigned char)((s[2] * 77 + s[1] * 150 + s[0] * 29) >> 8);
            if (*d != v) {
                *d = v;
                if (first < 0) first = x;
                last = x;
            }
        }
        if (first >= 0) {
            if (first < cx0) cx0 = first;
            if (last > cx1) cx1 = last;
            if (y < cy0) cy0 = y;
            cy1 = y;
        }
    }
    if (cx1 < 0)
        return r_none();
    rect out = {cx0 + g_view.x0, cy0 + g_view.y0, cx1 + 1 + g_view.x0, cy1 + 1 + g_view.y0};
    return out;
}

static struct { long n; double sum, max; } g_upd;

static void update(const char *mode, rect r)
{
    rect scr = {0, 0, g_sw, g_sh};
    r = r_clip(r, scr);
    if (!r_valid(r))
        return;
    int x = r.x0, y = r.y0, w = r.x1 - r.x0, h = r.y1 - r.y0;
    double t = now_ms();
    if (!strcmp(mode, "dynamic")) DynamicUpdate(x, y, w, h);
    else if (!strcmp(mode, "dynamic_bw")) DynamicUpdateBW(x, y, w, h);
    else if (!strcmp(mode, "a2")) DynamicUpdateA2(x, y, w, h);
    else if (!strcmp(mode, "partial_bw")) PartialUpdateBW(x, y, w, h);
    else if (!strcmp(mode, "full")) FullUpdate();
    else if (!strcmp(mode, "none")) return;
    else PartialUpdate(x, y, w, h);
    t = now_ms() - t;
    g_upd.n++;
    g_upd.sum += t;
    if (t > g_upd.max) g_upd.max = t;
}

/* ---------- agent connection ---------- */

static int g_sock = -1;
static char g_in[8192];
static int g_in_len;
static double g_last_connect;
static char g_status[96] = "Starting";
static int g_bar_dirty = 1;

static void set_status(const char *s)
{
    if (strcmp(g_status, s)) {
        snprintf(g_status, sizeof g_status, "%s", s);
        g_bar_dirty = 1;
        logf_("status: %s", s);
    }
}

static void agent_close(const char *why)
{
    if (g_sock >= 0) {
        close(g_sock);
        logf_("agent connection closed: %s", why);
    }
    g_sock = -1;
    g_in_len = 0;
}

static void agent_send(const char *fmt, ...)
{
    char buf[1100];
    va_list ap;
    if (g_sock < 0)
        return;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf - 1, fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    if (n > (int)sizeof buf - 2)
        n = sizeof buf - 2;
    buf[n++] = '\n';
    if (send(g_sock, buf, n, MSG_NOSIGNAL) != n)
        agent_close("send failed");
}

static int agent_connect(void)
{
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    snprintf(sa.sun_path, sizeof sa.sun_path, "%s/bridge.sock", cfg.run_dir);
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    if (s < 0)
        return 0;
    if (connect(s, (struct sockaddr *)&sa, sizeof sa) < 0) {
        close(s);
        return 0;
    }
    fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
    g_sock = s;
    logf_("connected to the agent");
    return 1;
}

/* ---------- what the agent told us ---------- */

static rect g_pending[MAX_RECTS];
static int g_npending;
static rect g_zones[MAX_ZONES], g_excl[MAX_ZONES];
static int g_nzones, g_nexcl;
static double g_pen_w = 2.0;
static int g_pen_gray, g_pen_is_pen = 1;
static long g_dmg_lines;

static void pending_add(rect r)
{
    if (!r_valid(r))
        return;
    for (int i = 0; i < g_npending; i++) {
        rect p = g_pending[i];
        if (r.x0 <= p.x1 + 16 && p.x0 <= r.x1 + 16 && r.y0 <= p.y1 + 16 && p.y0 <= r.y1 + 16) {
            g_pending[i] = r_union(p, r);
            return;
        }
    }
    if (g_npending == MAX_RECTS) {
        for (int i = 1; i < g_npending; i++)
            g_pending[0] = r_union(g_pending[0], g_pending[i]);
        g_npending = 1;
    }
    g_pending[g_npending++] = r;
}

static int parse_rects(const char *s, rect *out, int max)
{
    int n = 0, used = 0, count = 0;
    if (sscanf(s, "%d%n", &count, &used) != 1)
        return 0;
    s += used;
    while (n < count && n < max) {
        int x, y, w, h;
        if (sscanf(s, "%d %d %d %d%n", &x, &y, &w, &h, &used) != 4)
            break;
        s += used;
        out[n].x0 = x;
        out[n].y0 = y;
        out[n].x1 = x + w;
        out[n].y1 = y + h;
        n++;
    }
    return n;
}

/* ---------- input to Obsidian ---------- */

#ifdef WAYLAND
static void in_pen(int phase, int vx, int vy, int pressure, int side) { wlc_pen(phase, vx, vy, pressure, side); }
static void in_touch(int phase, int id, int vx, int vy) { wlc_touch(phase, id, vx, vy); }
static void in_key(const char *name)
{
    /* evdev key codes */
    wlc_key(!strcmp(name, "Enter") ? 28 : !strcmp(name, "Backspace") ? 14 : !strcmp(name, "Escape") ? 1 : 15);
}
static void in_close(void) { wlc_close_top(); }
static void in_text(const char *text, const char *escaped)
{
    /* what a US keyboard can type goes in as key presses (works in every
     * window); other text needs the agent, which inserts it into Obsidian */
    int ascii = 1;
    for (const char *p = text; *p; p++)
        if ((unsigned char)*p >= 127 || ((unsigned char)*p < 32 && *p != '\n' && *p != '\r'))
            ascii = 0;
    if (ascii || g_sock < 0)
        wlc_text(text);
    else
        agent_send("I %s", escaped);
}
#else
static void in_pen(int phase, int vx, int vy, int pressure, int side)
{
    agent_send("P %c %d %d %d 0 0 %d", phase, vx, vy, pressure, side);
}
static void in_touch(int phase, int id, int vx, int vy) { agent_send("T %c %d %d %d", phase, id, vx, vy); }
static void in_key(const char *name) { agent_send("K %s", name); }
static void in_close(void) { agent_send("C"); }
static void in_text(const char *text, const char *escaped) { (void)text; agent_send("I %s", escaped); }
#endif

static double g_saved_at;   /* when the plugin reported a stroke as saved and drawn */
static double g_fn_down_at; /* when the plugin reported that it saw the pen go down */
static double g_stroke_at, g_penup_at; /* our last live stroke: start and end */

static void on_line(char *l)
{
    int x, y, w, h;
    switch (l[0]) {
    case 'D':
        if (sscanf(l + 1, "%d %d %d %d", &x, &y, &w, &h) == 4) {
            rect r = {x, y, x + w, y + h};
            pending_add(r);
            g_dmg_lines++;
        }
        break;
    case 'Z':
        g_nzones = parse_rects(l + 1, g_zones, MAX_ZONES);
        break;
    case 'X':
        g_nexcl = parse_rects(l + 1, g_excl, MAX_ZONES);
        break;
    case 'W': {
        double pw;
        int gray;
        char tool[24] = "pen";
        if (sscanf(l + 1, "%lf %d %23s", &pw, &gray, tool) >= 2) {
            g_pen_w = pw;
            g_pen_gray = gray;
            g_pen_is_pen = !strcmp(tool, "pen");
        }
        break;
    }
    case 'H':
        if (sscanf(l + 1, "%d %d", &w, &h) == 2)
            logf_("agent: Obsidian screen %dx%d, view on panel %dx%d", w, h, g_view.x1 - g_view.x0,
                  g_view.y1 - g_view.y0);
        break;
    case 'S':
        set_status(l[1] ? l + 2 : "");
        break;
    case 'E': /* what the handwriting plugin reports about our pen input */
        if (!strncmp(l + 2, "saved", 5))
            g_saved_at = now_ms();
        else if (!strncmp(l + 2, "pen-down", 8))
            g_fn_down_at = now_ms();
        break;
    }
}

static void agent_read(void)
{
    for (;;) {
        ssize_t n = recv(g_sock, g_in + g_in_len, sizeof g_in - 1 - g_in_len, 0);
        if (n < 0) {
            if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
                agent_close(strerror(errno));
            return;
        }
        if (n == 0) {
            agent_close("agent ended");
            set_status("Obsidian environment stopped");
            return;
        }
        g_in_len += (int)n;
        g_in[g_in_len] = 0;
        char *p = g_in, *nl;
        while ((nl = strchr(p, '\n'))) {
            *nl = 0;
            on_line(p);
            p = nl + 1;
        }
        g_in_len = (int)strlen(p);
        memmove(g_in, p, g_in_len + 1);
        if (g_in_len >= (int)sizeof g_in - 2)
            g_in_len = 0; /* over-long line: drop */
    }
}

/* ---------- bar ---------- */

static ifont *g_font;
static const char *const g_btn[] = {"Keyboard", "Enter", "Bksp", "Esc", "Refresh", "Close"};
#define N_BTN 6
#define BTN_W 150

static void draw_bar(int refresh)
{
    FillArea(0, 0, g_sw, BAR_H, WHITE);
    FillArea(0, BAR_H - 2, g_sw, 2, BLACK);
    if (g_font)
        SetFont(g_font, BLACK);
    for (int i = 0; i < N_BTN; i++) {
        DrawRect(i * BTN_W + 6, 8, BTN_W - 12, BAR_H - 18, BLACK);
        DrawString(i * BTN_W + 22, 17, g_btn[i]);
    }
    DrawString(N_BTN * BTN_W + 16, 17, g_status);
    g_bar_dirty = 0;
    if (refresh)
        PartialUpdate(0, 0, g_sw, BAR_H);
}

static char g_kbuf[1024];

static void on_keyboard(char *text)
{
    if (!text || !*text)
        return;
    char out[2100];
    int o = 0;
    for (const char *p = text; *p && o < (int)sizeof out - 3; p++) {
        if (*p == '\n') { out[o++] = '\\'; out[o++] = 'n'; }
        else if (*p == '\\') { out[o++] = '\\'; out[o++] = '\\'; }
        else if (*p != '\r') out[o++] = *p;
    }
    out[o] = 0;
    in_text(text, out);
}

static void show_all(const char *mode)
{
    rect all = {0, 0, g_fb.w, g_fb.h};
    if (fb_open()) {
        all.x1 = g_fb.w;
        all.y1 = g_fb.h;
        blit(all);
        if (g_view.y0 + g_fb.h < g_view.y1)
            FillArea(0, g_view.y0 + g_fb.h, g_sw, g_view.y1 - g_view.y0 - g_fb.h, WHITE);
    } else {
        FillArea(0, BAR_H, g_sw, g_sh - BAR_H, WHITE);
        if (g_font)
            SetFont(g_font, BLACK);
#ifdef WAYLAND
        DrawString(40, BAR_H + 60, "Waiting for Obsidian (it starts when this app opens).");
        DrawString(40, BAR_H + 110, "If nothing appears, start the environment as root:");
#else
        DrawString(40, BAR_H + 60, "Obsidian is not running yet.");
        DrawString(40, BAR_H + 110, "Start the environment as root:");
#endif
        DrawString(40, BAR_H + 160, "sh " APP_DIR "/env.sh start");
    }
    draw_bar(0);
    g_npending = 0;
    rect scr = {0, 0, g_sw, g_sh};
    update(mode, scr);
}

static void on_bar_tap(int x)
{
    int i = x / BTN_W;
    switch (i) {
    case 0:
        g_kbuf[0] = 0;
        OpenKeyboard("Text for Obsidian", g_kbuf, sizeof g_kbuf - 1, 0, on_keyboard);
        break;
    case 1: in_key("Enter"); break;
    case 2: in_key("Backspace"); break;
    case 3: in_key("Escape"); break;
    case 4: show_all("full"); break;
    case 5: in_close(); break; /* closes a dialog or a second window; the home gesture leaves the app */
    }
}

/* ---------- live ink ---------- */

static int g_ink, g_bar_press;
static int g_lx, g_ly;
static rect g_ink_box;          /* live ink not yet replaced by Obsidian's picture */
static double g_ink_hold_until; /* no screen copies before this time */
static double g_last_pen_ms = -1e12;
static int g_seen_pen;
static struct { long pts, strokes; double t0; } g_st;

static void stamp_line(int x0, int y0, int x1, int y1, int w, rect *box)
{
    /* thick line with round ends, written straight into the canvas */
    int r = w / 2, bx0 = (x0 < x1 ? x0 : x1) - r - 1, bx1 = (x0 > x1 ? x0 : x1) + r + 2;
    int by0 = (y0 < y1 ? y0 : y1) - r - 1, by1 = (y0 > y1 ? y0 : y1) + r + 2;
    rect b = {bx0, by0, bx1, by1};
    b = r_clip(b, g_view);
    if (!r_valid(b) || !g_cv.ok)
        return;
    float dx = (float)(x1 - x0), dy = (float)(y1 - y0), len2 = dx * dx + dy * dy;
    float rr = (w * 0.5f) * (w * 0.5f);
    for (int y = b.y0; y < b.y1; y++) {
        unsigned char *row = g_cv.addr + (size_t)y * g_cv.stride;
        for (int x = b.x0; x < b.x1; x++) {
            float px = (float)(x - x0), py = (float)(y - y0);
            float t = len2 > 0 ? (px * dx + py * dy) / len2 : 0;
            if (t < 0) t = 0;
            if (t > 1) t = 1;
            float ex = px - t * dx, ey = py - t * dy;
            if (ex * ex + ey * ey <= rr)
                row[x] = 0;
        }
    }
    *box = r_union(*box, b);
    DynamicUpdateBW(b.x0, b.y0, b.x1 - b.x0, b.y1 - b.y0);
}

static int ink_width(void)
{
    double w = g_pen_is_pen ? g_pen_w * cfg.ink_width_pct / 100.0 : 2.0;
    int iw = (int)(w + 0.5);
    return iw < cfg.ink_min_width ? cfg.ink_min_width : iw;
}

static int in_ink_zone(int vx, int vy)
{
    int hit = 0;
    for (int i = 0; i < g_nzones && !hit; i++)
        hit = r_has(g_zones[i], vx, vy);
    for (int i = 0; i < g_nexcl && hit; i++)
        if (r_has(g_excl[i], vx, vy))
            hit = 0;
    return hit;
}

/*
 * Touch input, as InkView 6.11 really keeps it (device log, 2026-12-22):
 * GetTouchContainerLength(i) / GetLastTouchSection(i) with i = 0..4 are the
 * last five reports of the touch panel, 0 the newest. They are NOT five
 * fingers. A record is raw 32-bit words: [0] active [1] x [2] y [3] pressure
 * [6] device (2 = pen, 1 = finger) [7] flags (0x20000 = pen side button)
 * [8] time in ms. Records stay there after the contact lifted, so only a
 * record with a newer time than the last one used counts.
 *
 * A contact begins and ends with InkView's pointer events. Each event brings
 * up to five new pen points, which keeps fast strokes round. Several records
 * in the newest report (GetTouchSection(0, k)) are taken as several fingers;
 * that part is an assumption until a device log shows it.
 */
#define FRAMES 5
#define MAXC 5
typedef struct { int x, y, pr, flags, ts; } samp_t;

static int g_pen_down;
static int g_last_ts, g_have_ts; /* time of the newest pen record already used */
static int g_floor_ts, g_have_floor; /* records up to this time belong to earlier contacts */
static double g_pen_seen;
static struct { int x, y; } g_fing[MAXC];
static int g_nfing;      /* fingers passed on to Obsidian now */
static int g_fing_block; /* this contact's fingers are ignored (hand, or gesture over) */
static int g_contact;    /* between InkView's pointer down and up */
static int g_contact_used, g_down_x, g_down_y, g_multi_logged;
static long g_hist_pts;

static void pen_point(int phase, int x, int y, int pressure, int flags, double now)
{
    int vx = x - g_view.x0, vy = y - g_view.y0;
    int side = (flags & 0x20000) != 0;
    g_last_pen_ms = now;
    if (phase == 'd') {
        g_seen_pen = 1;
        g_pen_down = 1;
        g_lx = x;
        g_ly = y;
        g_ink = cfg.live_ink && !side && in_ink_zone(vx, vy);
        if (g_ink) {
            g_stroke_at = now;
            g_ink_hold_until = 1e18;
            stamp_line(x, y, x, y, ink_width(), &g_ink_box);
            g_st.strokes++;
        }
        g_st.pts = 1;
        g_st.t0 = now;
        in_pen('d', vx, vy, pressure, side);
    } else if (phase == 'm') {
        if (x == g_lx && y == g_ly)
            return;
        if (g_ink)
            stamp_line(g_lx, g_ly, x, y, ink_width(), &g_ink_box);
        g_st.pts++;
        in_pen('m', vx, vy, pressure, side);
        g_lx = x;
        g_ly = y;
    } else {
        if (g_ink) {
            stamp_line(g_lx, g_ly, x, y, ink_width(), &g_ink_box);
            g_ink_hold_until = now + cfg.ink_hold_ms;
            g_penup_at = now;
        }
        in_pen('u', vx, vy, 0, 0);
        if (cfg.log_points || cfg.log_touch)
            logf_("pen stroke: %ld points in %.0f ms (%.0f/s), live ink %d", g_st.pts, now - g_st.t0,
                  now > g_st.t0 ? g_st.pts * 1000.0 / (now - g_st.t0) : 0.0, g_ink);
        g_ink = 0;
        g_pen_down = 0;
    }
}

static void fingers_up(void)
{
    for (int k = g_nfing - 1; k >= 0; k--)
        in_touch('u', k, g_fing[k].x - g_view.x0, g_fing[k].y - g_view.y0);
    g_nfing = 0;
}

static int newer(int ts, int than) { return (int)((unsigned)ts - (unsigned)than) > 0; }

/* the records of report i: one in the usual case */
static int frame_records(int i, const int *out[MAXC])
{
    unsigned int len = GetTouchContainerLength(i);
    if (len == 0)
        return 0;
    if (len == 1) {
        out[0] = (const int *)GetLastTouchSection(i);
        return out[0] != NULL;
    }
    int n = 0;
    for (unsigned int k = 0; k < len && n < MAXC; k++) {
        const int *w = (const int *)GetTouchSection(i, k);
        if (w)
            out[n++] = w;
    }
    return n;
}

static void read_touch(double now)
{
    samp_t pen[FRAMES * MAXC];
    int np = 0, nf = 0, other_new = 0;
    struct { int x, y; } fing[MAXC];
    for (int i = FRAMES - 1; i >= 0; i--) {
        const int *rec[MAXC];
        int n = frame_records(i, rec);
        if (i == 0 && n > 1 && cfg.log_touch && !g_multi_logged) {
            g_multi_logged = 1;
            for (int k = 0; k < n; k++)
                logf_("newest report has %d records: #%d active=%d %d,%d p=%d dev=%d ts=%d", n, k, rec[k][0],
                      rec[k][1], rec[k][2], rec[k][3], rec[k][6], rec[k][8]);
        }
        for (int k = 0; k < n; k++) {
            const int *w = rec[k];
            if (!w[0])
                continue;
            if (w[6] == 2) {
                if (g_have_ts && !newer(w[8], g_last_ts))
                    continue;
                samp_t sm = {w[1], w[2], w[3], w[7], w[8]};
                int j = np++;
                while (j > 0 && newer(pen[j - 1].ts, sm.ts)) { /* oldest first */
                    pen[j] = pen[j - 1];
                    j--;
                }
                pen[j] = sm;
            } else if (!g_have_floor || newer(w[8], g_floor_ts)) {
                other_new = 1;
                if (i == 0 && nf < MAXC) {
                    fing[nf].x = w[1];
                    fing[nf].y = w[2];
                    nf++;
                }
            }
        }
    }
    if (np) {
        if (g_nfing) { /* the pen arrived: what touched before was the hand */
            fingers_up();
        }
        g_fing_block = 1;
        g_contact_used = 1;
        for (int j = 0; j < np; j++) {
            if (!g_pen_down) {
                if (cfg.log_touch)
                    logf_("pen down at %d,%d p=%d flags=0x%x", pen[j].x, pen[j].y, pen[j].pr, pen[j].flags);
                pen_point('d', pen[j].x, pen[j].y, pen[j].pr, pen[j].flags, now);
            } else {
                pen_point('m', pen[j].x, pen[j].y, pen[j].pr, pen[j].flags, now);
            }
        }
        if (np > 1)
            g_hist_pts += np - 1;
        g_last_ts = pen[np - 1].ts;
        g_have_ts = 1;
        g_pen_seen = now;
        return;
    }
    if (g_pen_down) {
        /* the hand still reports but the pen does not: the pen lifted */
        if (other_new && now - g_pen_seen > 150) {
            if (cfg.log_touch)
                logf_("pen up (no pen reports for %.0f ms)", now - g_pen_seen);
            pen_point('u', g_lx, g_ly, 0, 0, now);
        }
        return;
    }
    if (g_fing_block || nf == 0)
        return; /* no news is not a lift: the pointer-up event ends a contact */
    if (g_nfing == 0) {
        /* a finger right after the pen is the hand settling; outside the view nothing happens */
        if ((g_seen_pen && now - g_last_pen_ms < cfg.palm_ms) || !r_has(g_view, fing[0].x, fing[0].y)) {
            g_fing_block = 1;
            g_contact_used = 1;
            if (cfg.log_touch)
                logf_("finger at %d,%d ignored", fing[0].x, fing[0].y);
            return;
        }
    }
    if (nf < g_nfing) { /* one finger of a gesture lifted: the gesture is over */
        fingers_up();
        g_fing_block = 1;
        return;
    }
    for (int k = 0; k < nf; k++) {
        if (k >= g_nfing) {
            if (cfg.log_touch)
                logf_("finger %d down at %d,%d", k, fing[k].x, fing[k].y);
            in_touch('d', k, fing[k].x - g_view.x0, fing[k].y - g_view.y0);
        } else if (fing[k].x != g_fing[k].x || fing[k].y != g_fing[k].y) {
            in_touch('m', k, fing[k].x - g_view.x0, fing[k].y - g_view.y0);
        }
        g_fing[k].x = fing[k].x;
        g_fing[k].y = fing[k].y;
    }
    g_nfing = nf;
    g_contact_used = 1;
}

static void contact_end(int x, int y, double now)
{
    if (g_pen_down)
        pen_point('u', g_lx, g_ly, 0, 0, now);
    if (g_nfing) {
        if (cfg.log_touch)
            logf_("%d finger(s) up", g_nfing);
        fingers_up();
    } else if (!g_contact_used && g_contact && r_has(g_view, g_down_x, g_down_y) &&
               !(g_seen_pen && now - g_last_pen_ms < cfg.palm_ms)) {
        /* InkView gave no record for this contact (happens on short taps): a finger tap */
        if (cfg.log_touch)
            logf_("tap at %d,%d without touch record", x, y);
        in_touch('d', 0, g_down_x - g_view.x0, g_down_y - g_view.y0);
        in_touch('u', 0, x - g_view.x0, y - g_view.y0);
    }
    /* everything in the reports now is history */
    for (int i = 0; i < FRAMES; i++) {
        const int *rec[MAXC];
        int n = frame_records(i, rec);
        for (int k = 0; k < n; k++) {
            if (!g_have_floor || newer(rec[k][8], g_floor_ts)) {
                g_floor_ts = rec[k][8];
                g_have_floor = 1;
            }
            if (!g_have_ts || newer(rec[k][8], g_last_ts)) {
                g_last_ts = rec[k][8];
                g_have_ts = 1;
            }
        }
    }
    g_fing_block = 0;
    g_contact = 0;
    g_contact_used = 0;
    g_multi_logged = 0;
}

static int any_touch(void) { return g_pen_down || g_nfing > 0; }

static void pointer(int type, int x, int y)
{
    double now = now_ms();
    if (type == EVT_POINTERDOWN)
        g_bar_press = y < BAR_H;
    if (g_bar_press) {
        if (type == EVT_POINTERUP) {
            g_bar_press = 0;
            if (y < BAR_H)
                on_bar_tap(x);
            contact_end(x, y, now);
        }
        return;
    }
    if (type == EVT_POINTERDOWN) {
        g_contact = 1;
        g_contact_used = 0;
        g_down_x = x;
        g_down_y = y;
        if (cfg.log_touch)
            logf_("pointer down at %d,%d (reports: %u %u %u %u %u records)", x, y, GetTouchContainerLength(0),
                  GetTouchContainerLength(1), GetTouchContainerLength(2), GetTouchContainerLength(3),
                  GetTouchContainerLength(4));
    }
    read_touch(now);
    if (type == EVT_POINTERUP)
        contact_end(x, y, now);
}

/* ---------- periodic work ---------- */

static rect g_settle;
static double g_settle_at, g_last_fast, g_last_stat;
static int g_shown;
static int g_front = 1; /* another app is in front: draw nothing */

static void flush_screen(double now)
{
    if (!fb_open())
        return;
    if (g_ink || now < g_ink_hold_until)
        return; /* the pen is writing: live ink stays on top */
    if (r_valid(g_ink_box)) {
        /* the pen rested: Obsidian's picture of the strokes replaces live ink,
         * but not before the plugin says it has drawn the last stroke */
        int seen = g_fn_down_at >= g_stroke_at - 50, saved = g_saved_at >= g_stroke_at;
        if (!saved && now - g_penup_at < 4000)
            return;
        if (!saved) {
            logf_("stroke not confirmed by the plugin after 4 s (pen-down %s)", seen ? "seen" : "NOT seen");
            set_status(seen ? "Stroke not saved by plugin" : "Pen did not reach plugin");
        } else {
            if (!strncmp(g_status, "Stroke not", 10) || !strncmp(g_status, "Pen did", 7))
                set_status("Obsidian connected");
        }
        if (saved && cfg.log_points) {
            logf_("plugin saved the stroke %.0f ms after pen-up", g_saved_at - g_penup_at);
        }
        rect v = {g_ink_box.x0 - g_view.x0, g_ink_box.y0 - g_view.y0, g_ink_box.x1 - g_view.x0,
                  g_ink_box.y1 - g_view.y0};
        pending_add(v);
        for (int i = 0; i < g_npending; i++)
            update(cfg.settle_update, blit(g_pending[i]));
        g_npending = 0;
        g_ink_box = r_none();
        g_last_fast = now;
        return;
    }
    if (g_npending && now - g_last_fast >= cfg.fast_interval_ms) {
        long view_area = (long)(g_view.x1 - g_view.x0) * (g_view.y1 - g_view.y0);
        for (int i = 0; i < g_npending; i++) {
            rect u = blit(g_pending[i]);
            if (!r_valid(u))
                continue;
            long area = (long)(u.x1 - u.x0) * (u.y1 - u.y0);
            if (area * 100 > view_area * cfg.big_area_pct) {
                update(cfg.settle_update, u);
            } else {
                update(cfg.fast_update, u);
                g_settle = r_union(g_settle, u);
                g_settle_at = now + cfg.settle_ms;
            }
        }
        g_npending = 0;
        g_last_fast = now;
    }
    if (r_valid(g_settle) && !g_npending && now >= g_settle_at && !any_touch()) {
        if (strcmp(cfg.fast_update, cfg.settle_update))
            update(cfg.settle_update, g_settle);
        g_settle = r_none();
    }
}

#ifdef WAYLAND
static void wl_damage(int x, int y, int w, int h)
{
    rect r = {x, y, x + w, y + h};
    pending_add(r);
    g_dmg_lines++;
}

static void wl_log(const char *fmt, ...)
{
    char b[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    logf_("%s", b);
}

static void wl_start(void)
{
    static char path[160];
    struct wlc_config c = {path, g_view.x1 - g_view.x0, g_view.y1 - g_view.y0, cfg.scale_pct / 100.0, wl_damage, wl_log};
    snprintf(path, sizeof path, "%s/wayland-0", cfg.run_dir);
    g_wl_ok = wlc_init(&c) == 0;
    if (!g_wl_ok)
        set_status("Display server did not start");
    else
        set_status("Waiting for Obsidian");
}

/* run the display server, and tell the agent what is in front */
static void wl_tick(double now)
{
    static char title[100];
    static int windows = -1;
    static long seen_dmg;
    static double nudged, told;
    if (!g_wl_ok)
        return;
    wlc_dispatch();
    int n = wlc_clients();
    const char *t = wlc_top_title();
    if (n != windows || strcmp(t, title) || (g_sock >= 0 && now - told > 3000)) {
        if (n != windows) {
            logf_("windows: %d, in front \"%s\"", n, t);
            if (n == 0) {
                g_shown = 0;
                g_fb.map = NULL;
                set_status("Obsidian closed");
                if (g_front)
                    show_all("partial");
            } else if (windows <= 0) {
                set_status("Obsidian");
            }
        }
        windows = n;
        snprintf(title, sizeof title, "%s", t);
        told = now;
        agent_send("F %d %s", n, title);
    }
    if (g_dmg_lines != seen_dmg && now - nudged > 300 && !g_pen_down) {
        seen_dmg = g_dmg_lines;
        nudged = now;
        agent_send("N");
    }
}
#endif

static void tick(void)
{
    double now = now_ms();
    if (g_sock < 0 && now - g_last_connect > 1000) {
        g_last_connect = now;
        if (agent_connect()) {
            set_status("Connected");
            g_shown = 0;
        }
    }
    if (g_sock >= 0)
        agent_read();
#ifdef WAYLAND
    wl_tick(now);
#endif
#ifdef WAYLAND
    if (!g_shown && g_front && fb_open()) {
#else
    if (g_sock >= 0 && !g_shown && g_front && fb_open()) {
#endif
        show_all("full");
        g_shown = 1;
    }
    if (g_shown && g_front)
        flush_screen(now);
    if (g_bar_dirty && !g_ink && g_front)
        draw_bar(1);
    if (now - g_last_stat > 30000) {
        g_last_stat = now;
        logf_("stats: %ld change reports, %ld refreshes (call avg %.1f ms, max %.1f ms), %ld live strokes",
              g_dmg_lines, g_upd.n, g_upd.n ? g_upd.sum / g_upd.n : 0.0, g_upd.max, g_st.strokes);
    }
    SetHardTimer("obs_tick", tick, cfg.poll_ms);
}

static int handler(int type, int par1, int par2)
{
    switch (type) {
    case EVT_INIT:
        g_font = OpenFont("DejaVuSans", 24, 1);
        canvas_init();
        g_ink_box = r_none();
        g_settle = r_none();
#ifdef WAYLAND
        wl_start();
#endif
        break;
    case EVT_HIDE:
    case EVT_BACKGROUND:
        g_front = 0;
        logf_("in the background");
        break;
    case EVT_FOREGROUND:
    case EVT_SHOW:
        g_front = 1;
        show_all("full");
        g_shown = g_fb.map != NULL;
        SetHardTimer("obs_tick", tick, cfg.poll_ms);
        break;
    case EVT_POINTERDOWN:
    case EVT_POINTERMOVE:
    case EVT_POINTERDRAG:
    case EVT_POINTERUP:
    case EVT_MTSYNC:
        if (type == EVT_MTSYNC) {
            if (!g_bar_press)
                read_touch(now_ms());
            return 1;
        }
        pointer(type == EVT_POINTERDRAG ? EVT_POINTERMOVE : type, par1, par2);
        return 1;
    case EVT_EXIT:
        logf_("exit");
#ifdef WAYLAND
        if (g_wl_ok)
            wlc_shutdown(1500);
        g_wl_ok = 0;
#endif
        break;
    }
    return 0;
}

int main(void)
{
    mkdir(LOG_DIR, 0755);
    g_log = fopen(getenv("OBS_BRIDGE_LOG") ? getenv("OBS_BRIDGE_LOG") : LOG_DIR "/obsidian-bridge.log", "a");
    cfg_load();
#ifdef WAYLAND
    if (cfg.poll_ms > 10)
        cfg.poll_ms = 10; /* the display server runs from the tick */
    logf_("direct mode: this app is the display server (Wayland)");
#endif
    logf_("---- obsidian bridge 8 start: run_dir %s, fast %s, settle %s, live ink %d ----", cfg.run_dir,
          cfg.fast_update, cfg.settle_update, cfg.live_ink);
    InkViewMain(handler);
    logf_("---- end ----");
    return 0;
}
