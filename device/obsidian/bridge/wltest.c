/* Host test for wlc.c: runs the compositor alone and takes commands on stdin.
 *   shot f.pgm | tap x y | touch d|m|u id x y | pen d|m|u x y pressure
 *   stroke x0 y0 x1 y1 steps ms [eraser] | key code | text ... | close | wait ms | quit
 */
#define _GNU_SOURCE
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "wlc.h"

static int W = 1404, H = 1672, ndmg;
static long dmg_px;
static void dmg(int x, int y, int w, int h) { (void)x; (void)y; ndmg++; dmg_px += (long)w * h; }
static void lg(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}
static void run(int ms)
{
    for (int i = 0; i < ms; i += 5) {
        wlc_dispatch();
        usleep(5000);
    }
}
int main(int argc, char **argv)
{
    struct wlc_config c = {argc > 1 ? argv[1] : "/tmp/wlc-test", W, H, argc > 2 ? atof(argv[2]) : 1.75, dmg, lg};
    char line[1024];
    if (wlc_init(&c))
        return 1;
    for (;;) {
        struct pollfd p = {0, POLLIN, 0};
        wlc_dispatch();
        if (poll(&p, 1, 5) <= 0)
            continue;
        if (!fgets(line, sizeof line, stdin)) {
            run(100);
            continue;
        }
        char a[16] = "", f[512];
        int x, y, x1, y1, n, ms, id, pr, er = 0;
        if (sscanf(line, "shot %511s", f) == 1) {
            FILE *o = fopen(f, "wb");
            fprintf(o, "P5\n%d %d\n255\n", W, H);
            fwrite(wlc_screen(), 1, (size_t)W * H, o);
            fclose(o);
            lg("shot %s windows=%d title=\"%s\" damage=%d (%ld px)", f, wlc_clients(), wlc_top_title(), ndmg, dmg_px);
            ndmg = 0; dmg_px = 0;
        } else if (sscanf(line, "tap %d %d", &x, &y) == 2) {
            wlc_touch('d', 0, x, y); run(60); wlc_touch('u', 0, x, y);
        } else if (sscanf(line, "touch %15s %d %d %d", a, &id, &x, &y) == 4) {
            wlc_touch(a[0], id, x, y);
        } else if (sscanf(line, "pen %15s %d %d %d", a, &x, &y, &pr) == 4) {
            wlc_pen(a[0], x, y, pr, 0);
        } else if (sscanf(line, "stroke %d %d %d %d %d %d %d", &x, &y, &x1, &y1, &n, &ms, &er) >= 6) {
            wlc_pen('d', x, y, 1500, er);
            for (int i = 1; i <= n; i++) {
                run(ms / n);
                wlc_pen('m', x + (x1 - x) * i / n, y + (y1 - y) * i / n, 800 + 2400 * i / n, er);
            }
            wlc_pen('u', x1, y1, 0, er);
        } else if (sscanf(line, "key %d", &x) == 1) {
            wlc_key(x);
        } else if (!strncmp(line, "text ", 5)) {
            line[strcspn(line, "\n")] = 0;
            wlc_text(line + 5);
        } else if (!strncmp(line, "close", 5)) {
            wlc_close_top();
        } else if (sscanf(line, "wait %d", &ms) == 1) {
            run(ms);
        } else if (!strncmp(line, "quit", 4)) {
            return 0;
        }
    }
}
