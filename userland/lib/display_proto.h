/*
 * AetherOS — the protocol between aether-display and its clients (private to libaether and the display).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 * A SOCK_SEQPACKET socket at <rundir>/display. Every packet is one struct dmsg; a window's pixel
 * buffer (a memfd, Width*Height*4 bytes) travels with DM_WINDOW / DM_NEWSIZE as SCM_RIGHTS.
 */
#ifndef AETHER_DISPLAY_PROTO_H
#define AETHER_DISPLAY_PROTO_H

#include <stdint.h>

enum
{
    /* client -> display */
    DM_OPEN_WINDOW = 1,     /* a,b = x,y  c,d = inner w,h  e = flags  f = idcmp  text = title */
    DM_CLOSE_WINDOW,        /* win */
    DM_REFRESH,             /* win, a,b,c,d = rectangle inside */
    DM_SET_TITLE,           /* win, text; b = 1: the screen title while the window is active */
    DM_SCREEN_INFO,         /* -> DM_SCREEN */
    DM_SCREENSHOT,          /* text = Linux path of a PPM file (test builds) */
    DM_INJECT_KEY,          /* a = Linux key code, b = 1 down / 0 up (test builds) */
    DM_INJECT_MOUSE,        /* a,b = absolute x,y; c = buttons mask (test builds) */
    DM_SET_MENU,            /* win, a = length; with a memfd holding the strip as text (display/menu.c) */
    DM_MENU_FLAGS,          /* win, a = menu code, b = flags */
    DM_CLIP_SET,            /* a = length; with a memfd holding the text (UTF-8) */
    DM_CLIP_GET,            /* -> DM_CLIP */
    DM_DRAG_IMAGE,          /* a,b = w,h (0 = none), c,d = hot spot; with a memfd of w*h ARGB pixels */
    DM_WIN_AT,              /* a,b = screen x,y -> DM_WIN_AT_R */
    DM_SET_SIZE,            /* win, c,d = new inner w,h -> DM_NEWSIZE (always, with the buffer) */
    DM_MOVE_WINDOW,         /* win, a,b = new outer x,y on the screen */
    DM_SET_SCROLL,          /* win, a = axis (0 vertical, 1 horizontal), b = total, c = visible, d = top */
    DM_OPEN_SCREEN,         /* text = title -> DM_SCREEN_ID (a = id, -1 on failure) */
    DM_CLOSE_SCREEN,        /* a = id: closed when it holds no windows */
    DM_USE_SCREEN,          /* a = id (0 = Workbench): where this program's next windows open */

    /* display -> client */
    DM_WINDOW = 100,        /* win, c,d = inner w,h; with the buffer fd; a = -1 on failure */
    DM_SCREEN,              /* c,d = screen w,h */
    DM_EVENT,               /* win, e = class, f = code, a = qualifier, b,c = mouse x,y, text = UTF-8;
                               d = the pointer on the screen, x << 16 | y (MENUPICK: the item's flags) */
    DM_NEWSIZE,             /* win, c,d = new inner w,h; with a new buffer fd */
    DM_CLIP,                /* a = length; with a memfd holding the clipboard (none when empty) */
    DM_SCREEN_ID,           /* a = the new screen's id */
    DM_WIN_AT_R,            /* win = the client's window there (0: none, -1: another program's), c,d = inside */
};

struct dmsg
{
    uint32_t type;
    int32_t  win;
    int32_t  a, b, c, d;
    uint32_t e, f;
    char     text[256];
};

#endif
