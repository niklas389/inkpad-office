/*
 * inktest: Phase 0 ink and pen test for the PocketBook InkPad One.
 *
 * - Finds the pen input device and logs its capabilities and per-stroke
 *   statistics (event rate, pressure and tilt ranges, eraser, button).
 * - Draws pen strokes with pressure-dependent width and lets you switch the
 *   InkView refresh call used for live ink, to compare latency by eye or with
 *   a slow-motion camera.
 * - Ignores finger touches on the canvas while the pen is in range
 *   (palm rejection test).
 *
 * Log file: /mnt/ext1/inkpad-office/inktest.log
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "ivmin.h"

#define LOG_DIR "/mnt/ext1/inkpad-office"
#define LOG_PATH LOG_DIR "/inktest.log"
#define BAR_H 110
#define PEN_UP_SETTLE_MS 600

/* ---------- logging ---------- */

static FILE *g_log;
static pthread_mutex_t g_log_mx = PTHREAD_MUTEX_INITIALIZER;

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static void logf_(const char *fmt, ...)
{
    va_list ap;
    pthread_mutex_lock(&g_log_mx);
    if (g_log) {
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
    pthread_mutex_unlock(&g_log_mx);
}

/* ---------- refresh modes ---------- */

typedef void (*update_fn)(int, int, int, int);

static void upd_a2(int x, int y, int w, int h) { DynamicUpdateA2(x, y, w, h); }

static const struct {
    const char *name;
    update_fn fn;
    int is_a2;
} g_modes[] = {
    {"DynamicUpdateBW (stock app)", DynamicUpdateBW, 0},
    {"DynamicUpdateA2", upd_a2, 1},
    {"PartialUpdateBW", PartialUpdateBW, 0},
    {"DynamicUpdate", DynamicUpdate, 0},
    {"PartialUpdate", PartialUpdate, 0},
};
#define N_MODES ((int)(sizeof g_modes / sizeof g_modes[0]))

/* ---------- pen device (evdev reader thread) ---------- */

static struct {
    int found;
    char name[128];
    struct input_absinfo x, y, p, tx, ty;
    int has_tilt;
} g_pen;

static atomic_int g_pen_in_range;  /* BTN_TOOL_PEN or BTN_TOOL_RUBBER held */
static atomic_int g_pen_rubber;    /* eraser tool active */
static atomic_int g_pen_pressure;

/* per-stroke statistics, written by the reader thread */
static struct {
    double t_start, t_last;
    long events;   /* SYN_REPORT count while touching */
    int pmin, pmax;
    int tx_min, tx_max, ty_min, ty_max;
    int touching;
    int stylus_presses;
} g_st;

#define BIT(arr, b) ((arr[(b) / (8 * sizeof(long))] >> ((b) % (8 * sizeof(long)))) & 1)

static int test_bit_dev(int fd, int ev, int code)
{
    unsigned long bits[(KEY_MAX + 1) / (8 * sizeof(long)) + 1];
    memset(bits, 0, sizeof bits);
    if (ioctl(fd, EVIOCGBIT(ev, sizeof bits), bits) < 0)
        return 0;
    return BIT(bits, code);
}

static void log_abs(int fd, int code, const char *label, struct input_absinfo *out)
{
    struct input_absinfo ai;
    memset(&ai, 0, sizeof ai);
    if (ioctl(fd, EVIOCGABS(code), &ai) == 0) {
        logf_("  %-10s min=%d max=%d fuzz=%d flat=%d res=%d", label, ai.minimum,
              ai.maximum, ai.fuzz, ai.flat, ai.resolution);
        if (out)
            *out = ai;
    }
}

static void log_identity(void)
{
    gid_t groups[64];
    int n = getgroups(64, groups);
    char buf[256] = "";
    for (int i = 0; i < n && strlen(buf) < 200; i++)
        snprintf(buf + strlen(buf), sizeof buf - strlen(buf), "%d ", (int)groups[i]);
    logf_("process uid=%d euid=%d gid=%d groups=[%s]", (int)getuid(), (int)geteuid(),
          (int)getgid(), buf);
    DIR *d = opendir("/dev/input");
    if (!d) {
        logf_("/dev/input: cannot list: %s", strerror(errno));
        return;
    }
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        char p[300];
        struct stat st;
        snprintf(p, sizeof p, "/dev/input/%s", e->d_name);
        if (stat(p, &st) == 0)
            logf_("  %s mode=%o uid=%d gid=%d", p, st.st_mode & 07777, (int)st.st_uid, (int)st.st_gid);
    }
    closedir(d);
}

