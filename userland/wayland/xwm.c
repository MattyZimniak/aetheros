/*
 * AetherOS aether-wayland — X11 programs: Xwayland without a root window, and the X window manager
 * that makes each X window an AetherOS window (title, close gadget, sizing, focus, place).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 * Xwayland is a Wayland client of ours on a socket pair; it tells which wl_surface shows which X
 * window with a WL_SURFACE_ID client message. Override-redirect windows (menus, tooltips) become
 * borderless windows at their place; the others get the 3.x frame. The X root coordinates are the
 * screen's, so menus open where they belong; a moved window tells X its new place.
 */
#define _GNU_SOURCE
#include "comp.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <xcb/xcb.h>
#include <xcb/composite.h>

struct xwin
{
    xcb_window_t id;
    int    x, y, w, h;
    int    override, mapped;
    uint32_t surface_id;                /* from WL_SURFACE_ID, until the surface exists */
    struct surface *surface;
    struct AWindow *win;
    char   title[256];
    int    delete_ok;                   /* WM_DELETE_WINDOW in WM_PROTOCOLS */
    xcb_window_t transient;
    struct xwin *next;
};

static xcb_connection_t *xc;
static xcb_screen_t *screen;
static struct wl_client *xclient;
static struct xwin *xwins;
static xcb_window_t wm_window;
static pid_t xpid;

enum { A_WL_SURFACE_ID, A_WM_PROTOCOLS, A_WM_DELETE_WINDOW, A_NET_WM_NAME, A_UTF8_STRING, A_NET_SUPPORTING_WM_CHECK,
       A_NET_ACTIVE_WINDOW, A_NET_WM_WINDOW_TYPE, A_NET_SUPPORTED, A_WM_S0, A_NET_WM_CM_S0, A_COUNT };
static const char *atom_names[A_COUNT] = { "WL_SURFACE_ID", "WM_PROTOCOLS", "WM_DELETE_WINDOW", "_NET_WM_NAME",
                                           "UTF8_STRING", "_NET_SUPPORTING_WM_CHECK", "_NET_ACTIVE_WINDOW",
                                           "_NET_WM_WINDOW_TYPE", "_NET_SUPPORTED", "WM_S0", "_NET_WM_CM_S0" };
static xcb_atom_t atoms[A_COUNT];

static struct xwin *find(xcb_window_t id)
{
    for (struct xwin *w = xwins; w; w = w->next)
        if (w->id == id)
            return w;
    return NULL;
}

int xwm_is_xwayland(struct wl_client *c)
{
    return c && c == xclient;
}

struct AWindow *xwm_window(struct xwin *xw)
{
    return xw->win;
}

static int top_border(void)
{
    struct AFont *f = aeth_screen_font();
    return f ? f->height + 6 : 23;
}

/* ------------------------------------------------------------------ properties */

static void read_title(struct xwin *w)
{
    xcb_get_property_cookie_t c1 = xcb_get_property(xc, 0, w->id, atoms[A_NET_WM_NAME], atoms[A_UTF8_STRING], 0, 256);
    xcb_get_property_cookie_t c2 = xcb_get_property(xc, 0, w->id, XCB_ATOM_WM_NAME, XCB_ATOM_ANY, 0, 256);
    xcb_get_property_reply_t *r1 = xcb_get_property_reply(xc, c1, NULL), *r2 = xcb_get_property_reply(xc, c2, NULL);
    xcb_get_property_reply_t *r = r1 && xcb_get_property_value_length(r1) ? r1 : r2;
    if (r && xcb_get_property_value_length(r))
        snprintf(w->title, sizeof(w->title), "%.*s", xcb_get_property_value_length(r), (char *)xcb_get_property_value(r));
    free(r1);
    free(r2);
    if (w->win)
        aeth_set_window_title(w->win, w->title);
}

