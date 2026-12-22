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
/* Touch data as InkView 6.11 keeps it: the last five reports of the panel,
 * 0 the newest; each report holds one record per contact. Old reports stay
 * readable after the contact lifted. */
#define NF 5
static int frames[NF][5][12], frame_n[NF];
static struct { int on, x, y, pr, dev; } con[5];
unsigned int GetTouchContainerLength(unsigned int i) { return i < NF ? frame_n[i] : 0; }
void *GetLastTouchSection(unsigned int i) { return i < NF && frame_n[i] ? frames[i][frame_n[i] - 1] : NULL; }
void *GetTouchSection(unsigned int i, unsigned int n) { return i < NF && n < (unsigned)frame_n[i] ? frames[i][n] : NULL; }
static void push_frame(void)
{
    int n = 0, f[5][12];
    memset(f, 0, sizeof f);
    for (int s = 0; s < 5; s++)
        if (con[s].on) {
            int *t = f[n++];
            t[0] = 1; t[1] = con[s].x; t[2] = con[s].y; t[3] = con[s].pr;
            t[4] = 2000; t[5] = 1800; /* raw values as on the device */
            t[6] = con[s].dev; t[7] = con[s].dev == 2 ? 65537 : 0; t[8] = (int)(ms() - t0) + 5000;
        }
    if (!n)
        return; /* nothing touches: the old reports stay */
    memmove(frames[1], frames[0], sizeof frames[0] * (NF - 1));
    memmove(frame_n + 1, frame_n, sizeof frame_n[0] * (NF - 1));
    memcpy(frames[0], f, sizeof f);
    frame_n[0] = n;
}
static void ptr_slot(int s, const char *dev, char ph, int x, int y, int pr, int event)
{
    int others = 0;
    (void)event;
    for (int i = 0; i < 5; i++)
        others += i != s && con[i].on;
    con[s].on = ph != 'u';
    con[s].x = x; con[s].y = y; con[s].pr = pr;
    con[s].dev = !strcmp(dev, "pen") ? 2 : 1;
    /* IV_SUB=n: the panel reports n times per event, as the device does for the pen */
    int sub = getenv("IV_SUB") ? atoi(getenv("IV_SUB")) : 1;
    static int lx[5], ly[5];
    if (ph == 'm' && sub > 1) {
        for (int j = 1; j < sub; j++) {
            con[s].x = lx[s] + (x - lx[s]) * j / sub;
            con[s].y = ly[s] + (y - ly[s]) * j / sub;
            push_frame();
            usleep(1000);
        }
        con[s].x = x; con[s].y = y;
    }
    lx[s] = x; ly[s] = y;
    push_frame();
    /* the first contact drives the pointer events; more contacts only sync */
    if (!others)
        hnd(ph == 'd' ? EVT_POINTERDOWN : ph == 'u' ? EVT_POINTERUP : EVT_POINTERMOVE, x, y);
    else
        hnd(ph == 'u' && !others ? EVT_POINTERUP : EVT_POINTERMOVE, x, y);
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
