/*
 * AetherOS aether-display — the screen: Workbench screen, windows with Amiga-style borders and
 * gadgets, pointer, keyboard and mouse, and the protocol for programs (lib/display_proto.h).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 *   aether-display [OUTPUT]     OUTPUT: drm (default), fbdev, mem:WIDTHxHEIGHT (tests, no hardware)
 *
 * Clicking a window activates it without raising it, as on the Amiga; the depth gadget sends it
 * to the front or back. The title bar drags, the bottom-right gadget sizes, the zoom gadget
 * toggles a large size, the close gadget tells the program (IDCMP_CLOSEWINDOW).
 * SIGUSR1 after sleep: the display mode is set again and everything redrawn.
 */
#define _GNU_SOURCE
#include "display.h"
#include "menu.h"
#include "gadgets.h"
#include "../lib/display_proto.h"
#include <aether/dos.h>
#include <aether/graphics.h>
#include <aether/intuition.h>

#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <linux/kd.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#define MAXCLIENTS 64
#define MAXWIN     128
#define SCREEN_TITLE "AetherOS Workbench Screen"

struct client { int fd; int screen; };   /* screen: where its next windows open (an id, 0 = Workbench) */

struct win
{
    int       id;
    int       client;               /* index in clients[] */
    int       x, y;                 /* outer top-left */
    int       iw, ih;               /* inside */
    uint32_t  flags, idcmp;
    char      title[256];
    int       memfd;
    uint32_t *buf;
    size_t    size;
    int       zx, zy, ziw, zih;     /* the other size for the zoom gadget */
    int       zoomed;
    struct menustrip *menu;         /* shown in the screen bar while the menu button is held */
    char      stitle[256];          /* the screen title while this window is active */
    int       sc_total[2], sc_vis[2], sc_top[2];   /* border scrollers: [0] vertical, [1] horizontal */
    struct screen *scr;             /* the screen it is on */
};

/* Screens, as Intuition's: each its own picture (the size of the display), title bar and windows.
 * Screens lie one over the other; one dragged down by its bar shows the ones behind above it. */
#define MAXSCR 16
struct screen
{
    int       id, client;           /* client -1: the Workbench screen (id 1) */
    char      title[256];           /* its own title, shown when no window of its gives one */
    char      last[256];            /* the title shown last */
    int       sy;                   /* its top's place on the display */
    uint32_t *pix;                  /* its picture */
    struct ARastPort rp;
    struct win *w[MAXWIN];          /* stacking order: [0] at the back */
    int       n;
    int       dx0, dy0, dx1, dy1;   /* what needs drawing again, in its own coordinates */
};
static struct screen *screens[MAXSCR];   /* [0] at the back */
static int nscreens, next_screen_id = 1;
static struct screen *cur;               /* the screen being worked on: the names below are its */
#define wins     (cur->w)
#define nwins    (cur->n)
#define shadow   (cur->pix)
#define srp      (cur->rp)
#define dirty_x0 (cur->dx0)
#define dirty_y0 (cur->dy0)
#define dirty_x1 (cur->dx1)
#define dirty_y1 (cur->dy1)

static struct output out;
static uint32_t *frame;             /* the display: the screens put together, with the pointer */
static int fx0 = 1 << 30, fy0 = 1 << 30, fx1 = -1, fy1 = -1;   /* what of it to put together again */
static struct AFont *font;
static struct client clients[MAXCLIENTS];
static int next_id = 1;
static struct win *active;
static int dpx, dpy, pbuttons;      /* pointer, on the display */
#define px (dpx)
#define py (dpy - cur->sy)          /* ... and on the screen being worked on */
static int listen_fd = -1;
static int bar_h;                   /* screen title bar height */
static int testing;
static volatile sig_atomic_t resumed, quit;

/* interaction in progress */
enum { NONE, DRAG, SIZE, CLOSE_PRESS, DEPTH_PRESS, ZOOM_PRESS, INSIDE_PRESS, KNOB_DRAG, ARROW_PRESS, SCREEN_DRAG };
static struct screen *grab_scr;        /* a screen dragged by its bar */
static int sc_axis, sc_dir, sc_grab;   /* the scroller held: axis, arrow direction, grab offset in the knob */
static int mode = NONE;
static struct win *grab;
static int grab_dx, grab_dy, size_w, size_h;

/* the menu while the right button is held */
static struct win *menu_win;
static struct menustate mst = { -1, -1, -1 };
static int mbx, mby, mbw, mbh;      /* the box drawn last */
static uint32_t *drag_img;          /* an icon being dragged, drawn at the pointer */
static int drag_w, drag_h, drag_hx, drag_hy;
static char *clip;                  /* the clipboard */
static size_t clip_len;

/* ------------------------------------------------------------------ geometry */

/* The 3.2 frame: a 4-pixel left border, the title bar (font + 3 and a black line), the right
 * border 20 wide with a sizing gadget, the bottom 4 (20 with a horizontal scroller). */
#define SIDE_W 20
static int b_left(struct win *w)   { return (w->flags & (WFLG_BORDERLESS | WFLG_POPUP)) ? 0 : 4; }
static int b_top(struct win *w)    { return (w->flags & (WFLG_BORDERLESS | WFLG_POPUP)) ? 0 : font->height + 4; }
static int b_right(struct win *w)  { return (w->flags & (WFLG_BORDERLESS | WFLG_POPUP)) ? 0 : (w->flags & (WFLG_SIZEGADGET | WFLG_VSCROLL)) ? SIDE_W : 4; }
static int b_bottom(struct win *w) { return (w->flags & (WFLG_BORDERLESS | WFLG_POPUP)) ? 0 : (w->flags & WFLG_HSCROLL) ? SIDE_W : 4; }
static int outer_w(struct win *w)  { return w->iw + b_left(w) + b_right(w); }
static int outer_h(struct win *w)  { return w->ih + b_top(w) + b_bottom(w); }
static int close_w(struct win *w)  { return b_top(w) - 1; }   /* the close gadget: square */
static int gad_w(struct win *w)    { return b_top(w) + 3; }   /* zoom and depth: a little wider */

static void damage(int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0)
        return;
    if (x < dirty_x0) dirty_x0 = x;
    if (y < dirty_y0) dirty_y0 = y;
    if (x + w > dirty_x1) dirty_x1 = x + w;
    if (y + h > dirty_y1) dirty_y1 = y + h;
}

static void damage_win(struct win *w)
{
    struct screen *k = cur;
    cur = w->scr;
    damage(w->x, w->y, outer_w(w), outer_h(w));
    cur = k;
}

/* the display itself (the pointer, a screen moved): put together again there */
static void fdamage(int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0)
        return;
    if (x < fx0) fx0 = x;
    if (y < fy0) fy0 = y;
    if (x + w > fx1) fx1 = x + w;
    if (y + h > fy1) fy1 = y + h;
}

/* a whole screen to draw again (its title follows the active window) */
static void damage_screen_bar(struct screen *sc)
{
    if (!sc)
        return;
    struct screen *k = cur;
    cur = sc;
    damage(0, 0, out.width, bar_h);
    cur = k;
}

/* the screen under a place on the display: the frontmost whose top is above it */
static struct screen *screen_at(int y)
{
    for (int i = nscreens - 1; i >= 0; i--)
        if (y >= screens[i]->sy)
            return screens[i];
    return NULL;
}

static struct screen *screen_by_id(int id);
/* the Workbench screen: the one no program owns */
static struct screen *screens_wb(void)
{
    for (int i = 0; i < nscreens; i++)
        if (screens[i]->client < 0)
            return screens[i];
    return screens[0];
}

static struct screen *screen_by_id(int id)
{
    for (int i = 0; i < nscreens; i++)
        if (screens[i]->id == id)
            return screens[i];
    return NULL;
}

static struct screen *new_screen(int client, const char *title)
{
    if (nscreens == MAXSCR)
        return NULL;
    struct screen *sc = calloc(1, sizeof(*sc));
    if (!sc || !(sc->pix = calloc((size_t)out.width * out.height, 4)))
    {
        free(sc);
        return NULL;
    }
    sc->id = next_screen_id++;
    sc->client = client;
    snprintf(sc->title, sizeof(sc->title), "%s", title);
    snprintf(sc->last, sizeof(sc->last), "%s", title);
    aeth_init_rastport(&sc->rp, sc->pix, out.width, out.height, out.width);
    sc->rp.font = font;
    sc->dx0 = 0; sc->dy0 = 0; sc->dx1 = out.width; sc->dy1 = out.height;
    screens[nscreens++] = sc;              /* opened in front, at the top */
    fdamage(0, 0, out.width, out.height);
    return sc;
}