static int open_pen_device(void)
{
    int pen_fd = -1;
    char path[64];
    log_identity();
    logf_("input devices:");
    for (int i = 0; i < 32; i++) {
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY);
        if (fd < 0) {
            if (errno != ENOENT)
                logf_(" %s: open failed: %s", path, strerror(errno));
            continue;
        }
        char name[128] = "?";
        ioctl(fd, EVIOCGNAME(sizeof name), name);
        int is_pen = test_bit_dev(fd, EV_KEY, BTN_TOOL_PEN) &&
                     test_bit_dev(fd, EV_ABS, ABS_PRESSURE);
        logf_(" %s \"%s\"%s", path, name, is_pen ? "  <- pen" : "");
        if (is_pen && pen_fd < 0) {
            pen_fd = fd;
            g_pen.found = 1;
            snprintf(g_pen.name, sizeof g_pen.name, "%s", name);
            log_abs(fd, ABS_X, "ABS_X", &g_pen.x);
            log_abs(fd, ABS_Y, "ABS_Y", &g_pen.y);
            log_abs(fd, ABS_PRESSURE, "PRESSURE", &g_pen.p);
            g_pen.has_tilt = test_bit_dev(fd, EV_ABS, ABS_TILT_X);
            if (g_pen.has_tilt) {
                log_abs(fd, ABS_TILT_X, "TILT_X", &g_pen.tx);
                log_abs(fd, ABS_TILT_Y, "TILT_Y", &g_pen.ty);
            }
            logf_("  keys: TOOL_PEN=%d TOOL_RUBBER=%d STYLUS=%d STYLUS2=%d TOUCH=%d",
                  test_bit_dev(fd, EV_KEY, BTN_TOOL_PEN),
                  test_bit_dev(fd, EV_KEY, BTN_TOOL_RUBBER),
                  test_bit_dev(fd, EV_KEY, BTN_STYLUS),
                  test_bit_dev(fd, EV_KEY, BTN_STYLUS2),
                  test_bit_dev(fd, EV_KEY, BTN_TOUCH));
        } else {
            close(fd);
        }
    }
    if (pen_fd < 0)
        logf_("no pen device readable; using InkView touch data for pressure and device type");
    return pen_fd;
}

static void stroke_stats_begin(double t)
{
    memset(&g_st, 0, sizeof g_st);
    g_st.t_start = g_st.t_last = t;
    g_st.pmin = 1 << 30;
    g_st.tx_min = g_st.ty_min = 1 << 30;
    g_st.tx_max = g_st.ty_max = -(1 << 30);
    g_st.touching = 1;
}

static void stroke_stats_end(double t)
{
    double dur = t - g_st.t_start;
    logf_("pen stroke: %.0f ms, %ld reports, %.0f reports/s, pressure %d..%d, "
          "tilt x %d..%d y %d..%d, tool=%s",
          dur, g_st.events, dur > 0 ? g_st.events * 1000.0 / dur : 0.0,
          g_st.pmin, g_st.pmax, g_st.tx_min, g_st.tx_max, g_st.ty_min, g_st.ty_max,
          atomic_load(&g_pen_rubber) ? "eraser" : "pen");
    g_st.touching = 0;
}

