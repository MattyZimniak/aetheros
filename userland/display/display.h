/*
 * AetherOS aether-display — internal interfaces.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#ifndef AETHER_DISPLAY_H
#define AETHER_DISPLAY_H

#include <stddef.h>
#include <stdint.h>

/* ---- output (backend.c) */
struct output
{
    int       width, height;
    uint32_t *scan;            /* what the hardware shows */
    int       scan_stride;     /* in pixels */
    int       hw_cursor;       /* the backend draws the pointer itself */
    const char *name;
};

int  out_open(struct output *o, const char *spec);    /* "drm", "fbdev", "mem:WxH"; NULL = try drm, fbdev */
void out_flush(struct output *o, const uint32_t *shadow, int x, int y, int w, int h);
void out_cursor_image(struct output *o, const uint32_t *argb, int w, int h, int hotx, int hoty);
void out_cursor_move(struct output *o, int x, int y);
void out_resume(struct output *o);                    /* after sleep: set the mode again */
void out_close(struct output *o);

/* ---- input (input.c) */
struct input_event_out
{
    int type;                  /* IN_KEY, IN_MOTION, IN_BUTTON */
    int code;                  /* key: Linux key code; button: 0 left 1 right 2 middle */
    int down;                  /* key and button */
    int dx, dy;                /* motion; IN_ABS: the position; IN_SCROLL: dy steps (+ = down) */
    uint32_t qual;             /* qualifiers after this event */
    char text[8];              /* key down: the character, UTF-8 */
};
enum { IN_KEY = 1, IN_MOTION, IN_BUTTON, IN_ABS, IN_SCROLL };

int  in_open(void);                                    /* libinput (udev or /dev/input), xkbcommon */
int  in_fds(int *fds, int max);
int  in_read(int fd, struct input_event_out *ev, int max);   /* events decoded from this fd */
void in_rescan(void);                                  /* without udev: devices added later */
void in_set_screen(int w, int h);                      /* for absolute pointers */
void in_suspend(int on);
void in_reload(void);                                  /* ENV:Sys/keyboard.prefs, pointer.prefs changed */
void in_test_key(int code, int down, char *text, size_t size, uint32_t *q);   /* test mode */                               /* release the devices (sleep, VT switch) */

#endif