/* in front (1) or at the back (0) */
static void screen_depth(struct screen *sc, int front)
{
    int i;
    for (i = 0; i < nscreens && screens[i] != sc; i++)
        ;
    if (i == nscreens)
        return;
    memmove(&screens[i], &screens[i + 1], (size_t)(nscreens - i - 1) * sizeof(screens[0]));
    if (front)
        screens[nscreens - 1] = sc;
    else
    {
        memmove(&screens[1], &screens[0], (size_t)(nscreens - 1) * sizeof(screens[0]));
        screens[0] = sc;
    }
    fdamage(0, 0, out.width, out.height);
}

/* ------------------------------------------------------------------ drawing */

/* a gadget's symbol, centred in its box (the bevel lines excluded) */
static void draw_symbol(struct ARastPort *rp, const struct gadimg *g, int x, int y, int w, int h, int act)
{
    int ox = x + (w - g->w) / 2, oy = y + (h - g->h) / 2;
    for (int j = 0; j < g->h; j++)
        for (int i = 0; i < g->w; i++)
        {
            char c = g->rows[j][i];
            if (c == '.')
                continue;
            /* Amiga shapes, Darkroom colours: lines in paper (dimmed when inactive), the white
             * parts in the safelight, the grey ones in graphite */
            rp->apen = c == '#' ? (act ? PEN_TEXT : PEN_DIM) : c == 'g' ? PEN_SHINE : act ? PEN_FILL : PEN_GHOST;
            aeth_write_pixel(rp, ox + i, oy + j);
        }
}

/* a gadget's box: white top and left, black right and bottom (swapped while pressed) */
static void gadget_box(struct ARastPort *rp, int x, int y, int w, int h, int bottom, int pressed)
{
    rp->apen = pressed ? PEN_SHADOW : PEN_SHINE;
    aeth_rect_fill(rp, x, y, x + w - 1, y);
    aeth_rect_fill(rp, x, y, x, y + h - 1);
    rp->apen = pressed ? PEN_SHINE : PEN_SHADOW;
    aeth_rect_fill(rp, x + w - 1, y + 1, x + w - 1, y + h - 1);
    if (bottom)
        aeth_rect_fill(rp, x + 1, y + h - 1, x + w - 1, y + h - 1);
}

/* ---- border scrollers (3.2: the knob in a groove in the border, two arrows before the size gadget)
 * The groove's inside, where the knob moves: [*a0, *a1) along the axis, [*c0, *c1) across. */
static int outer_w(struct win *w);
static int outer_h(struct win *w);
static void sc_groove(struct win *w, int axis, int *a0, int *a1, int *c0, int *c1)
{
    int ox = w->x, oy = w->y, ow = outer_w(w), oh = outer_h(w);
    int corner = (w->flags & (WFLG_SIZEGADGET | WFLG_HSCROLL)) ? SIDE_W : b_bottom(w);
    if (axis == 0)
    {
        *a0 = oy + b_top(w) + 2;
        *a1 = oy + oh - corner - 2 * SIDE_W - 2;
        *c0 = ox + ow - SIDE_W + 3;
        *c1 = ox + ow - 3;
    }
    else
    {
        *a0 = ox + 3;
        *a1 = ox + ow - 3 * SIDE_W - 2;
        *c0 = oy + oh - SIDE_W + 3;
        *c1 = oy + oh - 3;
    }
}

/* the knob: [*k0, *k1) along the axis */
static void sc_knob(struct win *w, int axis, int *k0, int *k1)
{
    int a0, a1, c0, c1;
    sc_groove(w, axis, &a0, &a1, &c0, &c1);
    int len = a1 - a0, tot = w->sc_total[axis], vis = w->sc_vis[axis];
    int kl = tot > vis && tot > 0 ? (int)((long)len * vis / tot) : len;
    if (kl < 8) kl = 8;
    if (kl > len) kl = len;
    int range = tot - vis, pos = range > 0 ? (int)((long)(len - kl) * w->sc_top[axis] / range) : 0;
    *k0 = a0 + pos;
    *k1 = *k0 + kl;
}

/* the arrows' boxes: dir 0 = up / left, 1 = down / right */
static void sc_arrow(struct win *w, int axis, int dir, int *x, int *y)
{
    int ox = w->x, oy = w->y, ow = outer_w(w), oh = outer_h(w);
    int corner = (w->flags & (WFLG_SIZEGADGET | WFLG_HSCROLL)) ? SIDE_W : b_bottom(w);
    if (axis == 0)
    {
        *x = ox + ow - SIDE_W;
        *y = oy + oh - corner - (2 - dir) * SIDE_W;
    }
    else
    {
        *x = ox + ow - (3 - dir) * SIDE_W;
        *y = oy + oh - SIDE_W;
    }
}

static void gadget_box(struct ARastPort *rp, int x, int y, int w, int h, int bottom, int pressed);
static void draw_symbol(struct ARastPort *rp, const struct gadimg *g, int x, int y, int w, int h, int act);

static void draw_scrollers(struct ARastPort *rp, struct win *w, int act, uint32_t fill)
{
    for (int axis = 0; axis < 2; axis++)
    {
        if (!(w->flags & (axis ? WFLG_HSCROLL : WFLG_VSCROLL)))
            continue;
        int a0, a1, c0, c1, k0, k1;
        sc_groove(w, axis, &a0, &a1, &c0, &c1);
        sc_knob(w, axis, &k0, &k1);
        rp->apen = fill;
        if (axis == 0)
            aeth_rect_fill(rp, c0 - 1, a0 - 2, c1, a1 + 1);
        else
            aeth_rect_fill(rp, a0 - 1, c0 - 1, a1 + 1, c1);
        /* the knob: raised, in the safelight when the window is active */
        int x = axis ? k0 : c0, y = axis ? c0 : k0, kw = axis ? k1 - k0 : c1 - c0, kh = axis ? c1 - c0 : k1 - k0;
        rp->apen = act ? PEN_FILL : PEN_SHINE;
        aeth_rect_fill(rp, x, y, x + kw - 1, y + kh - 1);
        gadget_box(rp, x, y, kw, kh, 1, mode == KNOB_DRAG && grab == w && sc_axis == axis);
        for (int dir = 0; dir < 2; dir++)
        {
            int ax, ay;
            sc_arrow(w, axis, dir, &ax, &ay);
            rp->apen = fill;
            aeth_rect_fill(rp, ax, ay, ax + SIDE_W - 1, ay + SIDE_W - 1);
            gadget_box(rp, ax, ay, SIDE_W, SIDE_W, 1, mode == ARROW_PRESS && grab == w && sc_axis == axis && sc_dir == dir);
            draw_symbol(rp, axis ? (dir ? &g_right : &g_left) : (dir ? &g_down : &g_up), ax + 1, ay + 1, SIDE_W - 2, SIDE_W - 2, act);
        }
    }
}

/* a new top: kept in range, told to the program (IDCMP_IDCMPUPDATE), the border redrawn */
static void damage_win(struct win *w);
static void event(struct win *w, uint32_t cls, uint32_t code, uint32_t q, int mx, int my, const char *text);
static void sc_set_top(struct win *w, int axis, int top)
{
    int max = w->sc_total[axis] - w->sc_vis[axis];
    if (top > max) top = max;
    if (top < 0) top = 0;
    if (top == w->sc_top[axis])
        return;
    w->sc_top[axis] = top;
    damage_win(w);
    event(w, IDCMP_IDCMPUPDATE, (uint32_t)axis, 0, top, top, NULL);
}

static void sc_step(struct win *w, int axis, int dir)
{
    int step = w->sc_vis[axis] / 8;
    if (step < 1) step = 1;
    sc_set_top(w, axis, w->sc_top[axis] + (dir ? step : -step));
}

