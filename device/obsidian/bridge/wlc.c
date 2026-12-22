/* See wlc.h. Single-threaded; everything runs from wlc_dispatch(). */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <wayland-server.h>

#include "fractional-scale-v1-server-protocol.h"
#include "tablet-unstable-v2-server-protocol.h"
#include "viewporter-server-protocol.h"
#include "xdg-shell-server-protocol.h"

#include "wlc.h"

extern const char wlc_keymap[]; /* keymap.c: US layout, XKB text */

enum { ROLE_NONE, ROLE_TOPLEVEL, ROLE_POPUP, ROLE_SUB };

struct positioner {
    int w, h, ax, ay, aw, ah, anchor, gravity, ox, oy;
};

struct surf {
    struct wl_resource *res, *xdg, *role_res, *frac, *viewport;
    struct wl_client *client;
    int role, mapped, configured;
    struct wl_resource *pending_buf;
    int has_pending;
    int dmg_all, dx0, dy0, dx1, dy1; /* pending damage, buffer pixels */
    struct wl_list frames;           /* wl_callback resources waiting */
    int buffer_scale;
    int vp_w, vp_h;                  /* viewport destination (logical), 0 = none */
    int gx, gy;                      /* window geometry origin (logical) */
    unsigned char *gray;             /* last content, w*h */
    int w, h;                        /* content size in pixels */
    int x, y;                        /* position of the content on screen */
    int conf_w, conf_h;              /* logical size we asked for */
    struct surf *parent;             /* popup: what it belongs to */
    struct positioner pos;
    char title[96];
    struct wl_list link;             /* g.surfs, bottom to top by map order */
};

static struct {
    struct wlc_config cfg;
    struct wl_display *dpy;
    struct wl_event_loop *loop;
    unsigned char *screen;
    struct wl_list surfs;
    struct wl_list pointers, keyboards, touches, tablet_seats, tools, tablets, outputs;
    uint32_t serial;
    struct surf *kbd_focus, *pen_focus;
    struct surf *touch_focus[10];
    int pen_down, pen_near;
    int keymap_fd, keymap_size;
    double last_frame_ms;
} g;

#define LOG(...) do { if (g.cfg.log) g.cfg.log(__VA_ARGS__); } while (0)

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}
static uint32_t now32(void) { return (uint32_t)now_ms(); }
static uint32_t next_serial(void) { return ++g.serial; }

/* ---------- the screen shadow ---------- */

static int visible(struct surf *s)
{
    /* the newest toplevel and popups that belong to it (directly or not) */
    struct surf *top = NULL, *t;
    wl_list_for_each(t, &g.surfs, link)
        if (t->mapped && t->role == ROLE_TOPLEVEL)
            top = t;
    if (!s->mapped || !s->gray)
        return 0;
    if (s->role == ROLE_TOPLEVEL)
        return s == top;
    if (s->role == ROLE_POPUP) {
        struct surf *p = s->parent;
        for (int i = 0; p && i < 8; i++, p = p->parent)
            if (p == top)
                return 1;
    }
    return 0;
}

static struct surf *top_toplevel(void)
{
    struct surf *top = NULL, *t;
    wl_list_for_each(t, &g.surfs, link)
        if (t->mapped && t->role == ROLE_TOPLEVEL)
            top = t;
    return top;
}

/* redraw a part of the shadow from what the windows last showed */
static void repaint(int x0, int y0, int x1, int y1)
{
    int W = g.cfg.width, H = g.cfg.height;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > W) x1 = W;
    if (y1 > H) y1 = H;
    if (x1 <= x0 || y1 <= y0)
        return;
    for (int y = y0; y < y1; y++)
        memset(g.screen + (size_t)y * W + x0, 255, x1 - x0);
    struct surf *s;
    for (int pass = ROLE_TOPLEVEL; pass <= ROLE_POPUP; pass++)
        wl_list_for_each(s, &g.surfs, link) {
            if (s->role != pass || !visible(s))
                continue;
            int sx0 = x0 > s->x ? x0 : s->x, sy0 = y0 > s->y ? y0 : s->y;
            int sx1 = x1 < s->x + s->w ? x1 : s->x + s->w, sy1 = y1 < s->y + s->h ? y1 : s->y + s->h;
            for (int y = sy0; y < sy1; y++)
                memcpy(g.screen + (size_t)y * W + sx0, s->gray + (size_t)(y - s->y) * s->w + (sx0 - s->x),
                       sx1 > sx0 ? sx1 - sx0 : 0);
        }
    if (g.cfg.damage)
        g.cfg.damage(x0, y0, x1 - x0, y1 - y0);
}

static void repaint_surf(struct surf *s) { repaint(s->x, s->y, s->x + s->w, s->y + s->h); }

/* pixels per logical unit of a surface */
static double surf_scale(struct surf *s)
{
    if (s->vp_w > 0 && s->w > 0)
        return (double)s->w / s->vp_w;
    return s->buffer_scale > 0 ? s->buffer_scale : 1;
}

/* what scale we expect a client to draw at, before it has drawn */
static double expect_scale(struct surf *s)
{
    if (s->w > 0)
        return surf_scale(s);
    return s->frac ? g.cfg.scale : 2.0;
}

/* ---------- focus ---------- */

static void keyboard_focus(struct surf *s)
{
    struct wl_resource *r;
    if (g.kbd_focus == s)
        return;
    if (g.kbd_focus)
        wl_resource_for_each(r, &g.keyboards)
            if (wl_resource_get_client(r) == g.kbd_focus->client)
                wl_keyboard_send_leave(r, next_serial(), g.kbd_focus->res);
    g.kbd_focus = s;
    if (s) {
        struct wl_array keys;
        wl_array_init(&keys);
        wl_resource_for_each(r, &g.keyboards)
            if (wl_resource_get_client(r) == s->client) {
                wl_keyboard_send_enter(r, next_serial(), s->res, &keys);
                wl_keyboard_send_modifiers(r, next_serial(), 0, 0, 0, 0);
            }
        wl_array_release(&keys);
    }
}

