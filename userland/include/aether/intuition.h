/*
 * AetherOS libaether — intuition: windows on the AetherOS display.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * aether-display owns the screen. A program opens windows; each window's inside is a buffer
 * of 32-bit pixels in memory shared with the display. The program draws there (graphics.h,
 * w->rp) and calls aeth_refresh_window() for what it changed; the display draws borders,
 * title bar and gadgets itself. Input arrives as messages, as Intuition's IDCMP.
 */
#ifndef AETHER_INTUITION_H
#define AETHER_INTUITION_H

#include <aether/graphics.h>
#include <stdint.h>

/* Window flags */
#define WFLG_SIZEGADGET     0x0001
#define WFLG_DRAGBAR        0x0002
#define WFLG_DEPTHGADGET    0x0004
#define WFLG_CLOSEGADGET    0x0008
#define WFLG_ACTIVATE       0x1000
#define WFLG_BORDERLESS     0x0800
#define WFLG_BACKDROP       0x0100
#define WFLG_REPORTMOUSE    0x0200
#define WFLG_STANDARD       (WFLG_SIZEGADGET | WFLG_DRAGBAR | WFLG_DEPTHGADGET | WFLG_CLOSEGADGET | WFLG_ACTIVATE)

/* IDCMP classes */
#define IDCMP_NEWSIZE        0x00000002
#define IDCMP_REFRESHWINDOW  0x00000004
#define IDCMP_MOUSEBUTTONS   0x00000008
#define IDCMP_MOUSEMOVE      0x00000010
#define IDCMP_CLOSEWINDOW    0x00000200
#define IDCMP_RAWKEY         0x00000400
#define IDCMP_ACTIVEWINDOW   0x00040000
#define IDCMP_INACTIVEWINDOW 0x00080000
#define IDCMP_VANILLAKEY     0x00200000

/* Qualifiers */
#define IEQUALIFIER_LSHIFT    0x0001
#define IEQUALIFIER_RSHIFT    0x0002
#define IEQUALIFIER_CAPSLOCK  0x0004
#define IEQUALIFIER_CONTROL   0x0008
#define IEQUALIFIER_LALT      0x0010
#define IEQUALIFIER_RALT      0x0020
#define IEQUALIFIER_LCOMMAND  0x0040     /* left Amiga  (left Windows key)        */
#define IEQUALIFIER_RCOMMAND  0x0080     /* right Amiga (right Windows / Menu key) */
#define IEQUALIFIER_REPEAT    0x0200     /* the key is repeating (held down)      */
#define IEQUALIFIER_RELEASE   0x8000     /* in Code: the key went up              */
/* the mouse wheel and two-finger scrolling arrive as RAWKEY with these codes (NewMouse) */
#define NM_WHEEL_UP           177        /* KEY_SCROLLUP   */
#define NM_WHEEL_DOWN         178        /* KEY_SCROLLDOWN */

/* Mouse codes in MOUSEBUTTONS */
#define SELECTDOWN  0x68
#define SELECTUP    0xE8
#define MENUDOWN    0x69
#define MENUUP      0xE9
#define MIDDLEDOWN  0x6A
#define MIDDLEUP    0xEA

/* RAWKEY codes are Linux key codes (KEY_UP = 103 ...); VANILLAKEY carries the text in Text[] */

struct AWindow
{
    int              id;
    int              Width, Height;    /* the inside, in pixels */
    struct ARastPort rp;               /* draws into the inside */
    uint32_t         Flags, IDCMP;
    int              fd;               /* the shared buffer */
    size_t           size;
    void            *user;
};

struct AIntuiMessage
{
    uint32_t         Class;
    uint32_t         Code;
    uint32_t         Qualifier;
    int              MouseX, MouseY;   /* inside the window */
    char             Text[8];          /* VANILLAKEY: the character, UTF-8 */
    struct AWindow  *IDCMPWindow;
};

/* Connection to aether-display (done by the first call, if not before). -1 if there is no display. */
int  aeth_intuition_open(void);
int  aeth_intuition_fd(void);                   /* for poll() loops */
void aeth_screen_size(int *w, int *h);

struct AWindow *aeth_open_window(int x, int y, int w, int h, const char *title, uint32_t flags, uint32_t idcmp);
void aeth_close_window(struct AWindow *w);
void aeth_set_window_title(struct AWindow *w, const char *title);
void aeth_refresh_window(struct AWindow *w, int x, int y, int width, int height);   /* show what changed */

/* Messages: NULL when none waits; the message stays valid until the next call */
struct AIntuiMessage *aeth_get_imsg(void);
struct AIntuiMessage *aeth_wait_imsg(void);

#endif