static void draw_window(struct win *w)
{
    struct ARastPort *rp = &srp;
    int ox = w->x, oy = w->y, ow = outer_w(w), oh = outer_h(w);
    int bt = b_top(w), bl = b_left(w), br = b_right(w), bb = b_bottom(w);

    if (!(w->flags & (WFLG_BORDERLESS | WFLG_POPUP)))
    {
        int act = (w == active);
        uint32_t fill = act ? PEN_LIGHT : PEN_FRAME_OFF;
        /* the frame, filled; the outer edge raised */
        rp->apen = fill;
        aeth_rect_fill(rp, ox, oy, ox + ow - 1, oy + bt - 1);
        aeth_rect_fill(rp, ox, oy + bt, ox + bl - 1, oy + oh - 1);
        aeth_rect_fill(rp, ox + ow - br, oy + bt, ox + ow - 1, oy + oh - 1);
        aeth_rect_fill(rp, ox, oy + oh - bb, ox + ow - 1, oy + oh - 1);
        gadget_box(rp, ox, oy, ow, oh, 1, 0);
        /* the inside's edge, recessed: dark above and left, light right and below; under an
         * active window's title a line of safelight */
        rp->apen = act ? PEN_FILL : PEN_SHADOW;
        aeth_rect_fill(rp, ox + 1, oy + bt - 1, ox + ow - 2, oy + bt - 1);
        rp->apen = PEN_SHADOW;
        aeth_rect_fill(rp, ox + bl - 1, oy + bt - 1, ox + bl - 1, oy + oh - bb - 1);
        rp->apen = PEN_SHINE;
        aeth_rect_fill(rp, ox + ow - br, oy + bt, ox + ow - br, oy + oh - bb);
        aeth_rect_fill(rp, ox + bl - 1, oy + oh - bb, ox + ow - br, oy + oh - bb);

        /* title bar gadgets: close at the left, zoom and depth at the right */
        int th = bt - 1, gw = gad_w(w), cw = close_w(w);
        int left = ox, right = ox + ow;
        if (w->flags & WFLG_CLOSEGADGET)
        {
            int pr = mode == CLOSE_PRESS && grab == w;
            gadget_box(rp, ox, oy, cw, th, 0, pr);
            draw_symbol(rp, &g_close, ox + 1, oy + 1, cw - 2, th - 1, act);
            left = ox + cw;
        }
        if (w->flags & WFLG_DEPTHGADGET)
        {
            right -= gw;
            gadget_box(rp, right, oy, gw, th, 0, mode == DEPTH_PRESS && grab == w);
            draw_symbol(rp, &g_depth, right + 1, oy + 1, gw - 2, th - 1, act);
        }
        if (w->flags & WFLG_SIZEGADGET)
        {
            right -= gw;
            gadget_box(rp, right, oy, gw, th, 0, mode == ZOOM_PRESS && grab == w);
            draw_symbol(rp, &g_zoom, right + 1, oy + 1, gw - 2, th - 1, act);
            /* the sizing gadget: the bottom-right corner of the right border */
            int sx = ox + ow - SIDE_W, sy = oy + oh - SIDE_W;
            rp->apen = fill;
            aeth_rect_fill(rp, sx, sy, sx + SIDE_W - 1, sy + SIDE_W - 1);
            gadget_box(rp, sx, sy, SIDE_W, SIDE_W, 1, mode == SIZE && grab == w);
            draw_symbol(rp, &g_size, sx + 1, sy + 1, SIDE_W - 2, SIDE_W - 2, act);
        }
        draw_scrollers(rp, w, act, fill);
        /* the drag bar between them: raised too; an inactive one a shade darker */
        if (!act)
        {
            rp->apen = PEN_TITLE_OFF;
            aeth_rect_fill(rp, left, oy, right - 1, oy + th - 1);
        }
        gadget_box(rp, left, oy, right - left, th, 0, 0);
        /* title: black, after a gap */
        int save_cx1 = rp->cx1;
        if (right - 4 < rp->cx1)
            rp->cx1 = right - 4 > rp->cx0 ? right - 4 : rp->cx0;
        rp->apen = act ? PEN_TEXT : PEN_DIM;   /* paper on the lamp; dimmed when inactive */
        rp->jam2 = 0;
        aeth_move(rp, left + font->width + 2, oy + 1 + (th - 1 - font->height) / 2 + font->baseline);
        aeth_text(rp, w->title, -1);
        rp->cx1 = save_cx1;
    }
    /* the inside: the program's pixels */
    if (w->buf)
        aeth_blit(rp, ox + bl, oy + bt, w->buf, w->iw, 0, 0, w->iw, w->ih);
}

static void draw_screen_bar(void)
{
    struct ARastPort *rp = &srp;
    rp->apen = PEN_LIGHT;
    aeth_rect_fill(rp, 0, 0, out.width - 1, bar_h - 2);
    rp->apen = PEN_SHINE;                       /* the bar is raised: a white line on top */
    aeth_rect_fill(rp, 0, 0, out.width - 1, 0);
    rp->apen = PEN_SHADOW;
    aeth_move(rp, 0, bar_h - 1);
    aeth_draw(rp, out.width - 1, bar_h - 1);
    rp->apen = PEN_TEXT;
    rp->jam2 = 0;
    aeth_move(rp, 6, (bar_h - font->height) / 2 + font->baseline);
    /* the active window's screen title when it is on this screen; else the last one shown here */
    if (active && active->scr == cur && active->stitle[0])
        snprintf(cur->last, sizeof(cur->last), "%s", active->stitle);
    aeth_text(rp, cur->last, -1);
    /* the screen's depth gadget, at the bar's right end */
    int gw = bar_h + 3, gx = out.width - gw;
    rp->apen = PEN_LIGHT;
    aeth_rect_fill(rp, gx, 1, out.width - 1, bar_h - 2);
    gadget_box(rp, gx, 0, gw, bar_h - 1, 0, 0);
    draw_symbol(rp, &g_depth, gx + 1, 1, gw - 2, bar_h - 2, 1);
}

/* the pointer: an arrow, red with a dark outline and a light edge */
static const char *arrow[] = {
    "KK..........",
    "KWK.........",
    "KRWK........",
    "KRRWK.......",
    "KRRRWK......",
    "KRRRRWK.....",
    "KRRRRRWK....",
    "KRRRRRRWK...",
    "KRRRRRRRWK..",
    "KRRRRRRRRWK.",
    "KRRRRRKKKKKK",
    "KRRKRRK.....",
    "KRK.KRRK....",
    "KK..KRRK....",
    "K....KRRK...",
    ".....KRRK...",
    "......KK....",
};
#define ARROW_W 12
#define ARROW_H 17

static uint32_t arrow_px(char c)
{
    /* the safelight pointer: red fill, a near-black outline, an ember edge */
    return c == 'K' ? 0xFF000000u | PEN_SHADOW : c == 'W' ? 0xFF000000u | PEN_HIGHLIGHT : c == 'R' ? 0xFF000000u | PEN_FILL : 0;
}

/* the pointer, drawn on the display when there is no hardware one */
static void draw_soft_pointer(int x0, int y0, int x1, int y1)
{
    for (int y = 0; y < ARROW_H; y++)
        for (int x = 0; x < ARROW_W; x++)
        {
            uint32_t c = arrow_px(arrow[y][x]);
            int X = dpx + x, Y = dpy + y;
            if (c && X >= x0 && X < x1 && Y >= y0 && Y < y1)
                frame[(size_t)Y * out.width + X] = c & 0xFFFFFF;
        }
}

/* one screen's picture, where it changed */
static void compose_screen(void)
{
    if (dirty_x1 < 0)
        return;
    int x0 = dirty_x0 < 0 ? 0 : dirty_x0, y0 = dirty_y0 < 0 ? 0 : dirty_y0;
    int x1 = dirty_x1 > out.width ? out.width : dirty_x1, y1 = dirty_y1 > out.height ? out.height : dirty_y1;
    dirty_x0 = dirty_y0 = 1 << 30;
    dirty_x1 = dirty_y1 = -1;
    if (x1 <= x0 || y1 <= y0)
        return;
    aeth_set_clip(&srp, x0, y0, x1, y1);
    srp.apen = PEN_DESKTOP;
    aeth_rect_fill(&srp, x0, y0, x1 - 1, y1 - 1);
    for (int i = 0; i < nwins; i++)
    {
        struct win *w = wins[i];
        if (w->x < x1 && w->y < y1 && w->x + outer_w(w) > x0 && w->y + outer_h(w) > y0)
            draw_window(w);
    }
    if (y0 < bar_h)
    {
        if (menu_win && menu_win->scr == cur)
            menu_draw_bar(menu_win->menu, &srp, font, bar_h, out.width, &mst);
        else
            draw_screen_bar();
    }
    if (menu_win && menu_win->scr == cur)
        menu_draw_box(menu_win->menu, &srp, font, &mst, &mbx, &mby, &mbw, &mbh);
    aeth_set_clip(&srp, 0, 0, out.width, out.height);
    fdamage(x0, y0 + cur->sy, x1 - x0, y1 - y0);
}

/* the display: the screens one over the other (each from its top down, the ones in front
 * covering), black where there is none; the dragged icon and the pointer over them */
