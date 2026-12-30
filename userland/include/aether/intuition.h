/*
 * AetherOS libaether — intuition: windows on the AetherOS display.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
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
#define WFLG_POPUP          0x10000   /* a menu or tooltip: x,y relative to the parent's inside, no border */
#define WFLG_VSCROLL        0x20000   /* a scroller with arrows in the right border (as Workbench's windows) */
#define WFLG_HSCROLL        0x40000   /* one in the bottom border */
#define WFLG_STANDARD       (WFLG_SIZEGADGET | WFLG_DRAGBAR | WFLG_DEPTHGADGET | WFLG_CLOSEGADGET | WFLG_ACTIVATE)

/* IDCMP classes */
#define IDCMP_NEWSIZE        0x00000002
#define IDCMP_REFRESHWINDOW  0x00000004
#define IDCMP_MOUSEBUTTONS   0x00000008
#define IDCMP_MOUSEMOVE      0x00000010
#define IDCMP_MENUPICK       0x00000100
#define IDCMP_CLOSEWINDOW    0x00000200
#define IDCMP_RAWKEY         0x00000400
#define IDCMP_ACTIVEWINDOW   0x00040000
#define IDCMP_INACTIVEWINDOW 0x00080000
#define IDCMP_VANILLAKEY     0x00200000
#define IDCMP_IDCMPUPDATE    0x00800000   /* a border scroller moved: Code = 0 vertical / 1 horizontal, MouseX = its new top */
#define IDCMP_CHANGEWINDOW   0x02000000   /* moved or sized: MouseX/Y = the inside's place on the screen */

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

struct ANewMenu;

struct AWindow
{
    int              id;
    int              Width, Height;    /* the inside, in pixels */
    int              LeftEdge, TopEdge;  /* the frame's corner on the screen, as on the Amiga (kept by CHANGEWINDOW) */
    struct ARastPort rp;               /* draws into the inside */
    uint32_t         Flags, IDCMP;
    int              fd;               /* the shared buffer */
    size_t           size;
    void            *user;
    const struct ANewMenu *menu;       /* the strip set with aeth_set_menu */
};

struct AIntuiMessage
{
    uint32_t         Class;
    uint32_t         Code;
    uint32_t         Qualifier;
    int              MouseX, MouseY;   /* inside the window */
    char             Text[8];          /* VANILLAKEY: the character, UTF-8 */
    struct AWindow  *IDCMPWindow;
    uint32_t         Seconds, Micros;  /* when it arrived (for double clicks) */
    uint16_t         MenuFlags;        /* MENUPICK: the item's flags now (CHECKED) */
    int              ScreenX, ScreenY; /* the pointer on the screen */
};

/* Menus, as GadTools' NewMenu: an array ending with NM_END. The display draws them in the
 * screen bar while the right button is held and sends IDCMP_MENUPICK with the code. */
struct ANewMenu
{
    uint8_t     nm_Type;               /* NM_TITLE, NM_ITEM, NM_SUB, NM_END */
    const char *nm_Label;              /* NM_BARLABEL for a separator */
    const char *nm_CommKey;            /* Amiga-key shortcut, "O"; NULL for none */
    uint16_t    nm_Flags;
    uint32_t    nm_MutualExclude;      /* CHECKIT items (by position in their box) this one clears */
    void       *nm_UserData;
};
#define NM_END        0
#define NM_TITLE      1
#define NM_ITEM       2
#define NM_SUB        3
#define NM_BARLABEL   ((const char *)-1)
#define NM_MENUDISABLED 0x0001
#define NM_ITEMDISABLED 0x0001
#define CHECKIT       0x0002
#define CHECKED       0x0004
#define MENUTOGGLE    0x0008

#define MENUNULL      0xFFFF
#define NOITEM        0x3F
#define NOSUB         0x1F
#define MENUNUM(c)    ((c) & 0x1F)
#define ITEMNUM(c)    (((c) >> 5) & 0x3F)
#define SUBNUM(c)     (((c) >> 11) & 0x1F)
#define FULLMENUNUM(m, i, s) ((uint32_t)((m) & 0x1F) | (((uint32_t)(i) & 0x3F) << 5) | (((uint32_t)(s) & 0x1F) << 11))

int   aeth_set_menu(struct AWindow *w, const struct ANewMenu *nm);       /* NULL: no menu */
void *aeth_menu_userdata(struct AWindow *w, uint32_t code);
void  aeth_menu_flags(struct AWindow *w, uint32_t code, uint16_t flags); /* disable, check ... */
/* The clipboard (text, UTF-8), kept by the display: Amiga+C / Amiga+V in programs */
int   aeth_clip_set(const char *text, size_t len);
char *aeth_clip_get(size_t *len);                /* malloc'd, NULL when empty */

/* Dragging between windows: a picture at the pointer (ARGB, alpha > 0 shows; NULL = none), and
 * which of our windows is at a screen point (*other = 1: another program's window there) */
int   aeth_drag_image(const uint32_t *argb, int w, int h, int hotx, int hoty);
struct AWindow *aeth_window_at(int sx, int sy, int *lx, int *ly, int *other);

/* two clicks close enough in time for a double click (Input prefs: 0.5 s) */
int   aeth_double_click(uint32_t s1, uint32_t m1, uint32_t s2, uint32_t m2);

/* Connection to aether-display (done by the first call, if not before). -1 if there is no display. */
int  aeth_intuition_open(void);
int  aeth_intuition_fd(void);                   /* for poll() loops */
void aeth_screen_size(int *w, int *h);

struct AWindow *aeth_open_window(int x, int y, int w, int h, const char *title, uint32_t flags, uint32_t idcmp);
void aeth_close_window(struct AWindow *w);
void aeth_set_window_title(struct AWindow *w, const char *title);
void aeth_set_screen_title(struct AWindow *w, const char *title);   /* shown while w is active */
/* a new size for the inside (the buffer changes: w->rp is new); 0 = done */
int  aeth_size_window(struct AWindow *w, int width, int height);
void aeth_move_window(struct AWindow *w, int x, int y);
/* a menu / tooltip window at x,y inside the parent */
struct AWindow *aeth_open_popup(struct AWindow *parent, int x, int y, int w, int h, uint32_t idcmp);
void aeth_refresh_window(struct AWindow *w, int x, int y, int width, int height);   /* show what changed */

/* Messages: NULL when none waits; the message stays valid until the next call */
/* a border scroller (WFLG_VSCROLL axis 0, WFLG_HSCROLL axis 1), as PGA_Total / PGA_Visible / PGA_Top */
void aeth_set_scroller(struct AWindow *w, int axis, int total, int visible, int top);

/* Screens, as Intuition's: each with its own title bar, in front of or behind the others; the user
 * drags a screen down by its bar to see the one behind, and its depth gadget (or left Amiga+M /
 * left Amiga+N) changes their order. The Workbench screen is 0. */
int  aeth_open_screen(const char *title);          /* the new screen's id, -1 on failure */
void aeth_use_screen(int id);                      /* this program's next windows open on it */
void aeth_close_screen(int id);                    /* once its windows are closed */

struct AIntuiMessage *aeth_get_imsg(void);
struct AIntuiMessage *aeth_wait_imsg(void);

#endif