static void read_protocols(struct xwin *w)
{
    xcb_get_property_reply_t *r = xcb_get_property_reply(xc,
        xcb_get_property(xc, 0, w->id, atoms[A_WM_PROTOCOLS], XCB_ATOM_ATOM, 0, 32), NULL);
    w->delete_ok = 0;
    if (r)
    {
        xcb_atom_t *a = xcb_get_property_value(r);
        for (int i = 0; i < xcb_get_property_value_length(r) / 4; i++)
            if (a[i] == atoms[A_WM_DELETE_WINDOW])
                w->delete_ok = 1;
        free(r);
    }
    r = xcb_get_property_reply(xc, xcb_get_property(xc, 0, w->id, XCB_ATOM_WM_TRANSIENT_FOR, XCB_ATOM_WINDOW, 0, 1), NULL);
    if (r && xcb_get_property_value_length(r) == 4)
        w->transient = *(xcb_window_t *)xcb_get_property_value(r);
    free(r);
}

/* X is told where the window is (its root coordinates = the screen's) */
static void tell_place(struct xwin *w)
{
    uint32_t v[4] = { (uint32_t)w->x, (uint32_t)w->y, (uint32_t)w->w, (uint32_t)w->h };
    xcb_configure_window(xc, w->id, XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y | XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, v);
    xcb_configure_notify_event_t ev = { .response_type = XCB_CONFIGURE_NOTIFY, .event = w->id, .window = w->id,
                                        .x = (int16_t)w->x, .y = (int16_t)w->y, .width = (uint16_t)w->w,
                                        .height = (uint16_t)w->h };
    xcb_send_event(xc, 0, w->id, XCB_EVENT_MASK_STRUCTURE_NOTIFY, (const char *)&ev);
    xcb_flush(xc);
}

/* ------------------------------------------------------------------ windows of AetherOS */

struct AWindow *xwm_window_for(struct xwin *w, int bw, int bh)
{
    if (w->win)
        return w->win;
    if (!w->mapped)
        return NULL;
    uint32_t idcmp = IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_RAWKEY | IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE |
                     IDCMP_ACTIVEWINDOW | IDCMP_INACTIVEWINDOW | IDCMP_CHANGEWINDOW;
    if (w->override)
        /* a menu or a tooltip: no frame, at its place, without taking the keyboard */
        w->win = aeth_open_window(w->x, w->y, bw, bh, "", WFLG_BORDERLESS | WFLG_REPORTMOUSE, idcmp);
    else
    {
        /* the frame around the place X asked for; a window at 0,0 is cascaded */
        int x = w->x || w->y ? w->x - 4 : -1, y = w->x || w->y ? w->y - top_border() : -1;
        w->win = aeth_open_window(x, y, bw, bh, w->title[0] ? w->title : "X11",
                                  WFLG_STANDARD | WFLG_REPORTMOUSE, idcmp);
    }
    if (w->win)
    {
        w->w = bw;
        w->h = bh;
    }
    return w->win;
}

void xwm_message(struct xwin *w, struct AIntuiMessage *m)
{
    switch (m->Class)
    {
    case IDCMP_CLOSEWINDOW:
        if (w->delete_ok)
        {
            xcb_client_message_event_t ev = { .response_type = XCB_CLIENT_MESSAGE, .format = 32, .window = w->id,
                                              .type = atoms[A_WM_PROTOCOLS] };
            ev.data.data32[0] = atoms[A_WM_DELETE_WINDOW];
            ev.data.data32[1] = XCB_CURRENT_TIME;
            xcb_send_event(xc, 0, w->id, XCB_EVENT_MASK_NO_EVENT, (const char *)&ev);
        }
        else
            xcb_kill_client(xc, w->id);
        xcb_flush(xc);
        break;
    case IDCMP_NEWSIZE:
        w->w = m->IDCMPWindow->Width;
        w->h = m->IDCMPWindow->Height;
        tell_place(w);
        break;
    case IDCMP_CHANGEWINDOW:
        /* moved (or opened somewhere else than asked): X learns the place */
        w->x = m->MouseX;
        w->y = m->MouseY;
        tell_place(w);
        break;
    case IDCMP_ACTIVEWINDOW:
        if (!w->override)
        {
            xcb_set_input_focus(xc, XCB_INPUT_FOCUS_POINTER_ROOT, w->id, XCB_CURRENT_TIME);
            xcb_change_property(xc, XCB_PROP_MODE_REPLACE, screen->root, atoms[A_NET_ACTIVE_WINDOW], XCB_ATOM_WINDOW,
                                32, 1, &w->id);
            uint32_t above = XCB_STACK_MODE_ABOVE;
            xcb_configure_window(xc, w->id, XCB_CONFIG_WINDOW_STACK_MODE, &above);
            xcb_flush(xc);
        }
        break;
    }
}