static void compose(void)
{
    struct screen *keep = cur;
    for (int i = 0; i < nscreens; i++)
    {
        cur = screens[i];
        compose_screen();
    }
    cur = keep;
    if (fx1 < 0)
        return;
    int x0 = fx0 < 0 ? 0 : fx0, y0 = fy0 < 0 ? 0 : fy0;
    int x1 = fx1 > out.width ? out.width : fx1, y1 = fy1 > out.height ? out.height : fy1;
    fx0 = fy0 = 1 << 30;
    fx1 = fy1 = -1;
    if (x1 <= x0 || y1 <= y0)
        return;
    for (int y = y0; y < y1; y++)
    {
        struct screen *sc = screen_at(y);
        uint32_t *d = frame + (size_t)y * out.width + x0;
        if (sc)
            memcpy(d, sc->pix + (size_t)(y - sc->sy) * out.width + x0, (size_t)(x1 - x0) * 4);
        else
            memset(d, 0, (size_t)(x1 - x0) * 4);
    }
    if (drag_img)
    {
        /* the dragged icon, half transparent, as Workbench 3.x shows it */
        int ix = dpx - drag_hx, iy = dpy - drag_hy;
        for (int y = 0; y < drag_h; y++)
        {
            int sy = iy + y;
            if (sy < y0 || sy >= y1)
                continue;
            for (int x = 0; x < drag_w; x++)
            {
                int sx = ix + x;
                uint32_t c = drag_img[y * drag_w + x];
                if (sx < x0 || sx >= x1 || !(c >> 24))
                    continue;
                uint32_t *d = &frame[(size_t)sy * out.width + sx];
                *d = (((*d & 0xFEFEFE) >> 1) + ((c & 0xFEFEFE) >> 1));
            }
        }
    }
    if (!out.hw_cursor)
        draw_soft_pointer(x0, y0, x1, y1);
    out_flush(&out, frame, x0, y0, x1 - x0, y1 - y0);
}

/* ------------------------------------------------------------------ clients */

static int send_msg(int ci, const struct dmsg *m, int fd)
{
    char cbuf[CMSG_SPACE(sizeof(int))];
    struct iovec iov = { (void *)m, sizeof(*m) };
    struct msghdr mh = { 0 };
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    if (fd >= 0)
    {
        memset(cbuf, 0, sizeof(cbuf));
        mh.msg_control = cbuf;
        mh.msg_controllen = sizeof(cbuf);
        struct cmsghdr *c = CMSG_FIRSTHDR(&mh);
        c->cmsg_level = SOL_SOCKET;
        c->cmsg_type = SCM_RIGHTS;
        c->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(c), &fd, sizeof(int));
    }
    if (clients[ci].fd < 0)
        return -1;
    /* never block the display on a slow program: drop the event instead */
    return sendmsg(clients[ci].fd, &mh, MSG_NOSIGNAL | MSG_DONTWAIT) < 0 ? -1 : 0;
}

static void event(struct win *w, uint32_t cls, uint32_t code, uint32_t q, int mx, int my, const char *text)
{
    if (!w || !(w->idcmp & cls))
        return;
    struct dmsg m = { .type = DM_EVENT, .win = w->id, .e = cls, .f = code, .a = (int32_t)q, .b = mx, .c = my,
                      .d = (int32_t)((uint32_t)dpx << 16 | ((uint32_t)dpy & 0xFFFF)) };   /* the pointer on the display */
    if (text)
        snprintf(m.text, sizeof(m.text), "%s", text);
    send_msg(w->client, &m, -1);
}

/* CHANGEWINDOW: where the inside is now on the screen */
static void changed_window(struct win *w)
{
    /* sent whatever the window asked for: libaether keeps LeftEdge/TopEdge with it */
    if (!w)
        return;
    uint32_t keep = w->idcmp;
    w->idcmp |= IDCMP_CHANGEWINDOW;
    char outer[32];
    snprintf(outer, sizeof(outer), "%d %d", w->x, w->y);      /* the frame's corner, as Window->LeftEdge */
    event(w, IDCMP_CHANGEWINDOW, 0, 0, w->x + b_left(w), w->y + b_top(w), outer);
    w->idcmp = keep;
}

/* MENUPICK, with the picked item's flags now (check marks) in d */
static void menu_event(struct win *w, uint32_t code, uint32_t q)
{
    if (!w || !(w->idcmp & IDCMP_MENUPICK))
        return;
    struct mitem *it = w->menu ? menu_item(w->menu, code) : NULL;
    struct dmsg m = { .type = DM_EVENT, .win = w->id, .e = IDCMP_MENUPICK, .f = code, .a = (int32_t)q,
                      .d = it ? it->flags : 0 };
    send_msg(w->client, &m, -1);
}

static int new_buffer(struct win *w, int iw, int ih)
{
    size_t size = (size_t)iw * ih * 4;
    /* sealed: the program cannot shrink the buffer under the display (no SIGBUS here) */
    int fd = memfd_create("aether-window", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (fd < 0 || ftruncate(fd, (off_t)(size ? size : 4)) < 0 ||
        fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL) < 0)
    {
        if (fd >= 0)
            close(fd);
        return -1;
    }
    uint32_t *p = mmap(NULL, size ? size : 4, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED)
    {
        close(fd);
        return -1;
    }
    for (size_t i = 0; i < (size_t)iw * ih; i++)
        p[i] = PEN_BACKGROUND;
    if (w->buf)
        munmap(w->buf, w->size ? w->size : 4);
    if (w->memfd >= 0)
        close(w->memfd);
    w->buf = p;
    w->size = size;
    w->memfd = fd;
    w->iw = iw;
    w->ih = ih;
    return 0;
}

static void set_active(struct win *w)
{
    if (w == active)
        return;
    if (active)
    {
        event(active, IDCMP_INACTIVEWINDOW, 0, 0, 0, 0, NULL);
        damage_win(active);
    }
    struct win *old = active;
    active = w;
    /* the screen title follows the active window */
    damage_screen_bar(old ? old->scr : NULL);
    damage_screen_bar(w ? w->scr : cur);
    if (w)
    {
        event(w, IDCMP_ACTIVEWINDOW, 0, 0, 0, 0, NULL);
        damage_win(w);
    }
}

static void raise_win(struct win *w, int front)
{
    struct screen *keep = cur;
    cur = w->scr;
    int i;
    for (i = 0; i < nwins && wins[i] != w; i++)
        ;
    if (i == nwins)
    {
        cur = keep;
        return;
    }
    memmove(&wins[i], &wins[i + 1], (size_t)(nwins - i - 1) * sizeof(wins[0]));
    if (front)
        wins[nwins - 1] = w;
    else
    {
        /* behind everything but backdrop windows */
        int k = 0;
        while (k < nwins - 1 && (wins[k]->flags & WFLG_BACKDROP))
            k++;
        memmove(&wins[k + 1], &wins[k], (size_t)(nwins - 1 - k) * sizeof(wins[0]));
        wins[k] = w;
    }
    damage_win(w);
    cur = keep;
}

static void remove_win(struct win *w)
{
    struct screen *keep = cur;
    cur = w->scr;
    int i;
    for (i = 0; i < nwins && wins[i] != w; i++)
        ;
    if (i == nwins)
    {
        cur = keep;
        return;
    }
    damage_win(w);
    memmove(&wins[i], &wins[i + 1], (size_t)(nwins - i - 1) * sizeof(wins[0]));
    nwins--;
    if (grab == w)
    {
        grab = NULL;
        mode = NONE;
    }
    if (active == w)
    {
        active = NULL;
        /* the topmost window that is left becomes active, as a convenience */
        if (nwins)
            set_active(wins[nwins - 1]);
    }
    if (menu_win == w)
    {
        menu_win = NULL;
        damage(0, 0, out.width, bar_h);
        damage(mbx, mby, mbw, mbh);
    }
    menu_free(w->menu);
    if (w->buf)
        munmap(w->buf, w->size ? w->size : 4);
    if (w->memfd >= 0)
        close(w->memfd);
    free(w);
    cur = screen_by_id(keep->id) ? keep : screens[0];
}

static struct win *by_id(int ci, int id)
{
    for (int k = 0; k < nscreens; k++)
        for (int i = 0; i < screens[k]->n; i++)
            if (screens[k]->w[i]->id == id && screens[k]->w[i]->client == ci)
                return screens[k]->w[i];
    return NULL;
}

/* a screen goes when it holds no windows any more */
static void close_screen(struct screen *sc)
{
    if (!sc || sc->client < 0 || sc->n)
        return;
    int i;
    for (i = 0; i < nscreens && screens[i] != sc; i++)
        ;
    if (i == nscreens)
        return;
    memmove(&screens[i], &screens[i + 1], (size_t)(nscreens - i - 1) * sizeof(screens[0]));
    nscreens--;
    if (cur == sc)
        cur = screens[0];
    if (grab_scr == sc)
    {
        grab_scr = NULL;
        mode = NONE;
    }
    free(sc->pix);
    free(sc);
    fdamage(0, 0, out.width, out.height);
}