static void send_toplevel_configure(struct surf *s)
{
    struct wl_array st;
    double sc = expect_scale(s);
    s->conf_w = (int)(g.cfg.width / sc + 0.5);
    s->conf_h = (int)(g.cfg.height / sc + 0.5);
    wl_array_init(&st);
    uint32_t *p = wl_array_add(&st, 3 * sizeof *p);
    p[0] = XDG_TOPLEVEL_STATE_FULLSCREEN;
    p[1] = XDG_TOPLEVEL_STATE_ACTIVATED;
    p[2] = XDG_TOPLEVEL_STATE_MAXIMIZED;
    xdg_toplevel_send_configure(s->role_res, s->conf_w, s->conf_h, &st);
    wl_array_release(&st);
    xdg_surface_send_configure(s->xdg, next_serial());
}

/* ---------- wl_surface ---------- */

static void buffer_gone(struct surf *s) { s->pending_buf = NULL; }

static void surf_attach(struct wl_client *c, struct wl_resource *r, struct wl_resource *buf, int32_t x, int32_t y)
{
    (void)c; (void)x; (void)y;
    struct surf *s = wl_resource_get_user_data(r);
    s->pending_buf = buf;
    s->has_pending = 1;
}

static void add_damage(struct surf *s, int x, int y, int w, int h)
{
    if (x < s->dx0) s->dx0 = x;
    if (y < s->dy0) s->dy0 = y;
    if (x + w > s->dx1) s->dx1 = x + w;
    if (y + h > s->dy1) s->dy1 = y + h;
}

static void surf_damage(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h)
{
    (void)c;
    struct surf *s = wl_resource_get_user_data(r);
    double sc = surf_scale(s);
    /* surface coordinates: widen by a pixel against rounding */
    add_damage(s, (int)(x * sc) - 1, (int)(y * sc) - 1, (int)(w * sc) + 3, (int)(h * sc) + 3);
}

static void surf_damage_buffer(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h)
{
    (void)c;
    add_damage(wl_resource_get_user_data(r), x, y, w, h);
}

static void cb_destroy(struct wl_resource *r) { wl_list_remove(wl_resource_get_link(r)); }

static void surf_frame(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct surf *s = wl_resource_get_user_data(r);
    struct wl_resource *cb = wl_resource_create(c, &wl_callback_interface, 1, id);
    if (!cb) {
        wl_client_post_no_memory(c);
        return;
    }
    wl_resource_set_implementation(cb, NULL, NULL, cb_destroy);
    wl_list_insert(s->frames.prev, wl_resource_get_link(cb));
}

static void place_popup(struct surf *s);

static void surf_commit(struct wl_client *c, struct wl_resource *r)
{
    (void)c;
    struct surf *s = wl_resource_get_user_data(r);
    if ((s->role == ROLE_TOPLEVEL || s->role == ROLE_POPUP) && !s->configured && s->role_res && s->xdg) {
        /* first commit of a window: tell it its size */
        s->configured = 1;
        if (s->role == ROLE_TOPLEVEL)
            send_toplevel_configure(s);
        else
            place_popup(s);
    }
    if (!s->has_pending)
        return;
    s->has_pending = 0;
    struct wl_resource *buf = s->pending_buf;
    s->pending_buf = NULL;
    if (!buf) { /* unmapped */
        if (s->mapped) {
            s->mapped = 0;
            repaint_surf(s);
        }
        return;
    }
    struct wl_shm_buffer *shm = wl_shm_buffer_get(buf);
    if (!shm) {
        wl_buffer_send_release(buf);
        return;
    }
    int w = wl_shm_buffer_get_width(shm), h = wl_shm_buffer_get_height(shm);
    int stride = wl_shm_buffer_get_stride(shm);
    int resized = w != s->w || h != s->h || !s->gray;
    if (resized) {
        unsigned char *n = malloc((size_t)w * h);
        if (!n) {
            wl_buffer_send_release(buf);
            return;
        }
        int ox = s->x, oy = s->y, ow = s->w, oh = s->h, was = s->mapped && s->gray;
        free(s->gray);
        s->gray = n;
        s->w = w;
        s->h = h;
        s->dx0 = s->dy0 = 0;
        s->dx1 = w;
        s->dy1 = h;
        if (was) { /* clear what the old size covered */
            s->mapped = 0;
            repaint(ox, oy, ox + ow, oy + oh);
        }
    }
    int x0 = s->dx0 < 0 ? 0 : s->dx0, y0 = s->dy0 < 0 ? 0 : s->dy0;
    int x1 = s->dx1 > w ? w : s->dx1, y1 = s->dy1 > h ? h : s->dy1;
    s->dx0 = s->dy0 = 1 << 30;
    s->dx1 = s->dy1 = -1;
    if (x1 > x0 && y1 > y0) {
        wl_shm_buffer_begin_access(shm);
        const unsigned char *px = wl_shm_buffer_get_data(shm);
        for (int y = y0; y < y1; y++) {
            const unsigned char *p = px + (size_t)y * stride + (size_t)x0 * 4;
            unsigned char *d = s->gray + (size_t)y * w + x0;
            for (int x = x0; x < x1; x++, p += 4)
                *d++ = (unsigned char)((p[2] * 77 + p[1] * 150 + p[0] * 29) >> 8);
        }
        wl_shm_buffer_end_access(shm);
    }
    wl_buffer_send_release(buf);

    int first = !s->mapped;
    s->mapped = 1;
    if (s->role == ROLE_TOPLEVEL) {
        double sc = surf_scale(s);
        s->x = -(int)(s->gx * sc);
        s->y = -(int)(s->gy * sc);
        /* a client that draws at another scale than expected: ask again */
        int want_w = (int)(g.cfg.width / sc + 0.5), want_h = (int)(g.cfg.height / sc + 0.5);
        if (resized && (abs(want_w - s->conf_w) > 1 || abs(want_h - s->conf_h) > 1) && s->role_res && s->xdg) {
            LOG("wlc: window draws at scale %.2f, asking for %dx%d", sc, want_w, want_h);
            send_toplevel_configure(s);
        }
        if (first) {
            /* newest window on top */
            wl_list_remove(&s->link);
            wl_list_insert(g.surfs.prev, &s->link);
            keyboard_focus(s);
            LOG("wlc: window mapped %dx%d \"%s\"", w, h, s->title);
        }
    } else if (s->role == ROLE_POPUP && first) {
        place_popup(s);
    }
    if (first || resized)
        repaint(0, 0, g.cfg.width, g.cfg.height);
    else if (x1 > x0 && y1 > y0 && visible(s))
        repaint(s->x + x0, s->y + y0, s->x + x1, s->y + y1);
}