static void unmap(struct xwin *w)
{
    if (w->win)
        aeth_close_window(w->win);
    w->win = NULL;
    w->mapped = 0;
}

void xwm_surface_gone(struct xwin *w)
{
    w->surface = NULL;
    unmap(w);
}

/* the surface for an X window: now, or when Xwayland makes it */
static void link_surface(struct xwin *w)
{
    if (!w->surface_id || w->surface)
        return;
    struct wl_resource *r = wl_client_get_object(xclient, w->surface_id);
    struct surface *s = comp_surface_from_resource(r);
    if (!s)
        return;
    w->surface = s;
    comp_surface_set_xwin(s, w);
}

void xwm_surface_created(struct wl_client *c, struct wl_resource *surface)
{
    for (struct xwin *w = xwins; w; w = w->next)
        if (w->surface_id == wl_resource_get_id(surface))
            link_surface(w);
}

/* ------------------------------------------------------------------ X events */

static void handle_event(xcb_generic_event_t *e)
{
    switch (e->response_type & 0x7F)
    {
    case XCB_CREATE_NOTIFY:
    {
        xcb_create_notify_event_t *ev = (void *)e;
        if (ev->window == wm_window || find(ev->window))
            break;
        struct xwin *w = calloc(1, sizeof(*w));
        w->id = ev->window;
        w->x = ev->x; w->y = ev->y; w->w = ev->width; w->h = ev->height;
        w->override = ev->override_redirect;
        w->next = xwins;
        xwins = w;
        uint32_t mask = XCB_EVENT_MASK_PROPERTY_CHANGE;
        xcb_change_window_attributes(xc, w->id, XCB_CW_EVENT_MASK, &mask);
        break;
    }
    case XCB_DESTROY_NOTIFY:
    {
        xcb_destroy_notify_event_t *ev = (void *)e;
        for (struct xwin **p = &xwins; *p; p = &(*p)->next)
            if ((*p)->id == ev->window)
            {
                struct xwin *w = *p;
                *p = w->next;
                unmap(w);
                if (w->surface)
                    comp_surface_set_xwin(w->surface, NULL);
                free(w);
                break;
            }
        break;
    }
    case XCB_MAP_REQUEST:
    {
        xcb_map_request_event_t *ev = (void *)e;
        struct xwin *w = find(ev->window);
        if (w)
        {
            read_title(w);
            read_protocols(w);
        }
        xcb_map_window(xc, ev->window);
        xcb_flush(xc);
        break;
    }
    case XCB_MAP_NOTIFY:
    {
        xcb_map_notify_event_t *ev = (void *)e;
        struct xwin *w = find(ev->window);
        if (w)
        {
            w->mapped = 1;
            w->override = ev->override_redirect;
            if (w->override)
                read_title(w);
            link_surface(w);
        }
        break;
    }
    case XCB_UNMAP_NOTIFY:
    {
        xcb_unmap_notify_event_t *ev = (void *)e;
        struct xwin *w = find(ev->window);
        if (w)
            unmap(w);
        break;
    }
    case XCB_CONFIGURE_REQUEST:
    {
        xcb_configure_request_event_t *ev = (void *)e;
        struct xwin *w = find(ev->window);
        uint32_t v[7], i = 0;
        uint16_t mask = 0;
        if (ev->value_mask & XCB_CONFIG_WINDOW_X) { mask |= XCB_CONFIG_WINDOW_X; v[i++] = (uint32_t)ev->x; }
        if (ev->value_mask & XCB_CONFIG_WINDOW_Y) { mask |= XCB_CONFIG_WINDOW_Y; v[i++] = (uint32_t)ev->y; }
        if (ev->value_mask & XCB_CONFIG_WINDOW_WIDTH) { mask |= XCB_CONFIG_WINDOW_WIDTH; v[i++] = ev->width; }
        if (ev->value_mask & XCB_CONFIG_WINDOW_HEIGHT) { mask |= XCB_CONFIG_WINDOW_HEIGHT; v[i++] = ev->height; }
        if (w)
        {
            if (ev->value_mask & XCB_CONFIG_WINDOW_WIDTH) w->w = ev->width;
            if (ev->value_mask & XCB_CONFIG_WINDOW_HEIGHT) w->h = ev->height;
            /* a window on screen keeps its place (the user's); before that it may choose */
            if (!w->win)
            {
                if (ev->value_mask & XCB_CONFIG_WINDOW_X) w->x = ev->x;
                if (ev->value_mask & XCB_CONFIG_WINDOW_Y) w->y = ev->y;
            }
            else
            {
                mask &= (uint16_t)~(XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y);
                i = 0;
                if (mask & XCB_CONFIG_WINDOW_WIDTH) v[i++] = ev->width;
                if (mask & XCB_CONFIG_WINDOW_HEIGHT) v[i++] = ev->height;
            }
        }
        if (mask)
            xcb_configure_window(xc, ev->window, mask, v);
        xcb_flush(xc);
        break;
    }
    case XCB_CONFIGURE_NOTIFY:
    {
        xcb_configure_notify_event_t *ev = (void *)e;
        struct xwin *w = find(ev->window);
        if (w && w->override)
        {
            /* menus move themselves */
            w->x = ev->x;
            w->y = ev->y;
            if (w->win)
                aeth_move_window(w->win, w->x, w->y);
        }
        break;
    }
    case XCB_PROPERTY_NOTIFY:
    {
        xcb_property_notify_event_t *ev = (void *)e;
        struct xwin *w = find(ev->window);
        if (w && (ev->atom == atoms[A_NET_WM_NAME] || ev->atom == XCB_ATOM_WM_NAME))
            read_title(w);
        else if (w && ev->atom == atoms[A_WM_PROTOCOLS])
            read_protocols(w);
        break;
    }
    case XCB_CLIENT_MESSAGE:
    {
        xcb_client_message_event_t *ev = (void *)e;
        if (ev->type == atoms[A_WL_SURFACE_ID])
        {
            struct xwin *w = find(ev->window);
            if (w)
            {
                w->surface_id = ev->data.data32[0];
                link_surface(w);
            }
        }
        break;
    }
    }
}