static void *pen_thread(void *arg)
{
    int fd = (int)(long)arg;
    struct input_event ev;
    int cur_p = 0, cur_tx = 0, cur_ty = 0;
    while (read(fd, &ev, sizeof ev) == (ssize_t)sizeof ev) {
        double t = now_ms();
        if (ev.type == EV_KEY) {
            switch (ev.code) {
            case BTN_TOOL_PEN:
                atomic_store(&g_pen_in_range, ev.value ? 1 : atomic_load(&g_pen_rubber));
                break;
            case BTN_TOOL_RUBBER:
                atomic_store(&g_pen_rubber, ev.value ? 1 : 0);
                atomic_store(&g_pen_in_range, ev.value ? 1 : 0);
                break;
            case BTN_TOUCH:
                if (ev.value)
                    stroke_stats_begin(t);
                else if (g_st.touching)
                    stroke_stats_end(t);
                break;
            case BTN_STYLUS:
            case BTN_STYLUS2:
                if (ev.value) {
                    g_st.stylus_presses++;
                    logf_("pen button %s pressed", ev.code == BTN_STYLUS ? "STYLUS" : "STYLUS2");
                }
                break;
            }
        } else if (ev.type == EV_ABS) {
            if (ev.code == ABS_PRESSURE) {
                cur_p = ev.value;
                atomic_store(&g_pen_pressure, ev.value);
            } else if (ev.code == ABS_TILT_X) {
                cur_tx = ev.value;
            } else if (ev.code == ABS_TILT_Y) {
                cur_ty = ev.value;
            }
        } else if (ev.type == EV_SYN && ev.code == SYN_REPORT && g_st.touching) {
            g_st.events++;
            g_st.t_last = t;
            if (cur_p < g_st.pmin) g_st.pmin = cur_p;
            if (cur_p > g_st.pmax) g_st.pmax = cur_p;
            if (cur_tx < g_st.tx_min) g_st.tx_min = cur_tx;
            if (cur_tx > g_st.tx_max) g_st.tx_max = cur_tx;
            if (cur_ty < g_st.ty_min) g_st.ty_min = cur_ty;
            if (cur_ty > g_st.ty_max) g_st.ty_max = cur_ty;
        }
    }
    logf_("pen reader stopped: %s", strerror(errno));
    return NULL;
}

/* ---------- drawing ---------- */

static ifont *g_font;
static int g_mode;
static int g_maxw = 6;           /* maximum stroke width in pixels */
static int g_drawing;            /* current pointer stroke is drawn */
static int g_lx, g_ly;           /* last point */
static int g_bx0, g_by0, g_bx1, g_by1; /* stroke bounding box */
static long g_upd_count;
static double g_upd_sum, g_upd_max;
static long g_rejected;

/* InkView touch data (works without access to /dev/input) */
static struct {
    int valid, pressure, devtype;
} g_ti;
static int g_ti_pmax = 4095;       /* nominal full scale (v2 log: up to ~3400) */
static int g_seen_digitizer;       /* a pen (devtype 2) has been seen */
static struct {
    int pmin, pmax, dev_mask, samples, nulls;
    int t4min, t4max, t5min, t5max;
} g_ts;

static void read_touch_info(int log_raw, int ex, int ey)
{
    iv_mtinfo_section *sec = GetLastTouchSection(0);
    if (!sec) {
        g_ti.valid = 0;
        g_ts.nulls++;
        if (log_raw)
            logf_("touch info: GetLastTouchSection(0) = NULL, container length %u",
                  GetTouchContainerLength(0));
        return;
    }
    const int *w = (const int *)sec;
    int pressure = w[MT_W_PRESSURE], devtype = w[MT_W_DEVTYPE];
    g_ti.valid = 1;
    g_ti.pressure = pressure;
    g_ti.devtype = devtype;
    if (pressure > g_ti_pmax) g_ti_pmax = pressure;
    if (devtype == 2) g_seen_digitizer = 1;
    g_ts.samples++;
    if (pressure < g_ts.pmin) g_ts.pmin = pressure;
    if (pressure > g_ts.pmax) g_ts.pmax = pressure;
    if (devtype >= 0 && devtype < 8) g_ts.dev_mask |= 1 << devtype;
    if (w[MT_W_TILT_X] < g_ts.t4min) g_ts.t4min = w[MT_W_TILT_X];
    if (w[MT_W_TILT_X] > g_ts.t4max) g_ts.t4max = w[MT_W_TILT_X];
    if (w[MT_W_TILT_Y] < g_ts.t5min) g_ts.t5min = w[MT_W_TILT_Y];
    if (w[MT_W_TILT_Y] > g_ts.t5max) g_ts.t5max = w[MT_W_TILT_Y];
    if (log_raw)
        logf_("touch info: event %d,%d | active=%d x=%d y=%d pressure=%d w4=%d w5=%d devtype=%d "
              "| raw words %d %d %d %d %d %d %d %d %d %d %d %d | container length %u",
              ex, ey, w[0], w[1], w[2], pressure, w[4], w[5], devtype,
              w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9], w[10], w[11],
              GetTouchContainerLength(0));
}