static void surf_set_scale(struct wl_client *c, struct wl_resource *r, int32_t scale)
{
    (void)c;
    struct surf *s = wl_resource_get_user_data(r);
    s->buffer_scale = scale;
}

static void noop_region(struct wl_client *c, struct wl_resource *r, struct wl_resource *region) { (void)c; (void)r; (void)region; }
static void noop_transform(struct wl_client *c, struct wl_resource *r, int32_t t) { (void)c; (void)r; (void)t; }
static void res_destroy(struct wl_client *c, struct wl_resource *r) { (void)c; wl_resource_destroy(r); }

static const struct wl_surface_interface surf_impl = {
    .destroy = res_destroy, .attach = surf_attach, .damage = surf_damage, .frame = surf_frame,
    .set_opaque_region = noop_region, .set_input_region = noop_region, .commit = surf_commit,
    .set_buffer_transform = noop_transform, .set_buffer_scale = surf_set_scale,
    .damage_buffer = surf_damage_buffer,
};

static void surf_free(struct wl_resource *r)
{
    struct surf *s = wl_resource_get_user_data(r), *t;
    struct wl_resource *cb, *tmp;
    int was = s->mapped && s->gray;
    wl_resource_for_each_safe(cb, tmp, &s->frames)
        wl_resource_destroy(cb);
    wl_list_remove(&s->link);
    wl_list_for_each(t, &g.surfs, link)
        if (t->parent == s)
            t->parent = NULL;
    if (g.kbd_focus == s)
        g.kbd_focus = NULL;
    if (g.pen_focus == s)
        g.pen_focus = NULL;
    for (int i = 0; i < 10; i++)
        if (g.touch_focus[i] == s)
            g.touch_focus[i] = NULL;
    /* resources that point at this surface may be destroyed after it */
    if (s->xdg) wl_resource_set_user_data(s->xdg, NULL);
    if (s->role_res) wl_resource_set_user_data(s->role_res, NULL);
    if (s->frac) wl_resource_set_user_data(s->frac, NULL);
    if (s->viewport) wl_resource_set_user_data(s->viewport, NULL);
    if (was) {
        s->mapped = 0;
        repaint(0, 0, g.cfg.width, g.cfg.height);
        keyboard_focus(top_toplevel());
    }
    free(s->gray);
    free(s);
}

static void comp_create_surface(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct surf *s = calloc(1, sizeof *s);
    s->res = wl_resource_create(c, &wl_surface_interface, wl_resource_get_version(r), id);
    s->client = c;
    s->buffer_scale = 1;
    s->dx0 = s->dy0 = 1 << 30;
    s->dx1 = s->dy1 = -1;
    wl_list_init(&s->frames);
    wl_list_insert(g.surfs.prev, &s->link);
    wl_resource_set_implementation(s->res, &surf_impl, s, surf_free);
    (void)buffer_gone;
}

static void region_noop(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h) { (void)c; (void)r; (void)x; (void)y; (void)w; (void)h; }
static const struct wl_region_interface region_impl = {.destroy = res_destroy, .add = region_noop, .subtract = region_noop};

static void comp_create_region(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    (void)r;
    struct wl_resource *n = wl_resource_create(c, &wl_region_interface, 1, id);
    wl_resource_set_implementation(n, &region_impl, NULL, NULL);
}

static const struct wl_compositor_interface comp_impl = {.create_surface = comp_create_surface, .create_region = comp_create_region};

static void bind_compositor(struct wl_client *c, void *d, uint32_t v, uint32_t id)
{
    (void)d;
    struct wl_resource *r = wl_resource_create(c, &wl_compositor_interface, v, id);
    wl_resource_set_implementation(r, &comp_impl, NULL, NULL);
}

/* ---------- subsurfaces (accepted, not shown) ---------- */

static void sub_pos(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y) { (void)c; (void)r; (void)x; (void)y; }
static void sub_place(struct wl_client *c, struct wl_resource *r, struct wl_resource *o) { (void)c; (void)r; (void)o; }
static void sub_sync(struct wl_client *c, struct wl_resource *r) { (void)c; (void)r; }
static const struct wl_subsurface_interface sub_impl = {
    .destroy = res_destroy, .set_position = sub_pos, .place_above = sub_place, .place_below = sub_place,
    .set_sync = sub_sync, .set_desync = sub_sync,
};
static void subc_get(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *surface, struct wl_resource *parent)
{
    (void)r; (void)parent;
    struct surf *s = wl_resource_get_user_data(surface);
    s->role = ROLE_SUB;
    struct wl_resource *n = wl_resource_create(c, &wl_subsurface_interface, 1, id);
    wl_resource_set_implementation(n, &sub_impl, NULL, NULL);
}
static const struct wl_subcompositor_interface subc_impl = {.destroy = res_destroy, .get_subsurface = subc_get};
static void bind_subcompositor(struct wl_client *c, void *d, uint32_t v, uint32_t id)
{
    (void)d;
    struct wl_resource *r = wl_resource_create(c, &wl_subcompositor_interface, v, id);
    wl_resource_set_implementation(r, &subc_impl, NULL, NULL);
}

/* ---------- output ---------- */

static void unlink_res(struct wl_resource *r) { wl_list_remove(wl_resource_get_link(r)); }
static void out_release(struct wl_client *c, struct wl_resource *r) { (void)c; wl_resource_destroy(r); }
static const struct wl_output_interface out_impl = {.release = out_release};

static void bind_output(struct wl_client *c, void *d, uint32_t v, uint32_t id)
{
    (void)d;
    struct wl_resource *r = wl_resource_create(c, &wl_output_interface, v, id);
    wl_resource_set_implementation(r, &out_impl, NULL, unlink_res);
    wl_list_insert(&g.outputs, wl_resource_get_link(r));
    wl_output_send_geometry(r, 0, 0, 157, 209, WL_OUTPUT_SUBPIXEL_NONE, "PocketBook", "InkPad", WL_OUTPUT_TRANSFORM_NORMAL);
    wl_output_send_mode(r, WL_OUTPUT_MODE_CURRENT | WL_OUTPUT_MODE_PREFERRED, g.cfg.width, g.cfg.height, 30000);
    if (v >= 2) {
        /* whole-number scale for clients without fractional scaling (GTK) */
        wl_output_send_scale(r, 2);
        wl_output_send_done(r);
    }
}