static void clamp_pos(struct win *w)
{
    if (w->x + outer_w(w) > out.width) w->x = out.width - outer_w(w);
    if (w->y + outer_h(w) > out.height) w->y = out.height - outer_h(w);
    if (w->x < 0) w->x = 0;
    if (w->y < bar_h) w->y = bar_h;
}

static void write_ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return;
    fprintf(f, "P6\n%d %d\n255\n", out.width, out.height);
    for (int i = 0; i < out.width * out.height; i++)
    {
        uint32_t c = frame[i];
        unsigned char rgb[3] = { (unsigned char)(c >> 16), (unsigned char)(c >> 8), (unsigned char)c };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static void pointer_to(int x, int y);
static void button(int b, int down);
static void key(int code, int down, uint32_t q, const char *text);

static void client_msg(int ci)
{
    struct dmsg m;
    char cbuf[CMSG_SPACE(sizeof(int))];
    struct iovec iov = { &m, sizeof(m) };
    struct msghdr mh = { 0 };
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    mh.msg_control = cbuf;
    mh.msg_controllen = sizeof(cbuf);
    int mfd = -1;
    ssize_t n = recvmsg(clients[ci].fd, &mh, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
    for (struct cmsghdr *c = n > 0 ? CMSG_FIRSTHDR(&mh) : NULL; c; c = CMSG_NXTHDR(&mh, c))
        if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS)
            memcpy(&mfd, CMSG_DATA(c), sizeof(int));
    if (n <= 0)
    {
        if (n == 0 || (errno != EAGAIN && errno != EINTR))
        {
            /* the program ended: its windows go, then its screens */
            for (int k = nscreens - 1; k >= 0; k--)
                for (int i = screens[k]->n - 1; i >= 0; i--)
                    if (screens[k]->w[i]->client == ci)
                        remove_win(screens[k]->w[i]);
            for (int k = nscreens - 1; k >= 0; k--)
                if (screens[k]->client == ci)
                    close_screen(screens[k]);
            clients[ci].screen = 0;
            close(clients[ci].fd);
            clients[ci].fd = -1;
        }
        return;
    }
    if (n != sizeof(m))
    {
        if (mfd >= 0)
            close(mfd);
        return;
    }
    m.text[sizeof(m.text) - 1] = 0;
    struct win *w = by_id(ci, m.win);
    if (w)
        cur = w->scr;                       /* its screen is the one worked on */
    switch (m.type)
    {
    case DM_SET_MENU:
        if (w && mfd >= 0 && m.a > 0 && m.a <= 256 * 1024)
        {
            char *text = malloc((size_t)m.a);
            ssize_t got = pread(mfd, text, (size_t)m.a, 0);
            if (got > 0)
            {
                if (menu_win == w)
                {
                    menu_win = NULL;
                    damage(0, 0, out.width, bar_h);
                    damage(mbx, mby, mbw, mbh);
                }
                menu_free(w->menu);
                w->menu = menu_parse(text, (size_t)got);
                w->idcmp |= IDCMP_MENUPICK;
            }
            free(text);
        }
        else if (w && m.a == 0)
        {
            menu_free(w->menu);
            w->menu = NULL;
        }
        break;
    case DM_CLIP_SET:
        /* the clipboard: text, kept by the display for every program */
        if (mfd >= 0 && m.a >= 0 && m.a <= 16 * 1024 * 1024)
        {
            char *t = malloc((size_t)m.a + 1);
            ssize_t got = m.a ? pread(mfd, t, (size_t)m.a, 0) : 0;
            if (got >= 0)
            {
                t[got] = 0;
                free(clip);
                clip = t;
                clip_len = (size_t)got;
            }
            else
                free(t);
        }
        break;
    case DM_CLIP_GET:
    {
        struct dmsg r = { .type = DM_CLIP, .a = 0 };
        int cfd = -1;
        if (clip_len)
        {
            cfd = memfd_create("aether-clip", MFD_CLOEXEC);
            if (cfd >= 0 && write(cfd, clip, clip_len) == (ssize_t)clip_len)
                r.a = (int32_t)clip_len;
        }
        send_msg(ci, &r, r.a ? cfd : -1);
        if (cfd >= 0)
            close(cfd);
        break;
    }
    case DM_DRAG_IMAGE:
        if (drag_img)
            damage(px - drag_hx, py - drag_hy, drag_w, drag_h);
        free(drag_img);
        drag_img = NULL;
        if (mfd >= 0 && m.a > 0 && m.b > 0 && m.a <= 256 && m.b <= 256)
        {
            size_t sz = (size_t)m.a * m.b * 4;
            drag_img = malloc(sz);
            if (pread(mfd, drag_img, sz, 0) == (ssize_t)sz)
            {
                drag_w = m.a;
                drag_h = m.b;
                drag_hx = m.c;
                drag_hy = m.d;
                damage(px - drag_hx, py - drag_hy, drag_w, drag_h);
            }
            else
            {
                free(drag_img);
                drag_img = NULL;
            }
        }
        break;
    case DM_SET_SIZE:
        if (w && m.c > 0 && m.d > 0 && m.c <= 8192 && m.d <= 8192)
        {
            damage_win(w);
            if (new_buffer(w, m.c, m.d) == 0)
            {
                struct dmsg r = { .type = DM_NEWSIZE, .win = w->id, .c = m.c, .d = m.d, .a = 1 };
                send_msg(ci, &r, w->memfd);
            }
            if (!(w->flags & WFLG_POPUP))
                clamp_pos(w);
            damage_win(w);
        }
        break;
    case DM_SET_SCROLL:
        if (w && m.a >= 0 && m.a < 2)
        {
            int ax = m.a;
            w->sc_total[ax] = m.b > 0 ? m.b : 0;
            w->sc_vis[ax] = m.c > 0 ? m.c : 0;
            int max = w->sc_total[ax] - w->sc_vis[ax];
            w->sc_top[ax] = m.d < 0 ? 0 : m.d > max ? (max > 0 ? max : 0) : m.d;
            damage_win(w);
        }
        break;
    case DM_MOVE_WINDOW:
        if (w)
        {
            damage_win(w);
            w->x = m.a;
            w->y = m.b;
            if (!(w->flags & WFLG_POPUP))
                clamp_pos(w);
            damage_win(w);
            changed_window(w);
        }
        break;
    case DM_WIN_AT:
    {
        /* a place on the display: the screen there, then its windows */
        struct dmsg r = { .type = DM_WIN_AT_R, .win = 0 };
        struct screen *sc = screen_at(m.b);
        if (sc)
            m.b -= sc->sy;
        for (int i = sc ? sc->n - 1 : -1; i >= 0; i--)
        {
            struct win *t = sc->w[i];
            if (m.a >= t->x && m.b >= t->y && m.a < t->x + outer_w(t) && m.b < t->y + outer_h(t))
            {
                r.win = t->client == ci ? t->id : -1;
                r.c = m.a - t->x - b_left(t);
                r.d = m.b - t->y - b_top(t);
                break;
            }
        }
        send_msg(ci, &r, -1);
        break;
    }
    case DM_MENU_FLAGS:
        if (w && w->menu)
            menu_set_flags(w->menu, (uint32_t)m.a, (uint16_t)m.b);
        break;
    case DM_SCREEN_INFO:
    {
        struct dmsg r = { .type = DM_SCREEN, .c = out.width, .d = out.height };
        send_msg(ci, &r, -1);
        break;
    }
    case DM_OPEN_WINDOW:
    {
        struct dmsg r = { .type = DM_WINDOW, .a = -1 };
        if (nwins < MAXWIN && m.c > 0 && m.d > 0 && m.c <= 8192 && m.d <= 8192)
        {
            struct win *nw = calloc(1, sizeof(*nw));
            nw->memfd = -1;
            nw->id = next_id++;
            nw->client = ci;
            nw->flags = m.e;
            nw->idcmp = m.f | IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE;
            snprintf(nw->title, sizeof(nw->title), "%s", m.text);
            /* on the program's screen (a popup on its parent's), else the Workbench */
            struct win *pw = (nw->flags & WFLG_POPUP) ? by_id(ci, m.win) : NULL;
            nw->scr = pw ? pw->scr : clients[ci].screen ? screen_by_id(clients[ci].screen) : NULL;
            if (!nw->scr)
                nw->scr = screens_wb();
            cur = nw->scr;
            int iw = m.c, ih = m.d;
            if (iw > out.width - b_left(nw) - b_right(nw)) iw = out.width - b_left(nw) - b_right(nw);
            if (ih > out.height - bar_h - b_top(nw) - b_bottom(nw)) ih = out.height - bar_h - b_top(nw) - b_bottom(nw);
            if (new_buffer(nw, iw, ih) == 0)
            {
                struct win *parent = (nw->flags & WFLG_POPUP) ? by_id(ci, m.win) : NULL;
                if (parent)
                {
                    /* a popup: placed against its parent's inside */
                    nw->x = parent->x + b_left(parent) + m.a;
                    nw->y = parent->y + b_top(parent) + m.b;
                }
                else if (m.a < 0 || m.b < 0)
                {
                    /* cascade from the top left */
                    static int cascade;
                    nw->x = 24 + (cascade % 8) * 24;
                    nw->y = bar_h + 12 + (cascade % 8) * 24;
                    cascade++;
                }
                else
                {
                    nw->x = m.a;
                    nw->y = m.b;
                }
                if (nw->flags & WFLG_POPUP)
                {
                    /* inside the screen, as a menu: moved, not shrunk */
                    if (nw->x + outer_w(nw) > out.width) nw->x = out.width - outer_w(nw);
                    if (nw->y + outer_h(nw) > out.height) nw->y = out.height - outer_h(nw);
                    if (nw->x < 0) nw->x = 0;
                    if (nw->y < 0) nw->y = 0;
                }
                else
                    clamp_pos(nw);
                nw->zx = 0;
                nw->zy = bar_h;
                nw->ziw = out.width - b_left(nw) - b_right(nw);
                nw->zih = out.height - bar_h - b_top(nw) - b_bottom(nw);
                wins[nwins++] = nw;
                if (nw->flags & WFLG_BACKDROP)
                    raise_win(nw, 0);
                r.a = 0;
                r.win = nw->id;
                r.c = nw->iw;
                r.d = nw->ih;
                send_msg(ci, &r, nw->memfd);
                if (nw->flags & WFLG_ACTIVATE)
                    set_active(nw);
                damage_win(nw);
                changed_window(nw);
                break;
            }
            free(nw);
        }
        send_msg(ci, &r, -1);
        break;
    }
    case DM_CLOSE_WINDOW:
        if (w)
            remove_win(w);
        break;
    case DM_OPEN_SCREEN:
    {
        struct screen *sc = new_screen(ci, m.text);
        struct dmsg rr = { .type = DM_SCREEN_ID, .a = sc ? sc->id : -1 };
        send_msg(ci, &rr, -1);
        break;
    }
    case DM_USE_SCREEN:
    {
        struct screen *sc = screen_by_id(m.a);
        clients[ci].screen = sc && (sc->client == ci || sc->client < 0) ? m.a : 0;
        break;
    }
    case DM_CLOSE_SCREEN:
    {
        struct screen *sc = screen_by_id(m.a);
        if (sc && sc->client == ci)
            close_screen(sc);
        break;
    }
    case DM_REFRESH:
        if (w)
        {
            int x = m.a, y = m.b, ww = m.c, hh = m.d;
            if (ww <= 0 || hh <= 0) { x = 0; y = 0; ww = w->iw; hh = w->ih; }
            damage(w->x + b_left(w) + x, w->y + b_top(w) + y, ww, hh);
        }
        break;
    case DM_SET_TITLE:
        if (w)
        {
            if (m.b == 1)
            {
                /* the screen title of this window */
                snprintf(w->stitle, sizeof(w->stitle), "%s", m.text);
                if (w == active)
                    damage(0, 0, out.width, bar_h);
            }
            else
            {
                snprintf(w->title, sizeof(w->title), "%s", m.text);
                damage(w->x, w->y, outer_w(w), b_top(w));
            }
        }
        break;
    case DM_SCREENSHOT:
        if (testing)
        {
            compose();
            write_ppm(m.text);
            struct dmsg r = { .type = DM_SCREEN, .c = out.width, .d = out.height };
            send_msg(ci, &r, -1);         /* done */
        }
        break;
    case DM_INJECT_KEY:
        if (testing)
        {
            /* test keys: with text, that text; without, through the keymap (xkbcommon) */
            static uint32_t tq;
            const char *t = m.text[0] ? m.text : NULL;
            if (!t)
            {
                static char kt[16];
                uint32_t q;
                in_test_key(m.a, m.b, kt, sizeof(kt), &q);
                key(m.a, m.b, q, m.b && kt[0] ? kt : NULL);
                break;
            }
            if (m.a == KEY_LEFTSHIFT) { if (m.b) tq |= IEQUALIFIER_LSHIFT; else tq &= ~IEQUALIFIER_LSHIFT; }
            if (m.a == KEY_LEFTCTRL) { if (m.b) tq |= IEQUALIFIER_CONTROL; else tq &= ~IEQUALIFIER_CONTROL; }
            key(m.a, m.b, tq, m.b ? t : NULL);
        }
        break;
    case DM_INJECT_MOUSE:
        if (testing)
        {
            pointer_to(m.a, m.b);
            for (int b = 0; b < 3; b++)
                if (((m.c >> b) & 1) != ((pbuttons >> b) & 1))
                    button(b, (m.c >> b) & 1);
        }
        break;
    }
    if (mfd >= 0)
        close(mfd);
}

/* ------------------------------------------------------------------ interaction */

static struct win *win_at(int x, int y)
{
    for (int i = nwins - 1; i >= 0; i--)
    {
        struct win *w = wins[i];
        if (x >= w->x && y >= w->y && x < w->x + outer_w(w) && y < w->y + outer_h(w))
            return w;
    }
    return NULL;
}

static void pointer_to(int x, int y)
{
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= out.width) x = out.width - 1;
    if (y >= out.height) y = out.height - 1;
    if (!out.hw_cursor)
    {
        fdamage(dpx, dpy, ARROW_W, ARROW_H);
        fdamage(x, y, ARROW_W, ARROW_H);
    }
    if (drag_img)
    {
        fdamage(dpx - drag_hx, dpy - drag_hy, drag_w, drag_h);
        fdamage(x - drag_hx, y - drag_hy, drag_w, drag_h);
    }
    dpx = x;
    dpy = y;
    out_cursor_move(&out, x, y);
    /* the screen the pointer works on: the one held, else the one under it */
    if (mode == SCREEN_DRAG && grab_scr)
    {
        int ny = dpy - grab_dy;
        if (ny < 0) ny = 0;
        if (ny > out.height - bar_h) ny = out.height - bar_h;
        if (ny != grab_scr->sy)
        {
            grab_scr->sy = ny;
            fdamage(0, 0, out.width, out.height);
        }
        cur = grab_scr;
        return;
    }
    cur = grab ? grab->scr : menu_win ? menu_win->scr : screen_at(dpy) ? screen_at(dpy) : screens[0];

    if (menu_win)
    {
        struct menustate before = mst;
        if (menu_hit(menu_win->menu, bar_h, px, py, &mst))
        {
            damage(mbx, mby, mbw, mbh);
            if (before.menu != mst.menu)
                damage(0, 0, out.width, bar_h);
            int x, y, w, h;
            /* the new box: drawn clipped to nothing first, to learn its size */
            struct ARastPort tmp = srp;
            aeth_set_clip(&tmp, 0, 0, 0, 0);
            menu_draw_box(menu_win->menu, &tmp, font, &mst, &x, &y, &w, &h);
            damage(x, y, w, h);
        }
        return;
    }
    if (mode == KNOB_DRAG && grab)
    {
        int a0, a1, c0, c1, k0, k1;
        sc_groove(grab, sc_axis, &a0, &a1, &c0, &c1);
        sc_knob(grab, sc_axis, &k0, &k1);
        int len = a1 - a0, kl = k1 - k0, range = grab->sc_total[sc_axis] - grab->sc_vis[sc_axis];
        int pos = (sc_axis ? px : py) - sc_grab - a0;
        if (len > kl && range > 0)
            sc_set_top(grab, sc_axis, (int)(((long)pos * range + (len - kl) / 2) / (len - kl)));
        return;
    }
    if (mode == DRAG && grab)
    {
        damage_win(grab);
        grab->x = px - grab_dx;
        grab->y = py - grab_dy;
        clamp_pos(grab);
        damage_win(grab);
    }
    else if (mode == SIZE && grab)
    {
        /* the new size shows when the button goes up; meanwhile the frame follows as an outline */
        damage(grab->x, grab->y, size_w, size_h);
        size_w = px - grab->x + grab_dx;
        size_h = py - grab->y + grab_dy;
        if (size_w < 80) size_w = 80;
        if (size_h < b_top(grab) + b_bottom(grab) + 16) size_h = b_top(grab) + b_bottom(grab) + 16;
        damage(grab->x, grab->y, size_w + 1, size_h + 1);
    }
    else if (active && (active->idcmp & IDCMP_MOUSEMOVE) && (active->flags & WFLG_REPORTMOUSE || mode == INSIDE_PRESS))
        event(active, IDCMP_MOUSEMOVE, 0, 0, px - active->x - b_left(active), py - active->y - b_top(active), NULL);
}

