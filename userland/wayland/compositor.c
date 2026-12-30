/*
 * AetherOS SYS:System/aether-wayland — Linux programs (Wayland) in AetherOS windows.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 * A Wayland compositor whose output is the AetherOS display: every xdg_toplevel becomes an
 * AetherOS window with the 3.x frame and gadgets (server-side decorations), every xdg_popup a
 * borderless window beside its parent. Pixels come in wl_shm buffers and are copied into the
 * window's buffer; the mouse, the wheel and the keyboard (xkbcommon, the layout of Prefs/Input)
 * go to the program; the clipboard is AetherOS's (Amiga+C / Amiga+V across both worlds).
 *
 *   aether-wayland        socket: $XDG_RUNTIME_DIR/wayland-0 (default /run/aether/xdg)
 */
#define _GNU_SOURCE
#include <aether/dos.h>
#include <aether/intuition.h>

#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <wayland-server.h>
#include <xkbcommon/xkbcommon.h>

#include "comp.h"
#include "xdg-shell-protocol.h"
#include "xdg-decoration-unstable-v1-protocol.h"
#include "server-decoration-protocol.h"

#define TITLE_MAX 128

struct wl_display *display;
struct wl_event_loop *loop;
static int screen_w, screen_h;

enum { ROLE_NONE, ROLE_TOPLEVEL, ROLE_POPUP, ROLE_CURSOR, ROLE_SUB };

struct surface
{
    struct wl_resource *res;
    struct wl_resource *pending;        /* the attached buffer, until commit */
    int    attached;
    int    dmg_x0, dmg_y0, dmg_x1, dmg_y1;
    struct wl_list frames;              /* wl_callback resources */
    int    role;
    struct xdgsurf *xdg;
    struct xwin *xw;                    /* an X window (Xwayland) */
    struct wl_list link;
};

struct xdgsurf
{
    struct wl_resource *res;
    struct surface *s;
    struct toplevel *top;
    struct popup *pop;
    int    gx, gy, gw, gh, has_geom;    /* the window geometry (inside the buffer: no shadows) */
    int    configured;
    uint32_t serial;
};

struct toplevel
{
    struct wl_resource *res;
    struct xdgsurf *x;
    struct AWindow *win;
    char   title[TITLE_MAX];
    char   app_id[64];
    int    activated;
    int    want_w, want_h;              /* the size asked of the program after a resize */
    struct wl_list link;
};

struct positioner
{
    int w, h, ax, ay, aw, ah, ox, oy;
    uint32_t anchor, gravity;
};

struct popup
{
    struct wl_resource *res;
    struct xdgsurf *x, *parent;
    struct AWindow *win;
    struct positioner pos;
    int    px, py;                      /* where, inside the parent's surface */
};

static struct wl_list surfaces, toplevels;
static struct wl_list pointers, keyboards, data_devices;
static struct surface *kbd_focus, *ptr_focus;
static struct xkb_context *xkb;
static struct xkb_keymap *keymap;
static struct xkb_state *kstate;
static int keymap_fd = -1;
static size_t keymap_size;
static int repeat_rate = 25, repeat_delay = 400;

static uint32_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

static void destroy_resource(struct wl_client *c, struct wl_resource *r)
{
    wl_resource_destroy(r);
}

/* ------------------------------------------------------------------ windows of AetherOS */

static struct surface *surface_of_window(struct AWindow *w)
{
    struct surface *s;
    wl_list_for_each(s, &surfaces, link)
    {
        if (s->xdg && ((s->xdg->top && s->xdg->top->win == w) || (s->xdg->pop && s->xdg->pop->win == w)))
            return s;
        if (s->xw && xwm_window(s->xw) == w)
            return s;
    }
    return NULL;
}

static struct AWindow *window_of(struct surface *s)
{
    if (s && s->xw)
        return xwm_window(s->xw);
    if (!s || !s->xdg)
        return NULL;
    return s->xdg->top ? s->xdg->top->win : s->xdg->pop ? s->xdg->pop->win : NULL;
}

/* copy a committed wl_shm buffer into the window (the geometry part), blending alpha over grey */
static void copy_buffer(struct surface *s, struct wl_shm_buffer *b)
{
    struct AWindow *w = window_of(s);
    struct xdgsurf *x = s->xdg;
    int bw = wl_shm_buffer_get_width(b), bh = wl_shm_buffer_get_height(b);
    int stride = wl_shm_buffer_get_stride(b) / 4;
    uint32_t fmt = wl_shm_buffer_get_format(b);
    int geom = x && x->has_geom;
    int gx = geom ? x->gx : 0, gy = geom ? x->gy : 0;
    int gw = geom ? x->gw : bw, gh = geom ? x->gh : bh;
    if (gx + gw > bw) gw = bw - gx;
    if (gy + gh > bh) gh = bh - gy;
    if (gw <= 0 || gh <= 0)
        return;
    if (!w)
        return;
    if (w->Width != gw || w->Height != gh)
    {
        /* the program chose its size: the window follows */
        if (aeth_size_window(w, gw, gh) < 0)
            return;
    }
    wl_shm_buffer_begin_access(b);
    const uint32_t *src = wl_shm_buffer_get_data(b);
    uint32_t *dst = w->rp.pixels;
    for (int y = 0; y < gh; y++)
    {
        const uint32_t *sr = src + (size_t)(gy + y) * stride + gx;
        uint32_t *dr = dst + (size_t)y * w->rp.stride;
        if (fmt == WL_SHM_FORMAT_XRGB8888 || s->xw)
            for (int k = 0; k < gw; k++)
                dr[k] = sr[k] & 0xFFFFFF;
        else
            for (int k = 0; k < gw; k++)
            {
                uint32_t c = sr[k], a = c >> 24;
                if (a == 255)
                    dr[k] = c & 0xFFFFFF;
                else
                {
                    /* premultiplied alpha over the Workbench grey */
                    uint32_t bg = PEN_BACKGROUND, ia = 255 - a;
                    uint32_t r = ((c >> 16) & 255) + (((bg >> 16) & 255) * ia) / 255;
                    uint32_t g = ((c >> 8) & 255) + (((bg >> 8) & 255) * ia) / 255;
                    uint32_t bl = (c & 255) + ((bg & 255) * ia) / 255;
                    dr[k] = (r > 255 ? 255 : r) << 16 | (g > 255 ? 255 : g) << 8 | (bl > 255 ? 255 : bl);
                }
            }
    }
    wl_shm_buffer_end_access(b);
    /* only what changed is shown again */
    int x0 = s->dmg_x0 - gx, y0 = s->dmg_y0 - gy, x1 = s->dmg_x1 - gx, y1 = s->dmg_y1 - gy;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > gw) x1 = gw;
    if (y1 > gh) y1 = gh;
    if (x1 > x0 && y1 > y0)
        aeth_refresh_window(w, x0, y0, x1 - x0, y1 - y0);
}