static int xcb_ready(int fd, uint32_t mask, void *data)
{
    xcb_generic_event_t *e;
    while ((e = xcb_poll_for_event(xc)))
    {
        handle_event(e);
        free(e);
    }
    if (xcb_connection_has_error(xc))
    {
        fprintf(stderr, "aether-wayland: połączenie z Xwayland zerwane\n");
        return 0;
    }
    xcb_flush(xc);
    return 0;
}

/* ------------------------------------------------------------------ start */

static int wm_fd = -1;

static void become_wm(void)
{
    xc = xcb_connect_to_fd(wm_fd, NULL);
    if (xcb_connection_has_error(xc))
    {
        fprintf(stderr, "aether-wayland: brak połączenia z Xwayland\n");
        return;
    }
    screen = xcb_setup_roots_iterator(xcb_get_setup(xc)).data;
    xcb_intern_atom_cookie_t ck[A_COUNT];
    for (int i = 0; i < A_COUNT; i++)
        ck[i] = xcb_intern_atom(xc, 0, (uint16_t)strlen(atom_names[i]), atom_names[i]);
    for (int i = 0; i < A_COUNT; i++)
    {
        xcb_intern_atom_reply_t *r = xcb_intern_atom_reply(xc, ck[i], NULL);
        atoms[i] = r ? r->atom : 0;
        free(r);
    }
    uint32_t mask = XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY | XCB_EVENT_MASK_PROPERTY_CHANGE;
    xcb_change_window_attributes(xc, screen->root, XCB_CW_EVENT_MASK, &mask);
    /* Xwayland draws each window into its own surface */
    xcb_composite_redirect_subwindows(xc, screen->root, XCB_COMPOSITE_REDIRECT_MANUAL);
    /* the window manager is there (_NET_SUPPORTING_WM_CHECK, WM_S0) */
    wm_window = xcb_generate_id(xc);
    xcb_create_window(xc, XCB_COPY_FROM_PARENT, wm_window, screen->root, 0, 0, 10, 10, 0,
                      XCB_WINDOW_CLASS_INPUT_OUTPUT, screen->root_visual, 0, NULL);
    xcb_change_property(xc, XCB_PROP_MODE_REPLACE, wm_window, atoms[A_NET_WM_NAME], atoms[A_UTF8_STRING], 8, 8, "Workbench");
    xcb_change_property(xc, XCB_PROP_MODE_REPLACE, wm_window, atoms[A_NET_SUPPORTING_WM_CHECK], XCB_ATOM_WINDOW, 32, 1, &wm_window);
    xcb_change_property(xc, XCB_PROP_MODE_REPLACE, screen->root, atoms[A_NET_SUPPORTING_WM_CHECK], XCB_ATOM_WINDOW, 32, 1, &wm_window);
    xcb_atom_t supported[] = { atoms[A_NET_ACTIVE_WINDOW], atoms[A_NET_WM_NAME], atoms[A_NET_SUPPORTING_WM_CHECK] };
    xcb_change_property(xc, XCB_PROP_MODE_REPLACE, screen->root, atoms[A_NET_SUPPORTED], XCB_ATOM_ATOM, 32, 3, supported);
    xcb_set_selection_owner(xc, wm_window, atoms[A_WM_S0], XCB_CURRENT_TIME);
    xcb_set_selection_owner(xc, wm_window, atoms[A_NET_WM_CM_S0], XCB_CURRENT_TIME);
    xcb_flush(xc);
    wl_event_loop_add_fd(loop, xcb_get_file_descriptor(xc), WL_EVENT_READABLE, xcb_ready, NULL);
    fprintf(stderr, "aether-wayland: Xwayland gotowy (DISPLAY=%s)\n", getenv("DISPLAY"));
}