static void resize_win(struct win *w, int iw, int ih)
{
    if (iw == w->iw && ih == w->ih)
        return;
    damage_win(w);
    if (new_buffer(w, iw, ih) == 0)
    {
        struct dmsg r = { .type = DM_NEWSIZE, .win = w->id, .c = iw, .d = ih };
        send_msg(w->client, &r, w->memfd);
    }
    clamp_pos(w);
    damage_win(w);
}

static void button(int b, int down)
{
    if (down)
        pbuttons |= 1 << b;
    else
        pbuttons &= ~(1 << b);

    if (b == 1 && down && active && active->menu && mode == NONE)
    {
        /* the menu button: the active window's menus in its screen's bar */
        menu_win = active;
        cur = active->scr;
        mst = (struct menustate){ -1, -1, -1 };
        mbw = mbh = 0;
        menu_layout(menu_win->menu, font, bar_h, out.width, out.height);
        damage(0, 0, out.width, bar_h);
        pointer_to(dpx, dpy);
        return;
    }
    if (b == 1 && !down && menu_win)
    {
        struct win *w = menu_win;
        uint32_t code = menu_select(w->menu, &mst);
        menu_win = NULL;
        cur = w->scr;
        damage(0, 0, out.width, bar_h);
        damage(mbx, mby, mbw, mbh);
        menu_event(w, code, 0);
        return;
    }
    if (b != 0)
    {
        /* right and middle without a menu: to the active window */
        if (active)
            event(active, IDCMP_MOUSEBUTTONS, b == 1 ? (down ? MENUDOWN : MENUUP) : (down ? MIDDLEDOWN : MIDDLEUP), 0,
                  px - active->x - b_left(active), py - active->y - b_top(active), NULL);
        return;
    }

    if (down)
    {
        struct win *w = screen_at(dpy) ? win_at(px, py) : NULL;
        if (!w && screen_at(dpy) && py < bar_h)
        {
            /* the screen's bar: its depth gadget, or a drag to move the screen up and down */
            if (px >= out.width - (bar_h + 3))
                screen_depth(cur, cur != screens[nscreens - 1]);
            else
            {
                mode = SCREEN_DRAG;
                grab_scr = cur;
                grab_dy = dpy - cur->sy;
            }
            return;
        }
        if (!w)
        {
            /* screen bar depth gadget: windows all to the back / front is not ours to do; nothing */
            set_active(NULL);
            return;
        }
        set_active(w);
        int lx = px - w->x, ly = py - w->y;
        int gw = gad_w(w), ow = outer_w(w), oh = outer_h(w);
        grab = w;
        if (!(w->flags & (WFLG_BORDERLESS | WFLG_POPUP)) && ly < b_top(w))
        {
            int right = ow;
            if ((w->flags & WFLG_CLOSEGADGET) && lx < close_w(w)) { mode = CLOSE_PRESS; damage_win(w); return; }
            if (w->flags & WFLG_DEPTHGADGET) { right -= gw; if (lx >= right) { mode = DEPTH_PRESS; damage_win(w); return; } }
            if (w->flags & WFLG_SIZEGADGET) { right -= gw; if (lx >= right) { mode = ZOOM_PRESS; damage_win(w); return; } }
            if (w->flags & WFLG_DRAGBAR) { mode = DRAG; grab_dx = lx; grab_dy = ly; return; }
        }
        /* border scrollers: arrows, the knob, the groove (a page) */
        for (int axis = 0; axis < 2; axis++)
        {
            if (!(w->flags & (axis ? WFLG_HSCROLL : WFLG_VSCROLL)))
                continue;
            for (int dir = 0; dir < 2; dir++)
            {
                int ax, ay;
                sc_arrow(w, axis, dir, &ax, &ay);
                if (px >= ax && px < ax + SIDE_W && py >= ay && py < ay + SIDE_W)
                {
                    mode = ARROW_PRESS;
                    sc_axis = axis;
                    sc_dir = dir;
                    sc_step(w, axis, dir);
                    damage_win(w);
                    return;
                }
            }
            int a0, a1, c0, c1, k0, k1;
            sc_groove(w, axis, &a0, &a1, &c0, &c1);
            int along = axis ? px : py, across = axis ? py : px;
            if (along >= a0 && along < a1 && across >= c0 - 2 && across < c1 + 2)
            {
                sc_knob(w, axis, &k0, &k1);
                if (along >= k0 && along < k1)
                {
                    mode = KNOB_DRAG;
                    sc_axis = axis;
                    sc_grab = along - k0;
                    damage_win(w);
                }
                else
                {
                    /* a page towards the pointer */
                    sc_set_top(w, axis, w->sc_top[axis] + (along < k0 ? -w->sc_vis[axis] : w->sc_vis[axis]));
                    mode = NONE;
                }
                return;
            }
        }
        if ((w->flags & WFLG_SIZEGADGET) && lx >= ow - SIDE_W && ly >= oh - SIDE_W)
        {
            mode = SIZE;
            grab_dx = ow - lx;
            grab_dy = oh - ly;
            size_w = ow;
            size_h = oh;
            return;
        }
        int ix = lx - b_left(w), iy = ly - b_top(w);
        if (ix >= 0 && iy >= 0 && ix < w->iw && iy < w->ih)
        {
            mode = INSIDE_PRESS;
            event(w, IDCMP_MOUSEBUTTONS, SELECTDOWN, 0, ix, iy, NULL);
        }
        else
            mode = NONE;
        return;
    }

    /* release */
    if (mode == SCREEN_DRAG)
    {
        mode = NONE;
        grab_scr = NULL;
        return;
    }
    struct win *w = grab;
    int was = mode;
    mode = NONE;
    grab = NULL;
    if (!w)
        return;
    int lx = px - w->x, ly = py - w->y, gw = gad_w(w), ow = outer_w(w);
    int on_bar = ly >= 0 && ly < b_top(w);
    switch (was)
    {
    case DRAG:
        changed_window(w);
        break;
    case CLOSE_PRESS:
        damage_win(w);
        if (on_bar && lx >= 0 && lx < close_w(w))
            event(w, IDCMP_CLOSEWINDOW, 0, 0, 0, 0, NULL);
        break;
    case DEPTH_PRESS:
        damage_win(w);
        if (on_bar && lx >= ow - gw && lx < ow)
            raise_win(w, wins[nwins - 1] != w);
        break;
    case ZOOM_PRESS:
        damage_win(w);
        if (on_bar)
        {
            int ox = w->x, oy = w->y, oiw = w->iw, oih = w->ih;
            w->x = w->zx;
            w->y = w->zy;
            resize_win(w, w->ziw, w->zih);
            w->zx = ox; w->zy = oy; w->ziw = oiw; w->zih = oih;
            damage_win(w);
            changed_window(w);
        }
        break;
    case SIZE:
        damage(w->x, w->y, size_w + 1, size_h + 1);
        resize_win(w, size_w - b_left(w) - b_right(w), size_h - b_top(w) - b_bottom(w));
        changed_window(w);
        break;
    case INSIDE_PRESS:
        event(w, IDCMP_MOUSEBUTTONS, SELECTUP, 0, px - w->x - b_left(w), py - w->y - b_top(w), NULL);
        break;
    case KNOB_DRAG:
    case ARROW_PRESS:
        damage_win(w);
        break;
    }
}