static int pen_width(void)
{
    if (!g_pen.found || g_pen.p.maximum <= g_pen.p.minimum) {
        if (g_ti.valid && g_ti.pressure > 0 && g_ti_pmax > 1) {
            double f = (double)g_ti.pressure / g_ti_pmax;
            if (f > 1) f = 1;
            return 1 + (int)(f * (g_maxw - 1) + 0.5);
        }
        return g_maxw / 2 + 1;
    }
    int p = atomic_load(&g_pen_pressure);
    double f = (double)(p - g_pen.p.minimum) / (g_pen.p.maximum - g_pen.p.minimum);
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    return 1 + (int)(f * (g_maxw - 1) + 0.5);
}

static void draw_bar(void)
{
    int w = ScreenWidth();
    char buf[160];
    FillArea(0, 0, w, BAR_H, WHITE);
    DrawLine(0, BAR_H - 1, w, BAR_H - 1, BLACK);
    SetFont(g_font, BLACK);
    int bw = w / 4;
    snprintf(buf, sizeof buf, "Mode: %s", g_modes[g_mode].name);
    DrawRect(4, 4, 2 * bw - 8, BAR_H - 12, BLACK);
    DrawString(14, 36, buf);
    snprintf(buf, sizeof buf, "Width %d", g_maxw);
    DrawRect(2 * bw + 4, 4, bw / 2 - 8, BAR_H - 12, BLACK);
    DrawString(2 * bw + 14, 36, buf);
    DrawRect(2 * bw + bw / 2 + 4, 4, bw / 2 - 8, BAR_H - 12, BLACK);
    DrawString(2 * bw + bw / 2 + 14, 36, "Clear");
    DrawRect(3 * bw + 4, 4, bw - 8, BAR_H - 12, BLACK);
    DrawString(3 * bw + 14, 36, "Exit");
    snprintf(buf, sizeof buf, "pen data: %s%s", g_pen.found ? g_pen.name : "InkView touch data",
             g_seen_digitizer ? " (pen seen, finger strokes ignored)" : " (no pen seen yet)");
    SetFont(g_font, DGRAY);
    DrawString(14, 80, buf);
}

static void full_redraw(void)
{
    ClearScreen();
    draw_bar();
    FullUpdate();
}

static void stamp_segment(int x0, int y0, int x1, int y1, int w)
{
    int dx = abs(x1 - x0), dy = abs(y1 - y0);
    int n = dx > dy ? dx : dy;
    int step = w > 2 ? w / 2 : 1;
    for (int i = 0; i <= n; i += step) {
        int x = n ? x0 + (x1 - x0) * i / n : x0;
        int y = n ? y0 + (y1 - y0) * i / n : y0;
        FillArea(x - w / 2, y - w / 2, w, w, BLACK);
    }
    FillArea(x1 - w / 2, y1 - w / 2, w, w, BLACK);
}

static void bbox_add(int x, int y, int r)
{
    if (x - r < g_bx0) g_bx0 = x - r;
    if (y - r < g_by0) g_by0 = y - r;
    if (x + r > g_bx1) g_bx1 = x + r;
    if (y + r > g_by1) g_by1 = y + r;
}

static int g_settle_pending;

/* after the pen is lifted: leave A2 and redraw the stroke area cleanly */
static void on_settle(void)
{
    if (!g_settle_pending)
        return;
    g_settle_pending = 0;
    if (g_modes[g_mode].is_a2)
        ExitUpdateA2();
    int x = g_bx0 < 0 ? 0 : g_bx0;
    int y = g_by0 < BAR_H ? BAR_H : g_by0;
    int w = g_bx1 - x + 1, h = g_by1 - y + 1;
    if (w > 0 && h > 0)
        PartialUpdate(x, y, w, h);
}