/* Xwayland says it is ready by writing the display number */
static int displayfd_ready(int fd, uint32_t mask, void *data)
{
    char buf[16] = { 0 };
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    wl_event_source_remove((struct wl_event_source *)*(void **)data);
    close(fd);
    if (n <= 0)
        return 0;
    buf[strcspn(buf, "\n")] = 0;
    char disp[24];
    snprintf(disp, sizeof(disp), ":%s", buf);
    setenv("DISPLAY", disp, 1);
    xwm_display_ready(disp);
    become_wm();
    return 0;
}

static void xwayland_gone(struct wl_listener *l, void *data)
{
    xclient = NULL;
    fprintf(stderr, "aether-wayland: Xwayland zakończony\n");
}

static struct wl_listener gone_listener = { .notify = xwayland_gone };

int xwm_start(void)
{
    const char *xw = getenv("AETHER_XWAYLAND");
    char path[512];
    if (!xw)
    {
        /* SYS:System/Xwayland, else the Linux one */
        xw = access("/aether/SYS/System/Xwayland", X_OK) == 0 ? "/aether/SYS/System/Xwayland" : "/usr/bin/Xwayland";
    }
    snprintf(path, sizeof(path), "%s", xw);
    if (access(path, X_OK))
        return -1;
    int wl[2], wm[2], df[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, wl) < 0 || socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, wm) < 0 ||
        pipe2(df, O_CLOEXEC) < 0)
        return -1;
    mkdir("/tmp/.X11-unix", 01777);
    xpid = fork();
    if (xpid == 0)
    {
        /* the child's ends without close-on-exec */
        int w = dup(wl[1]), m = dup(wm[1]), d = dup(df[1]);
        char ws[16], ms[16], ds[16];
        snprintf(ws, sizeof(ws), "%d", w);
        snprintf(ms, sizeof(ms), "%d", m);
        snprintf(ds, sizeof(ds), "%d", d);
        setenv("WAYLAND_SOCKET", ws, 1);
        /* ours are ignored; Xwayland waits for xkbcomp and needs them back */
        signal(SIGCHLD, SIG_DFL);
        signal(SIGPIPE, SIG_DFL);
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) dup2(nul, 0);
        execl(path, "Xwayland", "-rootless", "-wm", ms, "-displayfd", ds, "-nolisten", "tcp",
              (char *)NULL);
        _exit(127);
    }
    close(wl[1]);
    close(wm[1]);
    close(df[1]);
    if (xpid < 0)
        return -1;
    xclient = wl_client_create(display, wl[0]);
    if (!xclient)
        return -1;
    wl_client_add_destroy_listener(xclient, &gone_listener);
    wm_fd = wm[0];
    static struct wl_event_source *src;
    src = wl_event_loop_add_fd(loop, df[0], WL_EVENT_READABLE, displayfd_ready, &src);
    return 0;
}