/* ------------------------------------------------------------------ input to the programs */

static void send_modifiers(struct wl_resource *k, uint32_t serial)
{
    if (!kstate)
        return;
    wl_keyboard_send_modifiers(k, serial, xkb_state_serialize_mods(kstate, XKB_STATE_MODS_DEPRESSED),
                               xkb_state_serialize_mods(kstate, XKB_STATE_MODS_LATCHED),
                               xkb_state_serialize_mods(kstate, XKB_STATE_MODS_LOCKED),
                               xkb_state_serialize_layout(kstate, XKB_STATE_LAYOUT_EFFECTIVE));
}

static void keyboard_focus(struct surface *s)
{
    if (s == kbd_focus)
        return;
    uint32_t serial = wl_display_next_serial(display);
    struct wl_resource *k;
    if (kbd_focus)
        wl_resource_for_each(k, &keyboards)
            if (wl_resource_get_client(k) == wl_resource_get_client(kbd_focus->res))
                wl_keyboard_send_leave(k, serial, kbd_focus->res);
    kbd_focus = s;
    if (!s)
        return;
    struct wl_array keys;
    wl_array_init(&keys);
    wl_resource_for_each(k, &keyboards)
        if (wl_resource_get_client(k) == wl_resource_get_client(s->res))
        {
            wl_keyboard_send_enter(k, serial, s->res, &keys);
            send_modifiers(k, serial);
        }
    wl_array_release(&keys);
}

static void pointer_frame(struct wl_resource *p)
{
    if (wl_resource_get_version(p) >= WL_POINTER_FRAME_SINCE_VERSION)
        wl_pointer_send_frame(p);
}

static void pointer_at(struct surface *s, int x, int y)
{
    wl_fixed_t fx = wl_fixed_from_int(x), fy = wl_fixed_from_int(y);
    struct wl_resource *p;
    if (s != ptr_focus)
    {
        uint32_t serial = wl_display_next_serial(display);
        if (ptr_focus)
            wl_resource_for_each(p, &pointers)
                if (wl_resource_get_client(p) == wl_resource_get_client(ptr_focus->res))
                {
                    wl_pointer_send_leave(p, serial, ptr_focus->res);
                    pointer_frame(p);
                }
        ptr_focus = s;
        if (s)
            wl_resource_for_each(p, &pointers)
                if (wl_resource_get_client(p) == wl_resource_get_client(s->res))
                {
                    wl_pointer_send_enter(p, serial, s->res, fx, fy);
                    pointer_frame(p);
                }
        return;
    }
    if (s)
        wl_resource_for_each(p, &pointers)
            if (wl_resource_get_client(p) == wl_resource_get_client(s->res))
            {
                wl_pointer_send_motion(p, now_ms(), fx, fy);
                pointer_frame(p);
            }
}

static void toplevel_configure(struct toplevel *t, int w, int h)
{
    struct wl_array states;
    wl_array_init(&states);
    if (t->activated)
    {
        uint32_t *st = wl_array_add(&states, sizeof(uint32_t));
        *st = XDG_TOPLEVEL_STATE_ACTIVATED;
    }
    xdg_toplevel_send_configure(t->res, w, h, &states);
    wl_array_release(&states);
    t->x->serial = wl_display_next_serial(display);
    xdg_surface_send_configure(t->x->res, t->x->serial);
}

static void handle_message(struct AIntuiMessage *m)
{
    struct surface *s = surface_of_window(m->IDCMPWindow);
    if (!s)
        return;
    struct xdgsurf *x = s->xdg;
    int gx = x && x->has_geom ? x->gx : 0, gy = x && x->has_geom ? x->gy : 0;
    if (s->xw)
    {
        /* the window itself (close, size, place, focus) is the X window manager's */
        xwm_message(s->xw, m);
        if (m->Class == IDCMP_ACTIVEWINDOW)
            keyboard_focus(s);
        if (m->Class != IDCMP_MOUSEMOVE && m->Class != IDCMP_MOUSEBUTTONS && m->Class != IDCMP_RAWKEY)
            return;
    }
    struct wl_resource *r;
    switch (m->Class)
    {
    case IDCMP_CLOSEWINDOW:
        if (x && x->top)
            xdg_toplevel_send_close(x->top->res);
        break;
    case IDCMP_NEWSIZE:
        /* the user sized the window: the program draws itself at that size */
        if (x->top)
        {
            x->top->want_w = m->IDCMPWindow->Width;
            x->top->want_h = m->IDCMPWindow->Height;
            toplevel_configure(x->top, x->top->want_w, x->top->want_h);
        }
        break;
    case IDCMP_ACTIVEWINDOW:
        if (x->top)
        {
            x->top->activated = 1;
            toplevel_configure(x->top, 0, 0);
        }
        keyboard_focus(s);
        break;
    case IDCMP_INACTIVEWINDOW:
        if (x->top)
        {
            x->top->activated = 0;
            toplevel_configure(x->top, 0, 0);
        }
        if (x->pop)
            xdg_popup_send_popup_done(x->pop->res);
        if (kbd_focus == s)
            keyboard_focus(NULL);
        break;
    case IDCMP_MOUSEMOVE:
        pointer_at(s, m->MouseX + gx, m->MouseY + gy);
        break;
    case IDCMP_MOUSEBUTTONS:
    {
        pointer_at(s, m->MouseX + gx, m->MouseY + gy);
        uint32_t btn, state;
        switch (m->Code)
        {
        case SELECTDOWN: btn = BTN_LEFT; state = WL_POINTER_BUTTON_STATE_PRESSED; break;
        case SELECTUP: btn = BTN_LEFT; state = WL_POINTER_BUTTON_STATE_RELEASED; break;
        case MENUDOWN: btn = BTN_RIGHT; state = WL_POINTER_BUTTON_STATE_PRESSED; break;
        case MENUUP: btn = BTN_RIGHT; state = WL_POINTER_BUTTON_STATE_RELEASED; break;
        case MIDDLEDOWN: btn = BTN_MIDDLE; state = WL_POINTER_BUTTON_STATE_PRESSED; break;
        case MIDDLEUP: btn = BTN_MIDDLE; state = WL_POINTER_BUTTON_STATE_RELEASED; break;
        default: return;
        }
        uint32_t serial = wl_display_next_serial(display);
        wl_resource_for_each(r, &pointers)
            if (wl_resource_get_client(r) == wl_resource_get_client(s->res))
            {
                wl_pointer_send_button(r, serial, now_ms(), btn, state);
                pointer_frame(r);
            }
        break;
    }
    case IDCMP_RAWKEY:
    {
        uint32_t code = m->Code & ~IEQUALIFIER_RELEASE;
        int down = !(m->Code & IEQUALIFIER_RELEASE);
        if (code == NM_WHEEL_UP || code == NM_WHEEL_DOWN)
        {
            if (!down)
                break;
            wl_resource_for_each(r, &pointers)
                if (wl_resource_get_client(r) == wl_resource_get_client(s->res))
                {
                    if (wl_resource_get_version(r) >= WL_POINTER_AXIS_SOURCE_SINCE_VERSION)
                        wl_pointer_send_axis_source(r, WL_POINTER_AXIS_SOURCE_WHEEL);
                    if (wl_resource_get_version(r) >= WL_POINTER_AXIS_DISCRETE_SINCE_VERSION)
                        wl_pointer_send_axis_discrete(r, WL_POINTER_AXIS_VERTICAL_SCROLL, code == NM_WHEEL_UP ? -1 : 1);
                    wl_pointer_send_axis(r, now_ms(), WL_POINTER_AXIS_VERTICAL_SCROLL,
                                         wl_fixed_from_int(code == NM_WHEEL_UP ? -10 : 10));
                    pointer_frame(r);
                }
            break;
        }
        /* the program repeats keys itself (repeat_info): the display's repeats are not passed on */
        if (m->Qualifier & IEQUALIFIER_REPEAT)
            break;
        if (kbd_focus != s)
            keyboard_focus(s);
        if (kstate)
            xkb_state_update_key(kstate, code + 8, down ? XKB_KEY_DOWN : XKB_KEY_UP);
        uint32_t serial = wl_display_next_serial(display);
        wl_resource_for_each(r, &keyboards)
            if (wl_resource_get_client(r) == wl_resource_get_client(s->res))
            {
                wl_keyboard_send_key(r, serial, now_ms(), code,
                                     down ? WL_KEYBOARD_KEY_STATE_PRESSED : WL_KEYBOARD_KEY_STATE_RELEASED);
                send_modifiers(r, serial);
            }
        break;
    }
    }
}