static void segment(int x, int y)
{
    int w = pen_width();
    stamp_segment(g_lx, g_ly, x, y, w);
    int x0 = (g_lx < x ? g_lx : x) - w, y0 = (g_ly < y ? g_ly : y) - w;
    int x1 = (g_lx > x ? g_lx : x) + w, y1 = (g_ly > y ? g_ly : y) + w;
    if (y0 < BAR_H) y0 = BAR_H;
    if (x0 < 0) x0 = 0;
    double t0 = now_ms();
    g_modes[g_mode].fn(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
    double dt = now_ms() - t0;
    g_upd_count++;
    g_upd_sum += dt;
    if (dt > g_upd_max) g_upd_max = dt;
    bbox_add(x, y, w);
    g_lx = x;
    g_ly = y;
}

static void on_bar_tap(int x)
{
    int bw = ScreenWidth() / 4;
    if (x < 2 * bw) {
        g_mode = (g_mode + 1) % N_MODES;
        logf_("mode -> %s", g_modes[g_mode].name);
    } else if (x < 2 * bw + bw / 2) {
        g_maxw = g_maxw >= 16 ? 2 : g_maxw + 2;
        logf_("max width -> %d", g_maxw);
    } else if (x < 3 * bw) {
        logf_("clear");
    } else {
        logf_("exit");
        CloseApp();
        return;
    }
    full_redraw();
}

static int handler(int type, int par1, int par2)
{
    switch (type) {
    case EVT_INIT:
        g_font = OpenFont("DejaVuSans", 26, 1);
        break;
    case EVT_SHOW:
        full_redraw();
        break;
    case EVT_POINTERDOWN:
        if (par2 < BAR_H) {
            on_bar_tap(par1);
            return 1;
        }
        memset(&g_ts, 0, sizeof g_ts);
        g_ts.pmin = g_ts.t4min = g_ts.t5min = 1 << 30;
        g_ts.t4max = g_ts.t5max = -(1 << 30);
        read_touch_info(1, par1, par2);
        if ((g_pen.found && !atomic_load(&g_pen_in_range)) ||
            (!g_pen.found && g_seen_digitizer && g_ti.valid && g_ti.devtype == 1)) {
            g_rejected++;
            logf_("finger touch ignored at %d,%d (pen not in range), total %ld", par1, par2, g_rejected);
            g_drawing = 0;
            return 1;
        }
        g_drawing = 1;
        g_lx = par1;
        g_ly = par2;
        g_bx0 = g_bx1 = par1;
        g_by0 = g_by1 = par2;
        g_upd_count = 0;
        g_upd_sum = g_upd_max = 0;
        segment(par1, par2);
        return 1;
    case EVT_POINTERMOVE:
    case EVT_POINTERDRAG:
        if (g_drawing && par2 >= BAR_H) {
            read_touch_info(g_upd_count < 3, par1, par2);
            segment(par1, par2);
        }
        return 1;
    case EVT_POINTERUP:
        if (g_drawing) {
            if (par2 >= BAR_H)
                segment(par1, par2);
            g_drawing = 0;
            read_touch_info(1, par1, par2);
            logf_("ui stroke [%s]: %ld updates, update call avg %.2f ms max %.2f ms | "
                  "touch info: %d samples, %d null, pressure %d..%d, devtypes mask 0x%x (2=finger 4=pen), w4 %d..%d, w5 %d..%d",
                  g_modes[g_mode].name, g_upd_count,
                  g_upd_count ? g_upd_sum / g_upd_count : 0.0, g_upd_max,
                  g_ts.samples, g_ts.nulls, g_ts.samples ? g_ts.pmin : 0, g_ts.pmax, g_ts.dev_mask,
                  g_ts.t4min, g_ts.t4max, g_ts.t5min, g_ts.t5max);
            g_settle_pending = 1;
            SetHardTimer("inktest_settle", on_settle, PEN_UP_SETTLE_MS);
        }
        return 1;
    case EVT_EXIT:
        logf_("exit event");
        break;
    }
    return 0;
}

int main(void)
{
    mkdir(LOG_DIR, 0755);
    g_log = fopen(LOG_PATH, "a");
    logf_("---- inktest v3 start ----");
    int fd = open_pen_device();
    if (fd >= 0) {
        pthread_t th;
        pthread_create(&th, NULL, pen_thread, (void *)(long)fd);
        pthread_detach(th);
    }
    InkViewMain(handler);
    logf_("---- inktest end ----");
    if (g_log)
        fclose(g_log);
    return 0;
}
