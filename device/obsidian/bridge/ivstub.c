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
static int running = 1;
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
/* touch slots as InkView keeps them: a short history of records per slot */
#define HIST 16
static int slots[5][HIST][12], slot_n[5];
/* IV_EMPTY_BETWEEN=1: slots read as empty outside touch events, the behaviour
 * suspected on the device (strokes became dots when the timer looked at them) */
static int in_event;
unsigned int GetTouchContainerLength(unsigned int i)
{
    if (!in_event && getenv("IV_EMPTY_BETWEEN"))
        return 0;
    return i < 5 ? slot_n[i] : 0;
}
void *GetLastTouchSection(unsigned int i) { return slot_n[i] ? slots[i][slot_n[i] - 1] : NULL; }
void *GetTouchSection(unsigned int i, unsigned int n) { return n < (unsigned)slot_n[i] ? slots[i][n] : NULL; }
static void ptr_slot(int s, const char *dev, char ph, int x, int y, int pr, int event)
{
    if (ph == 'd') slot_n[s] = 0;
    if (slot_n[s] == HIST) { memmove(slots[s][0], slots[s][1], sizeof slots[s][0] * (HIST - 1)); slot_n[s]--; }
    int *t = slots[s][slot_n[s]++];
    memset(t, 0, sizeof slots[s][0]);
    t[0] = ph != 'u'; t[1] = x; t[2] = y; t[3] = pr;
    t[4] = 2000; t[5] = 1800; /* raw values as on the device */
    t[6] = !strcmp(dev, "pen") ? 2 : 1; t[7] = 65537; t[8] = (int)(ms() - t0);
    in_event = 1;
    if (event)
        hnd(ph == 'd' ? EVT_POINTERDOWN : ph == 'u' ? EVT_POINTERUP : EVT_POINTERMOVE, x, y);
    else
        hnd(EVT_MTSYNC, 0, 0); /* other slots only announce themselves like this */
    in_event = 0;
}
static void ptr(const char *dev, char ph, int x, int y, int pr) { ptr_slot(0, dev, ph, x, y, pr, 1); }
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
        else if (sscanf(line, "slot %d %31s %c %d %d", &n, a, &ph, &x, &y) == 5 && n >= 0 && n < 5)
            ptr_slot(n, a, ph, x, y, 2000, n == 0);
        else if (sscanf(line, "pinch %d %d %d %d", &x, &y, &x1, &y1) == 4) {
            /* two fingers around x,y: spread goes from x1 to y1 pixels */
            ptr_slot(0, "finger", 'd', x - x1 / 2, y, 0, 1);
            run_for(30);
            ptr_slot(1, "finger", 'd', x + x1 / 2, y, 0, 0);
            for (int i = 1; i <= 20; i++) {
                int sp = x1 + (y1 - x1) * i / 20;
                run_for(25);
                ptr_slot(0, "finger", 'm', x - sp / 2, y, 0, 1);
                ptr_slot(1, "finger", 'm', x + sp / 2, y, 0, 0);
            }
            run_for(30);
            ptr_slot(1, "finger", 'u', x + y1 / 2, y, 0, 0);
            run_for(30);
            ptr_slot(0, "finger", 'u', x - y1 / 2, y, 0, 1);
        }
        else if (sscanf(line, "shot %199s", b) == 1) {
            FILE *f = fopen(b, "wb");
            fprintf(f, "P5 %d %d 255\n", W, H);
            fwrite(buf, 1, sizeof buf, f);
            fclose(f);
        } else if (!strncmp(line, "exit", 4)) break;
    }
    h(EVT_EXIT, 0, 0);
}