/* ---------- xdg-shell ---------- */

static void pos_size(struct wl_client *c, struct wl_resource *r, int32_t w, int32_t h) { (void)c; struct positioner *p = wl_resource_get_user_data(r); p->w = w; p->h = h; }
static void pos_rect(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h) { (void)c; struct positioner *p = wl_resource_get_user_data(r); p->ax = x; p->ay = y; p->aw = w; p->ah = h; }
static void pos_anchor(struct wl_client *c, struct wl_resource *r, uint32_t a) { (void)c; ((struct positioner *)wl_resource_get_user_data(r))->anchor = a; }
static void pos_gravity(struct wl_client *c, struct wl_resource *r, uint32_t a) { (void)c; ((struct positioner *)wl_resource_get_user_data(r))->gravity = a; }
static void pos_u32(struct wl_client *c, struct wl_resource *r, uint32_t a) { (void)c; (void)r; (void)a; }
static void pos_offset(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y) { (void)c; struct positioner *p = wl_resource_get_user_data(r); p->ox = x; p->oy = y; }
static void pos_free(struct wl_resource *r) { free(wl_resource_get_user_data(r)); }
static const struct xdg_positioner_interface pos_impl = {
    .destroy = res_destroy, .set_size = pos_size, .set_anchor_rect = pos_rect, .set_anchor = pos_anchor,
    .set_gravity = pos_gravity, .set_constraint_adjustment = pos_u32, .set_offset = pos_offset,
};

/* where a popup goes, in logical units of its parent's window */
static void popup_box(struct surf *s, int *px, int *py)
{
    struct positioner *p = &s->pos;
    int x = p->ax + p->aw / 2, y = p->ay + p->ah / 2;
    switch (p->anchor) {
    case XDG_POSITIONER_ANCHOR_TOP: y = p->ay; break;
    case XDG_POSITIONER_ANCHOR_BOTTOM: y = p->ay + p->ah; break;
    case XDG_POSITIONER_ANCHOR_LEFT: x = p->ax; break;
    case XDG_POSITIONER_ANCHOR_RIGHT: x = p->ax + p->aw; break;
    case XDG_POSITIONER_ANCHOR_TOP_LEFT: x = p->ax; y = p->ay; break;
    case XDG_POSITIONER_ANCHOR_BOTTOM_LEFT: x = p->ax; y = p->ay + p->ah; break;
    case XDG_POSITIONER_ANCHOR_TOP_RIGHT: x = p->ax + p->aw; y = p->ay; break;
    case XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT: x = p->ax + p->aw; y = p->ay + p->ah; break;
    }
    switch (p->gravity) {
    case XDG_POSITIONER_GRAVITY_TOP: x -= p->w / 2; y -= p->h; break;
    case XDG_POSITIONER_GRAVITY_BOTTOM: x -= p->w / 2; break;
    case XDG_POSITIONER_GRAVITY_LEFT: x -= p->w; y -= p->h / 2; break;
    case XDG_POSITIONER_GRAVITY_RIGHT: y -= p->h / 2; break;
    case XDG_POSITIONER_GRAVITY_TOP_LEFT: x -= p->w; y -= p->h; break;
    case XDG_POSITIONER_GRAVITY_BOTTOM_LEFT: x -= p->w; break;
    case XDG_POSITIONER_GRAVITY_TOP_RIGHT: y -= p->h; break;
    case XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT: break;
    default: x -= p->w / 2; y -= p->h / 2; break;
    }
    *px = x + p->ox;
    *py = y + p->oy;
}

static void place_popup(struct surf *s)
{
    struct surf *par = s->parent;
    int lx, ly;
    popup_box(s, &lx, &ly);
    double sc = par ? expect_scale(par) : g.cfg.scale;
    int pw = (int)(s->pos.w * sc), ph = (int)(s->pos.h * sc);
    int X = (par ? par->x : 0) + (int)((lx + (par ? par->gx : 0)) * sc);
    int Y = (par ? par->y : 0) + (int)((ly + (par ? par->gy : 0)) * sc);
    /* keep it on the screen */
    if (X + pw > g.cfg.width) X = g.cfg.width - pw;
    if (Y + ph > g.cfg.height) Y = g.cfg.height - ph;
    if (X < 0) X = 0;
    if (Y < 0) Y = 0;
    int moved = X != s->x || Y != s->y;
    s->x = X - (int)(s->gx * sc);
    s->y = Y - (int)(s->gy * sc);
    if (!s->mapped || moved) {
        int rx = (int)((X - (par ? par->x : 0)) / sc) - (par ? par->gx : 0);
        int ry = (int)((Y - (par ? par->y : 0)) / sc) - (par ? par->gy : 0);
        if (!s->mapped && s->role_res) {
            xdg_popup_send_configure(s->role_res, rx, ry, s->pos.w, s->pos.h);
            xdg_surface_send_configure(s->xdg, next_serial());
        }
    }
}

static void tl_title(struct wl_client *c, struct wl_resource *r, const char *t)
{
    (void)c;
    struct surf *s = wl_resource_get_user_data(r);
    if (!s)
        return;
    snprintf(s->title, sizeof s->title, "%s", t);
}
static void tl_str(struct wl_client *c, struct wl_resource *r, const char *t) { (void)c; (void)r; (void)t; }
static void tl_parent(struct wl_client *c, struct wl_resource *r, struct wl_resource *p) { (void)c; (void)r; (void)p; }
static void tl_menu(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t serial, int32_t x, int32_t y) { (void)c; (void)r; (void)seat; (void)serial; (void)x; (void)y; }
static void tl_move(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t serial) { (void)c; (void)r; (void)seat; (void)serial; }
static void tl_resize(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t serial, uint32_t e) { (void)c; (void)r; (void)seat; (void)serial; (void)e; }
static void tl_size(struct wl_client *c, struct wl_resource *r, int32_t w, int32_t h) { (void)c; (void)r; (void)w; (void)h; }
static void tl_void(struct wl_client *c, struct wl_resource *r) { (void)c; (void)r; }
static void tl_fullscreen(struct wl_client *c, struct wl_resource *r, struct wl_resource *o) { (void)c; (void)r; (void)o; }
static void role_gone(struct wl_resource *r)
{
    struct surf *s = wl_resource_get_user_data(r);
    if (!s)
        return;
    s->role_res = NULL;
    if (s->mapped) {
        s->mapped = 0;
        repaint(0, 0, g.cfg.width, g.cfg.height);
        if (g.kbd_focus == s)
            keyboard_focus(top_toplevel());
    }
    s->configured = 0;
    s->role = ROLE_NONE;
}
static const struct xdg_toplevel_interface tl_impl = {
    .destroy = res_destroy, .set_parent = tl_parent, .set_title = tl_title, .set_app_id = tl_str,
    .show_window_menu = tl_menu, .move = tl_move, .resize = tl_resize, .set_max_size = tl_size,
    .set_min_size = tl_size, .set_maximized = tl_void, .unset_maximized = tl_void,
    .set_fullscreen = tl_fullscreen, .unset_fullscreen = tl_void, .set_minimized = tl_void,
};