static int intuition_ready(int fd, uint32_t mask, void *data)
{
    if (mask & (WL_EVENT_HANGUP | WL_EVENT_ERROR))
    {
        wl_display_terminate(display);
        return 0;
    }
    struct AIntuiMessage *m;
    while ((m = aeth_get_imsg()))
        handle_message(m);
    return 0;
}

/* ------------------------------------------------------------------ the keymap */

static void keymap_load(void)
{
    char layout[64] = "pl", variant[64] = "", line[256], host[AETHER_PATH_MAX];
    FILE *f = NULL;
    if (aeth_resolve("ENV:Sys/keyboard.prefs", ARF_EXISTING, host, sizeof(host)) == 0)
        f = fopen(host, "r");
    while (f && fgets(line, sizeof(line), f))
    {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "layout=", 7)) snprintf(layout, sizeof(layout), "%s", line + 7);
        else if (!strncmp(line, "variant=", 8)) snprintf(variant, sizeof(variant), "%s", line + 8);
        else if (!strncmp(line, "repeat_rate=", 12)) repeat_rate = atoi(line + 12);
        else if (!strncmp(line, "repeat_delay=", 13)) repeat_delay = atoi(line + 13);
    }
    if (f)
        fclose(f);
    int ours = aeth_resolve("DEVS:Keymaps/xkb", ARF_EXISTING, host, sizeof(host)) == 0;
    xkb = xkb_context_new(ours ? XKB_CONTEXT_NO_DEFAULT_INCLUDES : XKB_CONTEXT_NO_FLAGS);
    if (ours)
        xkb_context_include_path_append(xkb, host);
    struct xkb_rule_names names = { .rules = "evdev", .model = "pc105", .layout = layout,
                                    .variant = variant[0] ? variant : NULL };
    keymap = xkb_keymap_new_from_names(xkb, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    if (!keymap)
        return;
    kstate = xkb_state_new(keymap);
    char *text = xkb_keymap_get_as_string(keymap, XKB_KEYMAP_FORMAT_TEXT_V1);
    keymap_size = strlen(text) + 1;
    keymap_fd = memfd_create("aether-keymap", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (keymap_fd >= 0 && write(keymap_fd, text, keymap_size) == (ssize_t)keymap_size)
        fcntl(keymap_fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE | F_SEAL_SEAL);
    free(text);
}

/* ------------------------------------------------------------------ wl_seat */

static void unlink_resource(struct wl_resource *r)
{
    wl_list_remove(wl_resource_get_link(r));
}

static void pointer_set_cursor(struct wl_client *c, struct wl_resource *r, uint32_t serial,
                               struct wl_resource *surf, int32_t hx, int32_t hy)
{
    /* the AetherOS pointer stays (a cursor surface is ignored) */
    if (surf)
    {
        struct surface *s = wl_resource_get_user_data(surf);
        s->role = ROLE_CURSOR;
    }
}

static const struct wl_pointer_interface pointer_impl = { pointer_set_cursor, destroy_resource };
static const struct wl_keyboard_interface keyboard_impl = { destroy_resource };

static void seat_get_pointer(struct wl_client *c, struct wl_resource *seat, uint32_t id)
{
    struct wl_resource *r = wl_resource_create(c, &wl_pointer_interface, wl_resource_get_version(seat), id);
    wl_resource_set_implementation(r, &pointer_impl, NULL, unlink_resource);
    wl_list_insert(&pointers, wl_resource_get_link(r));
}

static void seat_get_keyboard(struct wl_client *c, struct wl_resource *seat, uint32_t id)
{
    struct wl_resource *r = wl_resource_create(c, &wl_keyboard_interface, wl_resource_get_version(seat), id);
    wl_resource_set_implementation(r, &keyboard_impl, NULL, unlink_resource);
    wl_list_insert(&keyboards, wl_resource_get_link(r));
    if (keymap_fd >= 0)
        wl_keyboard_send_keymap(r, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, keymap_fd, (uint32_t)keymap_size);
    if (wl_resource_get_version(r) >= WL_KEYBOARD_REPEAT_INFO_SINCE_VERSION)
        wl_keyboard_send_repeat_info(r, repeat_rate, repeat_delay);
    /* the window of this program that is active already */
    if (kbd_focus && wl_resource_get_client(kbd_focus->res) == c)
    {
        struct wl_array keys;
        wl_array_init(&keys);
        uint32_t serial = wl_display_next_serial(display);
        wl_keyboard_send_enter(r, serial, kbd_focus->res, &keys);
        send_modifiers(r, serial);
        wl_array_release(&keys);
    }
}

static void seat_get_touch(struct wl_client *c, struct wl_resource *seat, uint32_t id)
{
    wl_resource_post_error(seat, WL_SEAT_ERROR_MISSING_CAPABILITY, "no touch");
}

static const struct wl_seat_interface seat_impl = { seat_get_pointer, seat_get_keyboard, seat_get_touch, destroy_resource };

static void bind_seat(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
    struct wl_resource *r = wl_resource_create(c, &wl_seat_interface, (int)version, id);
    wl_resource_set_implementation(r, &seat_impl, NULL, NULL);
    wl_seat_send_capabilities(r, WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD);
    if (version >= WL_SEAT_NAME_SINCE_VERSION)
        wl_seat_send_name(r, "seat0");
}

/* ------------------------------------------------------------------ wl_output */

static const struct wl_output_interface output_impl = { destroy_resource };

static void bind_output(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
    struct wl_resource *r = wl_resource_create(c, &wl_output_interface, (int)version, id);
    wl_resource_set_implementation(r, &output_impl, NULL, NULL);
    wl_output_send_geometry(r, 0, 0, 0, 0, WL_OUTPUT_SUBPIXEL_UNKNOWN, "AetherOS", "Workbench", WL_OUTPUT_TRANSFORM_NORMAL);
    wl_output_send_mode(r, WL_OUTPUT_MODE_CURRENT | WL_OUTPUT_MODE_PREFERRED, screen_w, screen_h, 60000);
    if (version >= WL_OUTPUT_SCALE_SINCE_VERSION)
        wl_output_send_scale(r, 1);
    if (version >= WL_OUTPUT_NAME_SINCE_VERSION)
        wl_output_send_name(r, "Workbench");
    if (version >= WL_OUTPUT_DONE_SINCE_VERSION)
        wl_output_send_done(r);
}

/* ------------------------------------------------------------------ wl_surface, wl_compositor */

static void surface_attach(struct wl_client *c, struct wl_resource *r, struct wl_resource *buffer, int32_t x, int32_t y)
{
    struct surface *s = wl_resource_get_user_data(r);
    s->pending = buffer;
    s->attached = 1;
}

static void surface_damage(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h)
{
    struct surface *s = wl_resource_get_user_data(r);
    if (s->dmg_x1 <= s->dmg_x0)
    {
        s->dmg_x0 = x; s->dmg_y0 = y; s->dmg_x1 = x + w; s->dmg_y1 = y + h;
        return;
    }
    if (x < s->dmg_x0) s->dmg_x0 = x;
    if (y < s->dmg_y0) s->dmg_y0 = y;
    if (x + w > s->dmg_x1) s->dmg_x1 = x + w;
    if (y + h > s->dmg_y1) s->dmg_y1 = y + h;
}

static void callback_gone(struct wl_resource *r)
{
    wl_list_remove(wl_resource_get_link(r));
}

static void surface_frame(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct surface *s = wl_resource_get_user_data(r);
    struct wl_resource *cb = wl_resource_create(c, &wl_callback_interface, 1, id);
    wl_resource_set_implementation(cb, NULL, NULL, callback_gone);
    wl_list_insert(s->frames.prev, wl_resource_get_link(cb));
}

static void surface_noop_region(struct wl_client *c, struct wl_resource *r, struct wl_resource *region) {}

static void create_window(struct surface *s, int w, int h);

static void surface_commit(struct wl_client *c, struct wl_resource *r)
{
    struct surface *s = wl_resource_get_user_data(r);
    struct xdgsurf *x = s->xdg;
    /* the first commit of an xdg surface: the program learns it may draw */
    if (x && !x->configured)
    {
        x->configured = 1;
        if (x->top)
            toplevel_configure(x->top, 0, 0);
        else if (x->pop)
        {
            xdg_popup_send_configure(x->pop->res, x->pop->px, x->pop->py, x->pop->pos.w, x->pop->pos.h);
            x->serial = wl_display_next_serial(display);
            xdg_surface_send_configure(x->res, x->serial);
        }
    }
    if (s->attached)
    {
        s->attached = 0;
        struct wl_shm_buffer *b = s->pending ? wl_shm_buffer_get(s->pending) : NULL;
        if (b && s->xw)
        {
            int bw = wl_shm_buffer_get_width(b), bh = wl_shm_buffer_get_height(b);
            if (xwm_window_for(s->xw, bw, bh))
            {
                if (s->dmg_x1 <= s->dmg_x0)
                    surface_damage(c, r, 0, 0, bw, bh);
                copy_buffer(s, b);
            }
        }
        else if (b && x && (x->top || x->pop))
        {
            int bw = wl_shm_buffer_get_width(b), bh = wl_shm_buffer_get_height(b);
            if (!window_of(s))
                create_window(s, x->has_geom ? x->gw : bw, x->has_geom ? x->gh : bh);
            if (s->dmg_x1 <= s->dmg_x0)
                surface_damage(c, r, 0, 0, bw, bh);
            copy_buffer(s, b);
        }
        else if (!s->pending && x && x->top && x->top->win)
        {
            /* a NULL buffer: the window is unmapped */
            aeth_close_window(x->top->win);
            x->top->win = NULL;
            x->configured = 0;
        }
        /* copied: the program may reuse the buffer */
        if (s->pending)
            wl_buffer_send_release(s->pending);
        s->pending = NULL;
    }
    s->dmg_x0 = s->dmg_y0 = s->dmg_x1 = s->dmg_y1 = 0;
    struct wl_resource *cb, *tmp;
    wl_resource_for_each_safe(cb, tmp, &s->frames)
    {
        wl_callback_send_done(cb, now_ms());
        wl_resource_destroy(cb);
    }
}

static void surface_set_transform(struct wl_client *c, struct wl_resource *r, int32_t t) {}
static void surface_set_scale(struct wl_client *c, struct wl_resource *r, int32_t s) {}
static void surface_damage_buffer(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h)
{
    surface_damage(c, r, x, y, w, h);
}
static void surface_offset(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y) {}

static const struct wl_surface_interface surface_impl = {
    destroy_resource, surface_attach, surface_damage, surface_frame, surface_noop_region, surface_noop_region,
    surface_commit, surface_set_transform, surface_set_scale, surface_damage_buffer, surface_offset,
};

static void surface_gone(struct wl_resource *r)
{
    struct surface *s = wl_resource_get_user_data(r);
    if (kbd_focus == s) kbd_focus = NULL;
    if (ptr_focus == s) ptr_focus = NULL;
    struct wl_resource *cb, *tmp;
    wl_resource_for_each_safe(cb, tmp, &s->frames)
        wl_resource_destroy(cb);
    if (s->xdg)
        s->xdg->s = NULL;
    if (s->xw)
        xwm_surface_gone(s->xw);
    wl_list_remove(&s->link);
    free(s);
}

static void compositor_create_surface(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct surface *s = calloc(1, sizeof(*s));
    s->res = wl_resource_create(c, &wl_surface_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(s->res, &surface_impl, s, surface_gone);
    wl_list_init(&s->frames);
    wl_list_insert(&surfaces, &s->link);
    if (xwm_is_xwayland(c))
        xwm_surface_created(c, s->res);
}

static void region_add(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h) {}
static const struct wl_region_interface region_impl = { destroy_resource, region_add, region_add };

static void compositor_create_region(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct wl_resource *reg = wl_resource_create(c, &wl_region_interface, 1, id);
    wl_resource_set_implementation(reg, &region_impl, NULL, NULL);
}

static const struct wl_compositor_interface compositor_impl = { compositor_create_surface, compositor_create_region };

static void bind_compositor(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
    struct wl_resource *r = wl_resource_create(c, &wl_compositor_interface, (int)version, id);
    wl_resource_set_implementation(r, &compositor_impl, NULL, NULL);
}

/* subsurfaces: accepted, not drawn yet (programs with them still work, missing those parts) */
static void sub_set_position(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y) {}
static void sub_place(struct wl_client *c, struct wl_resource *r, struct wl_resource *s) {}
static void sub_noop(struct wl_client *c, struct wl_resource *r) {}
static const struct wl_subsurface_interface subsurface_impl = { destroy_resource, sub_set_position, sub_place, sub_place, sub_noop, sub_noop };

static void subcomp_get(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *surf, struct wl_resource *parent)
{
    struct wl_resource *s = wl_resource_create(c, &wl_subsurface_interface, 1, id);
    wl_resource_set_implementation(s, &subsurface_impl, NULL, NULL);
    ((struct surface *)wl_resource_get_user_data(surf))->role = ROLE_SUB;
}

static const struct wl_subcompositor_interface subcompositor_impl = { destroy_resource, subcomp_get };

static void bind_subcompositor(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
    struct wl_resource *r = wl_resource_create(c, &wl_subcompositor_interface, 1, id);
    wl_resource_set_implementation(r, &subcompositor_impl, NULL, NULL);
}

/* ------------------------------------------------------------------ xdg-shell */

static void create_window(struct surface *s, int w, int h)
{
    struct xdgsurf *x = s->xdg;
    uint32_t idcmp = IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_RAWKEY | IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE |
                     IDCMP_ACTIVEWINDOW | IDCMP_INACTIVEWINDOW;
    if (x->top)
    {
        x->top->win = aeth_open_window(-1, -1, w, h, x->top->title[0] ? x->top->title : x->top->app_id,
                                       WFLG_STANDARD | WFLG_REPORTMOUSE, idcmp);
        if (x->top->win)
            x->top->activated = 1;
    }
    else if (x->pop && x->pop->parent && window_of(x->pop->parent->s))
    {
        struct xdgsurf *p = x->pop->parent;
        int pgx = p->has_geom ? p->gx : 0, pgy = p->has_geom ? p->gy : 0;
        x->pop->win = aeth_open_popup(window_of(p->s), x->pop->px - pgx, x->pop->py - pgy, w, h, idcmp);
    }
    struct AWindow *win = window_of(s);
    if (win)
    {
        struct ARastPort *rp = &win->rp;
        rp->apen = PEN_BACKGROUND;
        aeth_rect_fill(rp, 0, 0, win->Width - 1, win->Height - 1);
    }
}

static void toplevel_set_title(struct wl_client *c, struct wl_resource *r, const char *title)
{
    struct toplevel *t = wl_resource_get_user_data(r);
    snprintf(t->title, sizeof(t->title), "%s", title);
    if (t->win)
        aeth_set_window_title(t->win, t->title);
}

static void toplevel_set_app_id(struct wl_client *c, struct wl_resource *r, const char *id)
{
    struct toplevel *t = wl_resource_get_user_data(r);
    snprintf(t->app_id, sizeof(t->app_id), "%s", id);
}

static void toplevel_noop_parent(struct wl_client *c, struct wl_resource *r, struct wl_resource *p) {}
static void toplevel_show_menu(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t serial, int32_t x, int32_t y) {}
static void toplevel_move(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t serial) {}
static void toplevel_resize(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t serial, uint32_t edges) {}
static void toplevel_size(struct wl_client *c, struct wl_resource *r, int32_t w, int32_t h) {}
static void toplevel_noop(struct wl_client *c, struct wl_resource *r) {}
static void toplevel_set_fullscreen(struct wl_client *c, struct wl_resource *r, struct wl_resource *o) {}

static void toplevel_set_minimized(struct wl_client *c, struct wl_resource *r)
{
    /* as the depth gadget: to the back */
}

static const struct xdg_toplevel_interface toplevel_impl = {
    destroy_resource, toplevel_noop_parent, toplevel_set_title, toplevel_set_app_id, toplevel_show_menu,
    toplevel_move, toplevel_resize, toplevel_size, toplevel_size, toplevel_noop, toplevel_noop,
    toplevel_set_fullscreen, toplevel_noop, toplevel_set_minimized,
};

static void toplevel_gone(struct wl_resource *r)
{
    struct toplevel *t = wl_resource_get_user_data(r);
    if (t->win)
        aeth_close_window(t->win);
    if (t->x)
        t->x->top = NULL;
    wl_list_remove(&t->link);
    free(t);
}

static void popup_grab(struct wl_client *c, struct wl_resource *r, struct wl_resource *seat, uint32_t serial) {}
static void popup_reposition(struct wl_client *c, struct wl_resource *r, struct wl_resource *pos, uint32_t token) {}
static const struct xdg_popup_interface popup_impl = { destroy_resource, popup_grab, popup_reposition };

static void popup_gone(struct wl_resource *r)
{
    struct popup *p = wl_resource_get_user_data(r);
    if (p->win)
        aeth_close_window(p->win);
    if (p->x)
        p->x->pop = NULL;
    free(p);
}

static void xdg_surface_get_toplevel(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct xdgsurf *x = wl_resource_get_user_data(r);
    struct toplevel *t = calloc(1, sizeof(*t));
    t->x = x;
    t->res = wl_resource_create(c, &xdg_toplevel_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(t->res, &toplevel_impl, t, toplevel_gone);
    x->top = t;
    if (x->s)
        x->s->role = ROLE_TOPLEVEL;
    wl_list_insert(&toplevels, &t->link);
}

/* where the popup goes: the anchor point of the anchor rectangle, then the gravity */
static void place_popup(struct popup *p)
{
    struct positioner *q = &p->pos;
    int ax = q->ax + q->aw / 2, ay = q->ay + q->ah / 2;
    switch (q->anchor)
    {
    case XDG_POSITIONER_ANCHOR_TOP: ay = q->ay; break;
    case XDG_POSITIONER_ANCHOR_BOTTOM: ay = q->ay + q->ah; break;
    case XDG_POSITIONER_ANCHOR_LEFT: ax = q->ax; break;
    case XDG_POSITIONER_ANCHOR_RIGHT: ax = q->ax + q->aw; break;
    case XDG_POSITIONER_ANCHOR_TOP_LEFT: ax = q->ax; ay = q->ay; break;
    case XDG_POSITIONER_ANCHOR_BOTTOM_LEFT: ax = q->ax; ay = q->ay + q->ah; break;
    case XDG_POSITIONER_ANCHOR_TOP_RIGHT: ax = q->ax + q->aw; ay = q->ay; break;
    case XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT: ax = q->ax + q->aw; ay = q->ay + q->ah; break;
    }
    int x = ax - q->w / 2, y = ay - q->h / 2;
    switch (q->gravity)
    {
    case XDG_POSITIONER_GRAVITY_TOP: y = ay - q->h; break;
    case XDG_POSITIONER_GRAVITY_BOTTOM: y = ay; break;
    case XDG_POSITIONER_GRAVITY_LEFT: x = ax - q->w; break;
    case XDG_POSITIONER_GRAVITY_RIGHT: x = ax; break;
    case XDG_POSITIONER_GRAVITY_TOP_LEFT: x = ax - q->w; y = ay - q->h; break;
    case XDG_POSITIONER_GRAVITY_BOTTOM_LEFT: x = ax - q->w; y = ay; break;
    case XDG_POSITIONER_GRAVITY_TOP_RIGHT: x = ax; y = ay - q->h; break;
    case XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT: x = ax; y = ay; break;
    }
    p->px = x + q->ox;
    p->py = y + q->oy;
}

static void xdg_surface_get_popup(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *parent,
                                  struct wl_resource *positioner)
{
    struct xdgsurf *x = wl_resource_get_user_data(r);
    struct popup *p = calloc(1, sizeof(*p));
    p->x = x;
    p->parent = parent ? wl_resource_get_user_data(parent) : NULL;
    p->pos = *(struct positioner *)wl_resource_get_user_data(positioner);
    place_popup(p);
    p->res = wl_resource_create(c, &xdg_popup_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(p->res, &popup_impl, p, popup_gone);
    x->pop = p;
    if (x->s)
        x->s->role = ROLE_POPUP;
}

static void xdg_surface_set_geometry(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h)
{
    struct xdgsurf *xs = wl_resource_get_user_data(r);
    xs->gx = x; xs->gy = y; xs->gw = w; xs->gh = h;
    xs->has_geom = w > 0 && h > 0;
}

static void xdg_surface_ack(struct wl_client *c, struct wl_resource *r, uint32_t serial) {}

static const struct xdg_surface_interface xdg_surface_impl = {
    destroy_resource, xdg_surface_get_toplevel, xdg_surface_get_popup, xdg_surface_set_geometry, xdg_surface_ack,
};

static void xdg_surface_gone(struct wl_resource *r)
{
    struct xdgsurf *x = wl_resource_get_user_data(r);
    if (x->s)
        x->s->xdg = NULL;
    free(x);
}

static void wm_create_positioner(struct wl_client *c, struct wl_resource *r, uint32_t id);

static void wm_get_xdg_surface(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *surf)
{
    struct xdgsurf *x = calloc(1, sizeof(*x));
    x->s = wl_resource_get_user_data(surf);
    x->s->xdg = x;
    x->res = wl_resource_create(c, &xdg_surface_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(x->res, &xdg_surface_impl, x, xdg_surface_gone);
}

static void wm_pong(struct wl_client *c, struct wl_resource *r, uint32_t serial) {}

static const struct xdg_wm_base_interface wm_impl = { destroy_resource, wm_create_positioner, wm_get_xdg_surface, wm_pong };

/* positioner */
static void pos_size(struct wl_client *c, struct wl_resource *r, int32_t w, int32_t h)
{
    struct positioner *p = wl_resource_get_user_data(r); p->w = w; p->h = h;
}
static void pos_anchor_rect(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y, int32_t w, int32_t h)
{
    struct positioner *p = wl_resource_get_user_data(r); p->ax = x; p->ay = y; p->aw = w; p->ah = h;
}
static void pos_anchor(struct wl_client *c, struct wl_resource *r, uint32_t a) { ((struct positioner *)wl_resource_get_user_data(r))->anchor = a; }
static void pos_gravity(struct wl_client *c, struct wl_resource *r, uint32_t g) { ((struct positioner *)wl_resource_get_user_data(r))->gravity = g; }
static void pos_constraint(struct wl_client *c, struct wl_resource *r, uint32_t a) {}
static void pos_offset(struct wl_client *c, struct wl_resource *r, int32_t x, int32_t y)
{
    struct positioner *p = wl_resource_get_user_data(r); p->ox = x; p->oy = y;
}
static void pos_reactive(struct wl_client *c, struct wl_resource *r) {}
static void pos_parent_size(struct wl_client *c, struct wl_resource *r, int32_t w, int32_t h) {}
static void pos_parent_configure(struct wl_client *c, struct wl_resource *r, uint32_t s) {}

static const struct xdg_positioner_interface positioner_impl = {
    destroy_resource, pos_size, pos_anchor_rect, pos_anchor, pos_gravity, pos_constraint, pos_offset, pos_reactive,
    pos_parent_size, pos_parent_configure,
};

static void positioner_gone(struct wl_resource *r) { free(wl_resource_get_user_data(r)); }

static void wm_create_positioner(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct positioner *p = calloc(1, sizeof(*p));
    struct wl_resource *res = wl_resource_create(c, &xdg_positioner_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(res, &positioner_impl, p, positioner_gone);
}

static void bind_wm(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
    struct wl_resource *r = wl_resource_create(c, &xdg_wm_base_interface, (int)version, id);
    wl_resource_set_implementation(r, &wm_impl, NULL, NULL);
}

/* xdg-decoration: always the AetherOS frame */
static void deco_set_mode(struct wl_client *c, struct wl_resource *r, uint32_t mode)
{
    zxdg_toplevel_decoration_v1_send_configure(r, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
}
static void deco_unset_mode(struct wl_client *c, struct wl_resource *r)
{
    zxdg_toplevel_decoration_v1_send_configure(r, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
}
static const struct zxdg_toplevel_decoration_v1_interface deco_impl = { destroy_resource, deco_set_mode, deco_unset_mode };

static void deco_get(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *toplevel)
{
    struct wl_resource *d = wl_resource_create(c, &zxdg_toplevel_decoration_v1_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(d, &deco_impl, NULL, NULL);
    zxdg_toplevel_decoration_v1_send_configure(d, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
}

static const struct zxdg_decoration_manager_v1_interface decomgr_impl = { destroy_resource, deco_get };

/* KDE server decoration (GTK 3, Qt 5): the same answer — the frame is ours */
static void kde_release(struct wl_client *c, struct wl_resource *r)
{
    (void)c;
    wl_resource_destroy(r);
}
static void kde_request_mode(struct wl_client *c, struct wl_resource *r, uint32_t mode)
{
    (void)c; (void)mode;
    org_kde_kwin_server_decoration_send_mode(r, ORG_KDE_KWIN_SERVER_DECORATION_MODE_SERVER);
}
static const struct org_kde_kwin_server_decoration_interface kde_deco_impl = { kde_release, kde_request_mode };
static void kde_create(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *surface)
{
    (void)surface;
    struct wl_resource *d = wl_resource_create(c, &org_kde_kwin_server_decoration_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(d, &kde_deco_impl, NULL, NULL);
    org_kde_kwin_server_decoration_send_mode(d, ORG_KDE_KWIN_SERVER_DECORATION_MODE_SERVER);
}
static const struct org_kde_kwin_server_decoration_manager_interface kde_mgr_impl = { kde_create };
static void bind_kde_decoration(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
    (void)data;
    struct wl_resource *r = wl_resource_create(c, &org_kde_kwin_server_decoration_manager_interface, (int)version, id);
    wl_resource_set_implementation(r, &kde_mgr_impl, NULL, NULL);
    org_kde_kwin_server_decoration_manager_send_default_mode(r, ORG_KDE_KWIN_SERVER_DECORATION_MANAGER_MODE_SERVER);
}

static void bind_decoration(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
    struct wl_resource *r = wl_resource_create(c, &zxdg_decoration_manager_v1_interface, (int)version, id);
    wl_resource_set_implementation(r, &decomgr_impl, NULL, NULL);
}

/* ------------------------------------------------------------------ the clipboard */

struct source { struct wl_resource *res; int text; };

static void source_offer(struct wl_client *c, struct wl_resource *r, const char *mime)
{
    struct source *s = wl_resource_get_user_data(r);
    if (!strncmp(mime, "text/plain", 10) || !strcmp(mime, "UTF8_STRING") || !strcmp(mime, "TEXT") || !strcmp(mime, "STRING"))
        s->text = 1;
}
static void source_actions(struct wl_client *c, struct wl_resource *r, uint32_t a) {}
static const struct wl_data_source_interface source_impl = { source_offer, destroy_resource, source_actions };
static void source_gone(struct wl_resource *r) { free(wl_resource_get_user_data(r)); }

static void ddm_create_source(struct wl_client *c, struct wl_resource *r, uint32_t id)
{
    struct source *s = calloc(1, sizeof(*s));
    s->res = wl_resource_create(c, &wl_data_source_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(s->res, &source_impl, s, source_gone);
}

/* a selection set by a program: its text read through a pipe, then into the AetherOS clipboard */
struct reading { int fd; char *buf; size_t len, cap; struct wl_event_source *ev; };

static int clip_read(int fd, uint32_t mask, void *data)
{
    struct reading *rd = data;
    if (rd->len + 4096 > rd->cap)
        rd->buf = realloc(rd->buf, rd->cap = rd->cap * 2 + 4096);
    ssize_t n = read(fd, rd->buf + rd->len, rd->cap - rd->len);
    if (n > 0 && rd->len + (size_t)n < (size_t)16 << 20)
    {
        rd->len += (size_t)n;
        return 0;
    }
    if (n < 0 && errno == EAGAIN)
        return 0;
    if (rd->len)
        aeth_clip_set(rd->buf, rd->len);
    wl_event_source_remove(rd->ev);
    close(fd);
    free(rd->buf);
    free(rd);
    return 0;
}

static void dd_set_selection(struct wl_client *c, struct wl_resource *r, struct wl_resource *source, uint32_t serial)
{
    struct source *s = source ? wl_resource_get_user_data(source) : NULL;
    if (!s || !s->text)
        return;
    int p[2];
    if (pipe2(p, O_CLOEXEC | O_NONBLOCK) < 0)
        return;
    wl_data_source_send_send(s->res, "text/plain;charset=utf-8", p[1]);
    close(p[1]);
    struct reading *rd = calloc(1, sizeof(*rd));
    rd->fd = p[0];
    rd->ev = wl_event_loop_add_fd(loop, p[0], WL_EVENT_READABLE, clip_read, rd);
}

static void dd_start_drag(struct wl_client *c, struct wl_resource *r, struct wl_resource *src, struct wl_resource *origin,
                          struct wl_resource *icon, uint32_t serial) {}

static const struct wl_data_device_interface dd_impl = { dd_start_drag, dd_set_selection, destroy_resource };

/* our clipboard offered to a program (when its window gets the keyboard) */
static void offer_accept(struct wl_client *c, struct wl_resource *r, uint32_t serial, const char *mime) {}
static void offer_receive(struct wl_client *c, struct wl_resource *r, const char *mime, int32_t fd)
{
    size_t len;
    char *t = aeth_clip_get(&len);
    if (t)
    {
        /* small enough to write at once; a pipe holds 64 KB, more is written in a child */
        if (len <= 65536 || fork() != 0)
        {
            if (len <= 65536 && write(fd, t, len) < 0) { }
        }
        else
        {
            size_t off = 0;
            while (off < len)
            {
                ssize_t w = write(fd, t + off, len - off);
                if (w <= 0) break;
                off += (size_t)w;
            }
            _exit(0);
        }
        free(t);
    }
    close(fd);
}
static void offer_finish(struct wl_client *c, struct wl_resource *r) {}
static void offer_set_actions(struct wl_client *c, struct wl_resource *r, uint32_t a, uint32_t p) {}
static const struct wl_data_offer_interface offer_impl = { offer_accept, offer_receive, destroy_resource, offer_finish, offer_set_actions };

static void offer_clipboard(struct wl_client *client)
{
    struct wl_resource *dd;
    wl_resource_for_each(dd, &data_devices)
        if (wl_resource_get_client(dd) == client)
        {
            struct wl_resource *o = wl_resource_create(client, &wl_data_offer_interface, wl_resource_get_version(dd), 0);
            wl_resource_set_implementation(o, &offer_impl, NULL, NULL);
            wl_data_device_send_data_offer(dd, o);
            wl_data_offer_send_offer(o, "text/plain;charset=utf-8");
            wl_data_offer_send_offer(o, "text/plain");
            wl_data_offer_send_offer(o, "UTF8_STRING");
            wl_data_device_send_selection(dd, o);
        }
}

static void ddm_get_device(struct wl_client *c, struct wl_resource *r, uint32_t id, struct wl_resource *seat)
{
    struct wl_resource *d = wl_resource_create(c, &wl_data_device_interface, wl_resource_get_version(r), id);
    wl_resource_set_implementation(d, &dd_impl, NULL, unlink_resource);
    wl_list_insert(&data_devices, wl_resource_get_link(d));
}

static const struct wl_data_device_manager_interface ddm_impl = { ddm_create_source, ddm_get_device };

static void bind_ddm(struct wl_client *c, void *data, uint32_t version, uint32_t id)
{
    struct wl_resource *r = wl_resource_create(c, &wl_data_device_manager_interface, (int)version, id);
    wl_resource_set_implementation(r, &ddm_impl, NULL, NULL);
}

/* ------------------------------------------------------------------ for the X window manager */

struct surface *comp_surface_from_resource(struct wl_resource *r)
{
    return r && wl_resource_instance_of(r, &wl_surface_interface, &surface_impl) ? wl_resource_get_user_data(r) : NULL;
}

void comp_surface_set_xwin(struct surface *s, struct xwin *xw)
{
    s->xw = xw;
    s->role = xw ? ROLE_SUB + 1 : ROLE_NONE;
}

struct xwin *comp_surface_xwin(struct surface *s)
{
    return s ? s->xw : NULL;
}

void comp_keyboard_focus(struct surface *s)
{
    keyboard_focus(s);
}

/* $AETHER_RUN/wayland: where programs find us (RunLinux, Shells): WAYLAND_DISPLAY, DISPLAY */
static const char *wl_socket_name;

static void write_info(void)
{
    char info[AETHER_PATH_MAX], tmp[AETHER_PATH_MAX + 8];
    snprintf(info, sizeof(info), "%s/wayland", aeth_rundir());
    snprintf(tmp, sizeof(tmp), "%s.new", info);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return;
    fprintf(f, "XDG_RUNTIME_DIR=%s\nWAYLAND_DISPLAY=%s\n", getenv("XDG_RUNTIME_DIR"), wl_socket_name ? wl_socket_name : "");
    if (getenv("DISPLAY"))
        fprintf(f, "DISPLAY=%s\n", getenv("DISPLAY"));
    fclose(f);
    rename(tmp, info);
}

void xwm_display_ready(const char *d)
{
    write_info();
}

/* ------------------------------------------------------------------ main */

/* the keyboard focus also brings the clipboard of AetherOS to the program */
static void focus_hook(void)
{
    static struct surface *last;
    if (kbd_focus && kbd_focus != last)
        offer_clipboard(wl_resource_get_client(kbd_focus->res));
    last = kbd_focus;
}

int main(int argc, char **argv)
{
    signal(SIGCHLD, SIG_IGN);
    signal(SIGPIPE, SIG_IGN);
    if (aeth_intuition_open() < 0)
    {
        fprintf(stderr, "aether-wayland: brak ekranu (aether-display)\n");
        return 20;
    }
    aeth_screen_size(&screen_w, &screen_h);
    const char *rt = getenv("XDG_RUNTIME_DIR");
    char rtbuf[AETHER_PATH_MAX];
    if (!rt)
    {
        snprintf(rtbuf, sizeof(rtbuf), "%s/xdg", aeth_rundir());
        mkdir(rtbuf, 0700);
        setenv("XDG_RUNTIME_DIR", rtbuf, 1);
        rt = rtbuf;
    }
    wl_list_init(&surfaces);
    wl_list_init(&toplevels);
    wl_list_init(&pointers);
    wl_list_init(&keyboards);
    wl_list_init(&data_devices);
    keymap_load();

    display = wl_display_create();
    loop = wl_display_get_event_loop(display);
    const char *sock = wl_display_add_socket_auto(display);
    if (!sock)
    {
        fprintf(stderr, "aether-wayland: nie mogę utworzyć gniazda w %s\n", rt);
        return 20;
    }
    wl_display_init_shm(display);
    wl_global_create(display, &wl_compositor_interface, 5, NULL, bind_compositor);
    wl_global_create(display, &wl_subcompositor_interface, 1, NULL, bind_subcompositor);
    wl_global_create(display, &wl_seat_interface, 7, NULL, bind_seat);
    wl_global_create(display, &wl_output_interface, 4, NULL, bind_output);
    wl_global_create(display, &xdg_wm_base_interface, 5, NULL, bind_wm);
    wl_global_create(display, &zxdg_decoration_manager_v1_interface, 1, NULL, bind_decoration);
    wl_global_create(display, &org_kde_kwin_server_decoration_manager_interface, 1, NULL, bind_kde_decoration);
    wl_global_create(display, &wl_data_device_manager_interface, 3, NULL, bind_ddm);
    wl_event_loop_add_fd(loop, aeth_intuition_fd(), WL_EVENT_READABLE, intuition_ready, NULL);
    /* X11 programs: Xwayland without a root window, if it is there */
    if (!getenv("AETHER_NO_X"))
        xwm_start();

    wl_socket_name = sock;
    write_info();
    fprintf(stderr, "aether-wayland: %s/%s\n", rt, sock);

    /* a program given on the command line: started inside (tests, Xwayland) */
    if (argc > 1 && fork() == 0)
    {
        signal(SIGCHLD, SIG_DFL);
        signal(SIGPIPE, SIG_DFL);
        setenv("WAYLAND_DISPLAY", sock, 1);
        execvp(argv[1], argv + 1);
        _exit(127);
    }
    for (;;)
    {
        /* messages already read by a call that waited for a reply */
        struct AIntuiMessage *m;
        while ((m = aeth_get_imsg()))
            handle_message(m);
        focus_hook();
        wl_display_flush_clients(display);
        if (wl_event_loop_dispatch(loop, -1) < 0 && errno != EINTR)
            break;
    }
    return 0;
}