static void key(int code, int down, uint32_t q, const char *text)
{
    /* left Amiga + M: the front screen to the back; left Amiga + N: the Workbench to the front */
    if (down && text && (q & IEQUALIFIER_LCOMMAND) && (text[0] == 'm' || text[0] == 'M' || text[0] == 'n' || text[0] == 'N'))
    {
        if (text[0] == 'm' || text[0] == 'M')
        {
            if (nscreens > 1)
                screen_depth(screens[nscreens - 1], 0);
        }
        else
        {
            struct screen *wb = screens_wb();
            wb->sy = 0;
            screen_depth(wb, 1);
        }
        return;
    }
    if (!active)
        return;
    /* Amiga-key shortcuts of the active window's menu (right or left Amiga: PC laptops often have
     * only the left Windows key) */
    if (down && text && text[0] && active->menu && (q & (IEQUALIFIER_RCOMMAND | IEQUALIFIER_LCOMMAND)))
    {
        uint32_t c = menu_shortcut(active->menu, text);
        if (c != MENUNULL)
        {
            menu_event(active, c, q);
            return;
        }
    }
    event(active, IDCMP_RAWKEY, (uint32_t)code | (down ? 0 : IEQUALIFIER_RELEASE), q, 0, 0, text);
    if (down && text && text[0])
        event(active, IDCMP_VANILLAKEY, (unsigned char)text[0], q, 0, 0, text);
}

