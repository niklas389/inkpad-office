/*
 * Fake InkView for host tests of the bridge: a memory canvas, timers, and
 * scripted input. Script lines on stdin:
 *   wait <ms> | pen|finger d|m|u <x> <y> [pressure] | stroke <x0> <y0> <x1> <y1> <steps> <ms per step>
 *   shot <file.pgm> | exit
 * Every refresh call is written to stderr with its time, so tests can check
 * what would reach the E-Ink panel and when.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "iv.h"

#define W 1404
#define H 1872
static unsigned char buf[W * H];
static icanvas cv = {W, H, W, 8, 0, W, 0, H, buf};
static iv_handler hnd;
static iv_timerproc tproc;
static double tdue;
static int touch[10], touch_n, running = 1;
static double t0;

static double ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}
static void upd(const char *n, int x, int y, int w, int h)
{
    fprintf(stderr, "%8.0f %s %d %d %d %d\n", ms() - t0, n, x, y, w, h);
}
void CloseApp(void) { running = 0; }
int ScreenWidth(void) { return W; }
int ScreenHeight(void) { return H; }
int PanelHeight(void) { return 136; }
icanvas *GetCanvas(void) { return &cv; }
void FillArea(int x, int y, int w, int h, int c)
{
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++)
            if (i >= 0 && j >= 0 && i < W && j < H) buf[j * W + i] = c & 0xff;
}
void DrawRect(int x, int y, int w, int h, int c)
{
    FillArea(x, y, w, 1, c); FillArea(x, y + h - 1, w, 1, c);
    FillArea(x, y, 1, h, c); FillArea(x + w - 1, y, 1, h, c);
}
ifont *OpenFont(const char *n, int s, int a) { (void)n; (void)s; (void)a; return (ifont *)buf; }
void SetFont(const ifont *f, int c) { (void)f; (void)c; }
void DrawString(int x, int y, const char *s) { FillArea(x, y + 12, 6 * (int)strlen(s), 3, 0x55); }
void FullUpdate(void) { upd("FullUpdate", 0, 0, W, H); }
void PartialUpdate(int x, int y, int w, int h) { upd("PartialUpdate", x, y, w, h); }
void PartialUpdateBW(int x, int y, int w, int h) { upd("PartialUpdateBW", x, y, w, h); }
void DynamicUpdate(int x, int y, int w, int h) { upd("DynamicUpdate", x, y, w, h); }
void DynamicUpdateBW(int x, int y, int w, int h) { upd("DynamicUpdateBW", x, y, w, h); }
void DynamicUpdateA2(int x, int y, int w, int h) { upd("DynamicUpdateA2", x, y, w, h); }
unsigned int GetTouchContainerLength(unsigned int i) { (void)i; return touch_n; }
void *GetLastTouchSection(unsigned int i) { (void)i; return touch; }
void SetHardTimer(const char *n, iv_timerproc p, int t) { (void)n; tproc = p; tdue = ms() + t; }
void OpenKeyboard(const char *t, char *b, int m, int f, iv_keyboardhandler h)
{
    (void)t; (void)m; (void)f;
    strcpy(b, "typed text");
    h(b);
}
static void run_for(double d)
{
    double end = ms() + d;
    while (ms() < end && running) {
        if (tproc && ms() >= tdue) {
            iv_timerproc p = tproc;
            tproc = NULL;
            p();
        }
        usleep(1000);
    }
}
static void ptr(const char *dev, char ph, int x, int y, int pr)
{
    touch_n = 1;
    touch[0] = ph != 'u'; touch[1] = x; touch[2] = y; touch[3] = pr;
    touch[4] = 2000; touch[5] = 1800; /* raw values as on the device */
    touch[6] = !strcmp(dev, "pen") ? 2 : 1; touch[7] = 65537;
    hnd(ph == 'd' ? EVT_POINTERDOWN : ph == 'u' ? EVT_POINTERUP : EVT_POINTERMOVE, x, y);
}
void InkViewMain(iv_handler h)
{
    char line[256], a[32], b[200];
    hnd = h;
    t0 = ms();
    memset(buf, 255, sizeof buf);
    h(EVT_INIT, 0, 0);
    h(EVT_SHOW, 0, 0);
    while (running && fgets(line, sizeof line, stdin)) {
        int x, y, x1, y1, n, step, pr = 2000;
        char ph;
        if (sscanf(line, "wait %d", &n) == 1) run_for(n);
        else if (sscanf(line, "stroke %d %d %d %d %d %d", &x, &y, &x1, &y1, &n, &step) == 6) {
            ptr("pen", 'd', x, y, 1500);
            for (int i = 1; i <= n; i++) {
                run_for(step);
                ptr("pen", 'm', x + (x1 - x) * i / n, y + (y1 - y) * i / n, 1500 + 20 * i);
            }
            ptr("pen", 'u', x1, y1, 0);
        } else if (sscanf(line, "%31s %c %d %d %d", a, &ph, &x, &y, &pr) >= 4 &&
                   (!strcmp(a, "pen") || !strcmp(a, "finger"))) ptr(a, ph, x, y, pr);
        else if (sscanf(line, "shot %199s", b) == 1) {
            FILE *f = fopen(b, "wb");
            fprintf(f, "P5 %d %d 255\n", W, H);
            fwrite(buf, 1, sizeof buf, f);
            fclose(f);
        } else if (!strncmp(line, "exit", 4)) break;
    }
    h(EVT_EXIT, 0, 0);
}
