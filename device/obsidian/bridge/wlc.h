/*
 * wlc: a minimal Wayland compositor for one full-screen application on an
 * E-Ink panel. Obsidian (Chromium) and its GTK dialogs connect to it as
 * ordinary Wayland clients; there is no X server and no second input path.
 *
 * It keeps one grey 8-bit picture of the screen ("the screen shadow") and
 * reports which parts changed. The owner (bridge.c) decides when and how those
 * parts go to the panel. Input goes the other way: pen (tablet protocol, with
 * pressure), fingers (touch protocol, multi-touch) and keys.
 */
#ifndef WLC_H
#define WLC_H

struct wlc_config {
    const char *socket_path;                 /* e.g. /tmp/obs/run/wayland-0 */
    int width, height;                       /* screen size in pixels */
    double scale;                            /* UI scale for clients, e.g. 1.75 */
    void (*damage)(int x, int y, int w, int h); /* a part of the shadow changed */
    void (*log)(const char *fmt, ...);
};

int wlc_init(const struct wlc_config *cfg);
/* handle client requests and timers; call often (every tick) */
void wlc_dispatch(void);
/* the screen shadow: width*height grey bytes, row stride = width */
const unsigned char *wlc_screen(void);
int wlc_clients(void);                       /* number of mapped windows */

/* input, screen pixels. phase: 'd' down, 'm' move, 'u' up */
void wlc_pen(int phase, int x, int y, int pressure_0_4095, int eraser);
void wlc_touch(int phase, int id, int x, int y);
void wlc_key(int evdev_code);                /* press and release */
void wlc_text(const char *ascii);            /* typed as key presses on a US layout */
void wlc_close_top(void);                    /* close a dialog or second window */
const char *wlc_top_title(void);
/* ask all windows to close and wait up to max_ms for the clients to leave */
void wlc_shutdown(int max_ms);

#endif
