/*
 * AetherOS aether-wayland — what the compositor and the X window manager share.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#ifndef AETHER_COMP_H
#define AETHER_COMP_H

#include <aether/intuition.h>
#include <wayland-server.h>

struct xwin;

/* compositor.c */
extern struct wl_display *display;
extern struct wl_event_loop *loop;
struct surface;
struct surface *comp_surface_from_resource(struct wl_resource *r);
void comp_surface_set_xwin(struct surface *s, struct xwin *xw);
struct xwin *comp_surface_xwin(struct surface *s);
void comp_keyboard_focus(struct surface *s);

/* xwm.c: Xwayland without a root window, each X window an AetherOS window */
int  xwm_start(void);
void xwm_display_ready(const char *display);             /* compositor.c: DISPLAY for the programs */                                    /* Xwayland :0 -rootless, the window manager */
void xwm_surface_created(struct wl_client *c, struct wl_resource *surface);
int  xwm_is_xwayland(struct wl_client *c);
/* a committed buffer of an X window's surface: the AetherOS window (made when needed) */
struct AWindow *xwm_window_for(struct xwin *xw, int w, int h);
void xwm_message(struct xwin *xw, struct AIntuiMessage *m);
struct AWindow *xwm_window(struct xwin *xw);
void xwm_surface_gone(struct xwin *xw);

#endif