static void popup_grab(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t serial) { (void)c; (void)r; (void)seat; (void)serial; }
static const struct xdg_popup_interface popup_impl = {.destroy = res_destroy, .grab = popup_grab};

static void xs_toplevel(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct surf *s = wl_resource_get_user_data(r);
    if (!s)
        return;
    s->role = ROLE_TOPLEVEL;
    s->role_res = wl_resource_create(c, &xdg_toplevel_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(s->role_res, &tl_impl, s, role_gone);
}
static void xs_popup(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *parent, struct wl_resource *positioner)
{
    struct surf *s = wl_resource_get_user_data(r);
    if (!s)
        return;
    s->role = ROLE_POPUP;
    s->parent = parent ? wl_resource_get_user_data(parent) : top_toplevel();
    s->pos = *(struct positioner *)wl_resource_get_user_data(positioner);
    s->role_res = wl_resource_create(c, &xdg_popup_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(s->role_res, &popup_impl, s, role_gone);
}
static void xs_geometry(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h)
{
    (void)c; (void)w; (void)h;
    struct surf *s = wl_resource_get_user_data(r);
    if (!s)
        return;
    s->gx = x;
    s->gy = y;
}
static void xs_ack(struct wl_client *c, struct wl_resource *r, uint32_t serial) { (void)c; (void)r; (void)serial; }
static void xs_gone(struct wl_resource *r)
{
    struct surf *s = wl_resource_get_user_data(r);
    if (s)
        s->xdg = NULL;
}
static const struct xdg_surface_interface xs_impl = {
    .destroy = res_destroy, .get_toplevel = xs_toplevel, .get_popup = xs_popup,
    .set_window_geometry = xs_geometry, .ack_configure = xs_ack,
};

static void wm_positioner(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct wl_resource *n = wl_resource_create(c, &xdg_positioner_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(n, &pos_impl, calloc(1, sizeof(struct positioner)), pos_free);
}
static void wm_surface(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *surface)
{
    struct surf *s = wl_resource_get_user_data(surface);
    s->xdg = wl_resource_create(c, &xdg_surface_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(s->xdg, &xs_impl, s, xs_gone);
}
static void wm_pong(struct wl_client *c, struct wl_resource *r, uint32_t serial) { (void)c; (void)r; (void)serial; }
static const struct xdg_wm_base_interface wm_impl = {
    .destroy = res_destroy, .create_positioner = wm_positioner, .get_xdg_surface = wm_surface, .pong = wm_pong,
};
static void bind_wm(struct wl_client *c, void *d, uint32_t v, uint32_t id)
{
    (void)d;
    struct wl_resource *r = wl_resource_create(c, &xdg_wm_base_interface, v, id);
    wl_resource_set_implementation(r, &wm_impl, NULL, NULL);
}

/* ---------- viewporter and fractional scale ---------- */

static void vp_source(struct wl_client *c, struct wl_resource *r, wl_fixed_t x, wl_fixed_t y, wl_fixed_t w, wl_fixed_t h) { (void)c; (void)r; (void)x; (void)y; (void)w; (void)h; }
static void vp_dest(struct wl_client *c, struct wl_resource *r, int32_t w, int32_t h)
{
    (void)c;
    struct surf *s = wl_resource_get_user_data(r);
    if (s) {
        s->vp_w = w > 0 ? w : 0;
        s->vp_h = h > 0 ? h : 0;
    }
}
static void vp_gone(struct wl_resource *r)
{
    struct surf *s = wl_resource_get_user_data(r);
    if (s) {
        s->viewport = NULL;
        s->vp_w = s->vp_h = 0;
    }
}
static const struct wp_viewport_interface vp_impl = {.destroy = res_destroy, .set_source = vp_source, .set_destination = vp_dest};
static void vper_get(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *surface)
{
    (void)r;
    struct surf *s = wl_resource_get_user_data(surface);
    struct wl_resource *n = wl_resource_create(c, &wp_viewport_interface, 1, id);
    wl_resource_set_implementation(n, &vp_impl, s, vp_gone);
    s->viewport = n;
}
static const struct wp_viewporter_interface vper_impl = {.destroy = res_destroy, .get_viewport = vper_get};
static void bind_viewporter(struct wl_client *c, void *d, uint32_t v, uint32_t id)
{
    (void)d;
    struct wl_resource *r = wl_resource_create(c, &wp_viewporter_interface, v, id);
    wl_resource_set_implementation(r, &vper_impl, NULL, NULL);
}

static void frac_gone(struct wl_resource *r)
{
    struct surf *s = wl_resource_get_user_data(r);
    if (s)
        s->frac = NULL;
}
static const struct wp_fractional_scale_v1_interface frac_impl = {.destroy = res_destroy};
static void fracm_get(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *surface)
{
    (void)r;
    struct surf *s = wl_resource_get_user_data(surface);
    struct wl_resource *n = wl_resource_create(c, &wp_fractional_scale_v1_interface, 1, id);
    wl_resource_set_implementation(n, &frac_impl, s, frac_gone);
    s->frac = n;
    wp_fractional_scale_v1_send_preferred_scale(n, (uint32_t)(g.cfg.scale * 120 + 0.5));
}
static const struct wp_fractional_scale_manager_v1_interface fracm_impl = {.destroy = res_destroy, .get_fractional_scale = fracm_get};
static void bind_frac(struct wl_client *c, void *d, uint32_t v, uint32_t id)
{
    (void)d;
    struct wl_resource *r = wl_resource_create(c, &wp_fractional_scale_manager_v1_interface, v, id);
    wl_resource_set_implementation(r, &fracm_impl, NULL, NULL);
}

/* ---------- data device (clipboard): accepted, does nothing ---------- */

static void ds_offer(struct wl_client *c, struct wl_resource *r, const char *m) { (void)c; (void)r; (void)m; }
static void ds_actions(struct wl_client *c, struct wl_resource *r, uint32_t a) { (void)c; (void)r; (void)a; }
static const struct wl_data_source_interface ds_impl = {.offer = ds_offer, .destroy = res_destroy, .set_actions = ds_actions};
static void dd_drag(struct wl_client *c, struct wl_resource *r, struct wl_resource *src, struct wl_resource *origin, struct wl_resource *icon, uint32_t serial) { (void)c; (void)r; (void)src; (void)origin; (void)icon; (void)serial; }
static void dd_sel(struct wl_client *c, struct wl_resource *r, struct wl_resource *src, uint32_t serial) { (void)c; (void)r; (void)src; (void)serial; }
static const struct wl_data_device_interface dd_impl = {.start_drag = dd_drag, .set_selection = dd_sel, .release = res_destroy};
static void ddm_source(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct wl_resource *n = wl_resource_create(c, &wl_data_source_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(n, &ds_impl, NULL, NULL);
}
static void ddm_device(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *seat)
{
    (void)seat;
    struct wl_resource *n = wl_resource_create(c, &wl_data_device_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(n, &dd_impl, NULL, NULL);
}
static const struct wl_data_device_manager_interface ddm_impl = {.create_data_source = ddm_source, .get_data_device = ddm_device};
static void bind_ddm(struct wl_client *c, void *d, uint32_t v, uint32_t id)
{
    (void)d;
    struct wl_resource *r = wl_resource_create(c, &wl_data_device_manager_interface, v, id);
    wl_resource_set_implementation(r, &ddm_impl, NULL, NULL);
}

/* ---------- seat: pointer (unused), keyboard, touch ---------- */

static void ptr_cursor(struct wl_client *c, struct wl_resource *r, uint32_t serial, struct wl_resource *s, int32_t x, int32_t y) { (void)c; (void)r; (void)serial; (void)s; (void)x; (void)y; }
static const struct wl_pointer_interface ptr_impl = {.set_cursor = ptr_cursor, .release = res_destroy};
static const struct wl_keyboard_interface kbd_impl = {.release = res_destroy};
static const struct wl_touch_interface touch_impl = {.release = res_destroy};

static void seat_pointer(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct wl_resource *n = wl_resource_create(c, &wl_pointer_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(n, &ptr_impl, NULL, unlink_res);
    wl_list_insert(&g.pointers, wl_resource_get_link(n));
}
static void seat_keyboard(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct wl_resource *n = wl_resource_create(c, &wl_keyboard_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(n, &kbd_impl, NULL, unlink_res);
    wl_list_insert(&g.keyboards, wl_resource_get_link(n));
    wl_keyboard_send_keymap(n, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, g.keymap_fd, g.keymap_size);
    if (wl_resource_get_version(n) >= 4)
        wl_keyboard_send_repeat_info(n, 0, 0);
    if (g.kbd_focus && g.kbd_focus->client == c) {
        struct wl_array keys;
        wl_array_init(&keys);
        wl_keyboard_send_enter(n, next_serial(), g.kbd_focus->res, &keys);
        wl_keyboard_send_modifiers(n, next_serial(), 0, 0, 0, 0);
        wl_array_release(&keys);
    }
}
static void seat_touch(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct wl_resource *n = wl_resource_create(c, &wl_touch_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(n, &touch_impl, NULL, unlink_res);
    wl_list_insert(&g.touches, wl_resource_get_link(n));
}
static const struct wl_seat_interface seat_impl = {
    .get_pointer = seat_pointer, .get_keyboard = seat_keyboard, .get_touch = seat_touch, .release = res_destroy,
};
static void bind_seat(struct wl_client *c, void *d, uint32_t v, uint32_t id)
{
    (void)d;
    struct wl_resource *r = wl_resource_create(c, &wl_seat_interface, v, id);
    wl_resource_set_implementation(r, &seat_impl, NULL, NULL);
    wl_seat_send_capabilities(r, WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD | WL_SEAT_CAPABILITY_TOUCH);
    if (v >= 2)
        wl_seat_send_name(r, "inkpad");
}

/* ---------- tablet (the pen) ---------- */

static void tool_cursor(struct wl_client *c, struct wl_resource *r, uint32_t serial, struct wl_resource *s, int32_t x, int32_t y) { (void)c; (void)r; (void)serial; (void)s; (void)x; (void)y; }
static const struct zwp_tablet_tool_v2_interface tool_impl = {.set_cursor = tool_cursor, .destroy = res_destroy};
static const struct zwp_tablet_v2_interface tablet_impl = {.destroy = res_destroy};
static const struct zwp_tablet_seat_v2_interface tseat_impl = {.destroy = res_destroy};

static void tm_get_seat(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *seat)
{
    (void)r; (void)seat;
    struct wl_resource *ts = wl_resource_create(c, &zwp_tablet_seat_v2_interface, 1, id);
    wl_resource_set_implementation(ts, &tseat_impl, NULL, unlink_res);
    wl_list_insert(&g.tablet_seats, wl_resource_get_link(ts));
    struct wl_resource *tab = wl_resource_create(c, &zwp_tablet_v2_interface, 1, 0);
    wl_resource_set_implementation(tab, &tablet_impl, NULL, unlink_res);
    wl_list_insert(&g.tablets, wl_resource_get_link(tab));
    zwp_tablet_seat_v2_send_tablet_added(ts, tab);
    zwp_tablet_v2_send_name(tab, "InkPad pen digitizer");
    zwp_tablet_v2_send_id(tab, 0x222a, 0x0001);
    zwp_tablet_v2_send_done(tab);
    /* two tools: the pen tip and the eraser (side button held) */
    for (int i = 0; i < 2; i++) {
        struct wl_resource *tool = wl_resource_create(c, &zwp_tablet_tool_v2_interface, 1, 0);
        wl_resource_set_implementation(tool, &tool_impl, (void *)(intptr_t)i, unlink_res);
        wl_list_insert(g.tools.prev, wl_resource_get_link(tool));
        zwp_tablet_seat_v2_send_tool_added(ts, tool);
        zwp_tablet_tool_v2_send_type(tool, i ? ZWP_TABLET_TOOL_V2_TYPE_ERASER : ZWP_TABLET_TOOL_V2_TYPE_PEN);
        zwp_tablet_tool_v2_send_hardware_serial(tool, 0, 1 + i);
        zwp_tablet_tool_v2_send_capability(tool, ZWP_TABLET_TOOL_V2_CAPABILITY_PRESSURE);
        zwp_tablet_tool_v2_send_done(tool);
    }
}
static const struct zwp_tablet_manager_v2_interface tm_impl = {.get_tablet_seat = tm_get_seat, .destroy = res_destroy};
static void bind_tablet(struct wl_client *c, void *d, uint32_t v, uint32_t id)
{
    (void)d;
    struct wl_resource *r = wl_resource_create(c, &zwp_tablet_manager_v2_interface, v, id);
    wl_resource_set_implementation(r, &tm_impl, NULL, NULL);
}

/* ---------- input from the owner ---------- */

static struct surf *surf_at(int x, int y)
{
    struct surf *s, *hit = NULL;
    for (int pass = ROLE_TOPLEVEL; pass <= ROLE_POPUP; pass++)
        wl_list_for_each(s, &g.surfs, link)
            if (s->role == pass && visible(s) && x >= s->x && y >= s->y && x < s->x + s->w && y < s->y + s->h)
                hit = s;
    return hit ? hit : top_toplevel();
}

static void local(struct surf *s, int x, int y, wl_fixed_t *lx, wl_fixed_t *ly)
{
    double sc = surf_scale(s);
    *lx = wl_fixed_from_double((x - s->x) / sc);
    *ly = wl_fixed_from_double((y - s->y) / sc);
}

static int g_pen_eraser;

void wlc_pen(int phase, int x, int y, int pressure, int eraser)
{
    struct wl_resource *tool, *tab = NULL, *r;
    wl_fixed_t lx, ly;
    uint32_t t = now32();
    if (phase == 'd') {
        g.pen_focus = surf_at(x, y);
        g_pen_eraser = eraser != 0;
    }
    struct surf *s = g.pen_focus;
    if (!s)
        return;
    local(s, x, y, &lx, &ly);
    wl_resource_for_each(r, &g.tablets)
        if (wl_resource_get_client(r) == s->client)
            tab = r;
    wl_resource_for_each(tool, &g.tools) {
        if (wl_resource_get_client(tool) != s->client || !tab)
            continue;
        if ((int)(intptr_t)wl_resource_get_user_data(tool) != g_pen_eraser)
            continue;
        uint32_t p = pressure <= 0 ? 0 : pressure >= 4095 ? 65535 : (uint32_t)pressure * 16;
        if (phase == 'd') {
            zwp_tablet_tool_v2_send_proximity_in(tool, next_serial(), tab, s->res);
            zwp_tablet_tool_v2_send_motion(tool, lx, ly);
            zwp_tablet_tool_v2_send_pressure(tool, p ? p : 1);
            zwp_tablet_tool_v2_send_frame(tool, t);
            /* pressure again in the frame of the tip contact: Chromium takes
             * the pressure of pointerdown from that frame */
            zwp_tablet_tool_v2_send_down(tool, next_serial());
            zwp_tablet_tool_v2_send_pressure(tool, p ? p : 1);
            zwp_tablet_tool_v2_send_frame(tool, t);
        } else if (phase == 'm') {
            zwp_tablet_tool_v2_send_motion(tool, lx, ly);
            zwp_tablet_tool_v2_send_pressure(tool, p ? p : 1);
            zwp_tablet_tool_v2_send_frame(tool, t);
        } else {
            zwp_tablet_tool_v2_send_up(tool);
            zwp_tablet_tool_v2_send_frame(tool, t);
            zwp_tablet_tool_v2_send_proximity_out(tool);
            zwp_tablet_tool_v2_send_frame(tool, t);
        }
    }
    if (phase == 'u')
        g.pen_focus = NULL;
}

void wlc_touch(int phase, int id, int x, int y)
{
    struct wl_resource *r;
    wl_fixed_t lx, ly;
    uint32_t t = now32();
    if (id < 0 || id >= 10)
        return;
    if (phase == 'd')
        g.touch_focus[id] = surf_at(x, y);
    struct surf *s = g.touch_focus[id];
    if (!s)
        return;
    local(s, x, y, &lx, &ly);
    wl_resource_for_each(r, &g.touches) {
        if (wl_resource_get_client(r) != s->client)
            continue;
        if (phase == 'd')
            wl_touch_send_down(r, next_serial(), t, s->res, id, lx, ly);
        else if (phase == 'm')
            wl_touch_send_motion(r, t, id, lx, ly);
        else
            wl_touch_send_up(r, next_serial(), t, id);
        wl_touch_send_frame(r);
    }
    if (phase == 'u')
        g.touch_focus[id] = NULL;
}

static void key_event(int code, int pressed)
{
    struct wl_resource *r;
    if (!g.kbd_focus)
        return;
    wl_resource_for_each(r, &g.keyboards)
        if (wl_resource_get_client(r) == g.kbd_focus->client)
            wl_keyboard_send_key(r, next_serial(), now32(), code, pressed);
}

static void mods(int shift)
{
    struct wl_resource *r;
    if (!g.kbd_focus)
        return;
    wl_resource_for_each(r, &g.keyboards)
        if (wl_resource_get_client(r) == g.kbd_focus->client)
            wl_keyboard_send_modifiers(r, next_serial(), shift ? 1 : 0, 0, 0, 0);
}

void wlc_key(int code)
{
    key_event(code, 1);
    key_event(code, 0);
}

/* US layout: evdev key and shift for an ASCII character */
static int ascii_key(int ch, int *shift)
{
    static const char plain[] = "1234567890-=\0\0qwertyuiop[]\0\0asdfghjkl;'`\0\\zxcvbnm,./";
    static const char shifted[] = "!@#$%^&*()_+\0\0QWERTYUIOP{}\0\0ASDFGHJKL:\"~\0|ZXCVBNM<>?";
    *shift = 0;
    if (ch == ' ') return 57;
    if (ch == '\n') return 28;
    if (ch == '\t') return 15;
    for (int i = 0; i < (int)sizeof plain - 1; i++) {
        if (plain[i] && plain[i] == ch) return 2 + i;
        if (shifted[i] && shifted[i] == ch) { *shift = 1; return 2 + i; }
    }
    return 0;
}

void wlc_text(const char *s)
{
    for (; *s; s++) {
        int shift, k = ascii_key((unsigned char)*s, &shift);
        if (!k)
            continue; /* not on a US keyboard: needs the text-input protocol (not done yet) */
        if (shift) { key_event(42, 1); mods(1); }
        wlc_key(k);
        if (shift) { key_event(42, 0); mods(0); }
    }
}

void wlc_close_top(void)
{
    struct surf *s, *top = top_toplevel();
    int n = 0;
    /* a popup first */
    struct surf *pop = NULL;
    wl_list_for_each(s, &g.surfs, link) {
        if (s->mapped && s->role == ROLE_TOPLEVEL)
            n++;
        if (s->role == ROLE_POPUP && visible(s))
            pop = s;
    }
    if (pop && pop->role_res)
        xdg_popup_send_popup_done(pop->role_res);
    else if (top && n > 1 && top->role_res)
        xdg_toplevel_send_close(top->role_res);
    else
        wlc_key(1); /* Escape */
}

void wlc_shutdown(int max_ms)
{
    /* ask every window to close, as a window manager's close button would,
     * and give the application time to save and leave */
    struct surf *s;
    double end = now_ms() + max_ms;
    if (!g.dpy)
        return;
    wl_list_for_each(s, &g.surfs, link)
        if (s->role == ROLE_TOPLEVEL && s->role_res)
            xdg_toplevel_send_close(s->role_res);
    while (now_ms() < end && !wl_list_empty(wl_display_get_client_list(g.dpy))) {
        wlc_dispatch();
        usleep(10000);
    }
    wl_display_destroy_clients(g.dpy);
    wl_display_destroy(g.dpy);
    g.dpy = NULL;
    unlink(g.cfg.socket_path);
}

const char *wlc_top_title(void)
{
    struct surf *t = top_toplevel();
    return t ? t->title : "";
}

int wlc_clients(void)
{
    struct surf *s;
    int n = 0;
    wl_list_for_each(s, &g.surfs, link)
        if (s->mapped && s->role == ROLE_TOPLEVEL)
            n++;
    return n;
}

const unsigned char *wlc_screen(void) { return g.screen; }

void wlc_dispatch(void)
{
    if (!g.dpy)
        return;
    wl_event_loop_dispatch(g.loop, 0);
    /* Frame callbacks pace the clients: at most 25 pictures a second, which
     * is more than the panel shows and keeps Chromium from drawing for nothing. */
    double now = now_ms();
    if (now - g.last_frame_ms >= 40) {
        struct surf *s;
        g.last_frame_ms = now;
        wl_list_for_each(s, &g.surfs, link) {
            struct wl_resource *cb, *tmp;
            wl_resource_for_each_safe(cb, tmp, &s->frames) {
                wl_callback_send_done(cb, (uint32_t)now);
                wl_resource_destroy(cb);
            }
        }
    }
    wl_display_flush_clients(g.dpy);
}

int wlc_init(const struct wlc_config *cfg)
{
    static char path[200];
    g.cfg = *cfg;
    snprintf(path, sizeof path, "%s", cfg->socket_path);
    g.cfg.socket_path = path;
    wl_list_init(&g.surfs);
    wl_list_init(&g.pointers);
    wl_list_init(&g.keyboards);
    wl_list_init(&g.touches);
    wl_list_init(&g.tablet_seats);
    wl_list_init(&g.tools);
    wl_list_init(&g.tablets);
    wl_list_init(&g.outputs);
    g.screen = malloc((size_t)cfg->width * cfg->height);
    if (!g.screen)
        return -1;
    memset(g.screen, 255, (size_t)cfg->width * cfg->height);

    g.keymap_size = (int)strlen(wlc_keymap) + 1;
    g.keymap_fd = memfd_create("keymap", MFD_CLOEXEC);
    if (g.keymap_fd < 0 || write(g.keymap_fd, wlc_keymap, g.keymap_size) != g.keymap_size)
        return -1;

    g.dpy = wl_display_create();
    if (!g.dpy)
        return -1;
    unlink(path);
    {
        char lock[256 + 8];
        snprintf(lock, sizeof lock, "%s.lock", path);
        unlink(lock);
    }
    /* wl_display_add_socket takes a name under XDG_RUNTIME_DIR, or an absolute path */
    if (wl_display_add_socket(g.dpy, cfg->socket_path) < 0) {
        LOG("wlc: cannot create socket %s: %s", cfg->socket_path, strerror(errno));
        return -1;
    }
    chmod(cfg->socket_path, 0666);
    g.loop = wl_display_get_event_loop(g.dpy);
    wl_display_init_shm(g.dpy);
    wl_global_create(g.dpy, &wl_compositor_interface, 4, NULL, bind_compositor);
    wl_global_create(g.dpy, &wl_subcompositor_interface, 1, NULL, bind_subcompositor);
    wl_global_create(g.dpy, &wl_output_interface, 2, NULL, bind_output);
    wl_global_create(g.dpy, &wl_seat_interface, 5, NULL, bind_seat);
    wl_global_create(g.dpy, &wl_data_device_manager_interface, 3, NULL, bind_ddm);
    wl_global_create(g.dpy, &xdg_wm_base_interface, 2, NULL, bind_wm);
    wl_global_create(g.dpy, &wp_viewporter_interface, 1, NULL, bind_viewporter);
    wl_global_create(g.dpy, &wp_fractional_scale_manager_v1_interface, 1, NULL, bind_frac);
    wl_global_create(g.dpy, &zwp_tablet_manager_v2_interface, 1, NULL, bind_tablet);
    LOG("wlc: listening on %s, %dx%d scale %.2f", cfg->socket_path, cfg->width, cfg->height, cfg->scale);
    return 0;
}