/* the sizing outline, drawn over the composed screen */
static void draw_overlay(void)
{
    if (mode != SIZE || !grab)
        return;
    struct ARastPort rp;
    aeth_init_rastport(&rp, frame, out.width, out.height, out.width);
    int x = grab->x, y = grab->y + grab->scr->sy;
    rp.apen = PEN_FILL;
    aeth_move(&rp, x, y);
    aeth_draw(&rp, x + size_w, y);
    aeth_draw(&rp, x + size_w, y + size_h);
    aeth_draw(&rp, x, y + size_h);
    aeth_draw(&rp, x, y);
    out_flush(&out, frame, x, y, size_w + 1, size_h + 1);
}

/* ------------------------------------------------------------------ main */

static void on_signal(int s)
{
    if (s == SIGUSR1)
        resumed = 1;
    else
        quit = 1;
}

static int vt_fd = -1;

static void vt_graphics(int on)
{
    if (vt_fd < 0)
        vt_fd = open("/dev/tty0", O_RDWR | O_CLOEXEC);
    if (vt_fd < 0)
        return;
    ioctl(vt_fd, KDSETMODE, on ? KD_GRAPHICS : KD_TEXT);
    /* the kernel console stops taking keys: they come to us through evdev */
    ioctl(vt_fd, KDSKBMODE, on ? K_OFF : K_UNICODE);
}

int main(int argc, char **argv)
{
    const char *spec = argc > 1 ? argv[1] : getenv("AETHER_DISPLAY");
    struct sigaction sa = { 0 };

    sa.sa_handler = on_signal;
    sigaction(SIGUSR1, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    font = aeth_screen_font();
    if (!font)
    {
        fprintf(stderr, "aether-display: brak czcionki FONTS:default.psf\n");
        return 1;
    }
    if (out_open(&out, spec) < 0)
    {
        fprintf(stderr, "aether-display: nie mogę otworzyć ekranu (%s)\n", spec ? spec : "drm, fbdev");
        return 1;
    }
    testing = !strcmp(out.name, "mem") || getenv("AETHER_DISPLAY_TEST");
    if (strcmp(out.name, "mem"))
        vt_graphics(1);
    bar_h = font->height + 4;
    frame = calloc((size_t)out.width * out.height, 4);
    cur = new_screen(-1, SCREEN_TITLE);          /* the Workbench screen */
    for (int i = 0; i < MAXCLIENTS; i++)
        clients[i].fd = -1;

    if (out.hw_cursor)
    {
        uint32_t img[ARROW_W * ARROW_H];
        for (int y = 0; y < ARROW_H; y++)
            for (int x = 0; x < ARROW_W; x++)
                img[y * ARROW_W + x] = arrow_px(arrow[y][x]);
        out_cursor_image(&out, img, ARROW_W, ARROW_H, 0, 0);
    }
    dpx = out.width / 2;
    dpy = out.height / 2;
    out_cursor_move(&out, dpx, dpy);

    /* the socket programs connect to */
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    mkdir(aeth_rundir(), 0755);
    snprintf(a.sun_path, sizeof(a.sun_path), "%s/display", aeth_rundir());
    unlink(a.sun_path);
    listen_fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (listen_fd < 0 || bind(listen_fd, (struct sockaddr *)&a, sizeof(a)) < 0 || listen(listen_fd, 16) < 0)
    {
        fprintf(stderr, "aether-display: %s: %s\n", a.sun_path, strerror(errno));
        return 1;
    }
    chmod(a.sun_path, 0666);
    char pidfile[300];
    snprintf(pidfile, sizeof(pidfile), "%s/display.pid", aeth_rundir());
    FILE *pf = fopen(pidfile, "w");
    if (pf)
    {
        fprintf(pf, "%d\n", (int)getpid());
        fclose(pf);
    }

    in_set_screen(out.width, out.height);
    in_open();
    /* settings: Prefs/Input writes ENV:Sys; the input follows at once */
    int env_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    {
        char envsys[AETHER_PATH_MAX];
        if (aeth_resolve("ENV:", ARF_EXISTING, envsys, sizeof(envsys)) == 0)
        {
            strncat(envsys, "/Sys", sizeof(envsys) - strlen(envsys) - 1);
            mkdir(envsys, 0755);
            if (env_fd >= 0 && inotify_add_watch(env_fd, envsys, IN_CLOSE_WRITE | IN_MOVED_TO) < 0)
            {
                close(env_fd);
                env_fd = -1;
            }
        }
    }
    damage(0, 0, out.width, out.height);
    compose();
    fprintf(stderr, "aether-display: %s %dx%d, czcionka %dx%d\n", out.name, out.width, out.height, font->width, font->height);

    int rescan = 0;
    while (!quit)
    {
        struct pollfd pfd[2 + MAXCLIENTS + 32];
        int kind[2 + MAXCLIENTS + 32], idx[2 + MAXCLIENTS + 32];
        int n = 0;
        pfd[n].fd = listen_fd; pfd[n].events = POLLIN; kind[n] = 0; idx[n++] = 0;
        for (int i = 0; i < MAXCLIENTS; i++)
            if (clients[i].fd >= 0)
            {
                pfd[n].fd = clients[i].fd; pfd[n].events = POLLIN; kind[n] = 1; idx[n++] = i;
            }
        int infd[32], ni = in_fds(infd, 32);
        for (int i = 0; i < ni; i++)
        {
            pfd[n].fd = infd[i]; pfd[n].events = POLLIN; kind[n] = 2; idx[n++] = i;
        }
        if (env_fd >= 0)
        {
            pfd[n].fd = env_fd; pfd[n].events = POLLIN; kind[n] = 3; idx[n++] = 0;
        }
        /* an arrow held repeats, as Intuition's */
        int r = poll(pfd, (nfds_t)n, mode == ARROW_PRESS ? 70 : 2000);
        if (r == 0 && mode == ARROW_PRESS && grab)
            sc_step(grab, sc_axis, sc_dir);
        if (r < 0 && errno != EINTR)
            break;
        if (resumed)
        {
            resumed = 0;
            out_resume(&out);
            damage(0, 0, out.width, out.height);
        }
        if (r == 0 && ++rescan % 2 == 0)
            in_rescan();          /* a USB mouse plugged in later */
        for (int i = 0; i < n && r > 0; i++)
        {
            if (!pfd[i].revents)
                continue;
            if (kind[i] == 0)
            {
                int c = accept4(listen_fd, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
                int slot;
                for (slot = 0; c >= 0 && slot < MAXCLIENTS && clients[slot].fd >= 0; slot++)
                    ;
                if (c >= 0 && slot < MAXCLIENTS)
                    clients[slot].fd = c;
                else if (c >= 0)
                    close(c);
            }
            else if (kind[i] == 1)
                client_msg(idx[i]);
            else if (kind[i] == 3)
            {
                char buf[2048] __attribute__((aligned(__alignof__(struct inotify_event))));
                ssize_t got = read(env_fd, buf, sizeof(buf));
                int reload = 0;
                for (char *q = buf; got > 0 && q < buf + got;)
                {
                    struct inotify_event *ie = (struct inotify_event *)q;
                    if (ie->len && (!strcmp(ie->name, "keyboard.prefs") || !strcmp(ie->name, "pointer.prefs")))
                        reload = 1;
                    q += sizeof(*ie) + ie->len;
                }
                if (reload)
                    in_reload();
            }
            else
            {
                struct input_event_out ev[128];
                int k = in_read(pfd[i].fd, ev, 128);
                for (int j = 0; j < k; j++)
                {
                    if (ev[j].type == IN_MOTION)
                        pointer_to(dpx + ev[j].dx, dpy + ev[j].dy);
                    else if (ev[j].type == IN_ABS)
                        pointer_to(ev[j].dx, ev[j].dy);
                    else if (ev[j].type == IN_SCROLL)
                        for (int s = 0; s < abs(ev[j].dy); s++)
                        {
                            key(ev[j].dy < 0 ? NM_WHEEL_UP : NM_WHEEL_DOWN, 1, ev[j].qual, NULL);
                            key(ev[j].dy < 0 ? NM_WHEEL_UP : NM_WHEEL_DOWN, 0, ev[j].qual, NULL);
                        }
                    else if (ev[j].type == IN_BUTTON)
                        button(ev[j].code, ev[j].down);
                    else if (ev[j].type == IN_KEY)
                        key(ev[j].code, ev[j].down, ev[j].qual, ev[j].text);
                }
            }
        }
        compose();
        draw_overlay();
    }
    vt_graphics(0);
    out_close(&out);
    unlink(a.sun_path);
    return 0;
}
