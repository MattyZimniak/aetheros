/*
 * AetherOS libaether — ReAction classes of AmigaOS 3.2 (see include/aether/reaction.h) on the
 * widget system of widget.c, in the Darkroom look.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/reaction.h>
#include <aether/dos.h>
#include <aether/iconimage.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARROW_W 16

/* ------------------------------------------------------------------ helpers (as in widget.c) */

static int std_h(void) { return aw_font()->height + 6; }
static int text_w(const char *s) { return aeth_text_length(aw_font(), s ? s : "", -1); }
static uint32_t tcol(AWidget *w) { return w->disabled ? PEN_GHOST : PEN_TEXT; }

static int inside(AWidget *w, int x, int y)
{
    return x >= w->x && y >= w->y && x < w->x + w->w && y < w->y + w->h;
}

static void fill(struct ARastPort *rp, int x0, int y0, int x1, int y1, uint32_t c)
{
    if (x1 < x0 || y1 < y0)
        return;
    rp->apen = c;
    aeth_rect_fill(rp, x0, y0, x1, y1);
}

static void line(struct ARastPort *rp, int x0, int y0, int x1, int y1, uint32_t c)
{
    rp->apen = c;
    aeth_move(rp, x0, y0);
    aeth_draw(rp, x1, y1);
}

static void text_at(struct ARastPort *rp, int x, int y, int h, const char *s, uint32_t c)
{
    struct AFont *f = aw_font();
    rp->apen = c;
    aeth_move(rp, x, y + (h - f->height) / 2 + f->baseline);
    aeth_text(rp, s, -1);
}

static void text_center(struct ARastPort *rp, int x, int y, int w, int h, const char *s, uint32_t c)
{
    text_at(rp, x + (w - text_w(s)) / 2, y, h, s, c);
}

/* a pixel with alpha over what is there, inside the clip */
static void blend(struct ARastPort *rp, int x, int y, uint32_t argb)
{
    unsigned a = argb >> 24;
    if (!a || x < rp->cx0 || y < rp->cy0 || x >= rp->cx1 || y >= rp->cy1)
        return;
    uint32_t *d = rp->pixels + (size_t)y * rp->stride + x;
    if (a == 255)
    {
        *d = argb | 0xFF000000u;
        return;
    }
    uint32_t o = *d, r = 0;
    for (int sh = 0; sh < 24; sh += 8)
    {
        unsigned s = (argb >> sh) & 255, t = (o >> sh) & 255;
        r |= ((s * a + t * (255 - a)) / 255) << sh;
    }
    *d = r | 0xFF000000u;
}

static uint32_t mix(uint32_t a, uint32_t b, int num, int den)
{
    uint32_t r = 0;
    for (int sh = 0; sh < 24; sh += 8)
    {
        int x = (a >> sh) & 255, y = (b >> sh) & 255;
        r |= (uint32_t)(x + (y - x) * num / (den ? den : 1)) << sh;
    }
    return r;
}

/* a filled triangle pointing up/down/left/right, centred on cx, cy */
static void arrow(struct ARastPort *rp, int cx, int cy, int dir, int size, uint32_t c)
{
    rp->apen = c;
    for (int k = 0; k < size; k++)
        switch (dir)
        {
        case AW_GLYPH_UP:    aeth_move(rp, cx - k, cy - size / 2 + k); aeth_draw(rp, cx + k, cy - size / 2 + k); break;
        case AW_GLYPH_DOWN:  aeth_move(rp, cx - k, cy + size / 2 - k); aeth_draw(rp, cx + k, cy + size / 2 - k); break;
        case AW_GLYPH_LEFT:  aeth_move(rp, cx - size / 2 + k, cy - k); aeth_draw(rp, cx - size / 2 + k, cy + k); break;
        case AW_GLYPH_RIGHT: aeth_move(rp, cx + size / 2 - k, cy - k); aeth_draw(rp, cx + size / 2 - k, cy + k); break;
        }
}

static void button_box(struct ARastPort *rp, int x, int y, int w, int h, int pressed)
{
    fill(rp, x, y, x + w - 1, y + h - 1, pressed ? PEN_PRESSED : PEN_BUTTON);
    aeth_bevel(rp, x, y, w, h, pressed);
}

static void recess_box(struct ARastPort *rp, int x, int y, int w, int h)
{
    fill(rp, x, y, x + w - 1, y + h - 1, PEN_RECESS);
    aeth_bevel(rp, x, y, w, h, 1);
}

static void set_hidden(AWidget *w, int hidden)
{
    w->hidden = hidden;
}

/* leaves the focus if the text field with it is no longer shown */
static void drop_hidden_focus(AWidget *w)
{
    if (aw_has_focus(w) && !aw_shown(w))
        aw_focus(NULL);
    for (int i = 0; i < w->nkids; i++)
        drop_hidden_focus(w->kids[i]);
}

/* ------------------------------------------------------------------ glyph.image */

typedef struct { AWidget base; int kind; } Glyph;

static void glyph_measure(AWidget *w, int *mw, int *mh) { (void)w; *mw = *mh = std_h(); }

static void draw_glyph(struct ARastPort *rp, int kind, int x, int y, int w, int h, uint32_t c)
{
    int cx = x + w / 2, cy = y + h / 2, s = (w < h ? w : h) / 2;
    switch (kind)
    {
    case AW_GLYPH_UP: case AW_GLYPH_DOWN: case AW_GLYPH_LEFT: case AW_GLYPH_RIGHT:
        arrow(rp, cx, cy, kind, s / 2 + 2, c);
        break;
    case AW_GLYPH_DROPDOWN:
        arrow(rp, cx, cy - 1, AW_GLYPH_DOWN, s / 2 + 1, c);
        line(rp, cx - s / 2, cy + s / 2, cx + s / 2, cy + s / 2, c);
        break;
    case AW_GLYPH_POPUP:
        /* the 3.2 pop-up: a box with a bar under it */
        line(rp, cx - s / 2, cy - s / 2, cx + s / 2, cy - s / 2, c);
        line(rp, cx - s / 2, cy - s / 2, cx - s / 2, cy + s / 4, c);
        line(rp, cx + s / 2, cy - s / 2, cx + s / 2, cy + s / 4, c);
        line(rp, cx - s / 2, cy + s / 4, cx + s / 2, cy + s / 4, c);
        line(rp, cx - s / 2, cy + s / 2, cx + s / 2, cy + s / 2, c);
        break;
    case AW_GLYPH_CHECK:
        for (int t = 0; t < 2; t++)
        {
            line(rp, cx - s / 2, cy + t, cx - s / 6, cy + s / 3 + t, c);
            line(rp, cx - s / 6, cy + s / 3 + t, cx + s / 2, cy - s / 2 + t, c);
        }
        break;
    case AW_GLYPH_RETURN:
        line(rp, cx + s / 2, cy - s / 2, cx + s / 2, cy + 1, c);
        line(rp, cx + s / 2, cy + 1, cx - s / 2, cy + 1, c);
        arrow(rp, cx - s / 2 + 2, cy + 1, AW_GLYPH_LEFT, 4, c);
        break;
    case AW_GLYPH_DRAWER:
        /* a folder, as the ASL pop-up for drawers */
        line(rp, cx - s / 2, cy - s / 3, cx - s / 6, cy - s / 3, c);
        line(rp, cx - s / 6, cy - s / 3, cx, cy - s / 6, c);
        line(rp, cx, cy - s / 6, cx + s / 2, cy - s / 6, c);
        line(rp, cx + s / 2, cy - s / 6, cx + s / 2, cy + s / 2, c);
        line(rp, cx + s / 2, cy + s / 2, cx - s / 2, cy + s / 2, c);
        line(rp, cx - s / 2, cy + s / 2, cx - s / 2, cy - s / 3, c);
        break;
    case AW_GLYPH_FILE:
        line(rp, cx - s / 3, cy - s / 2, cx + s / 6, cy - s / 2, c);
        line(rp, cx + s / 6, cy - s / 2, cx + s / 3, cy - s / 3, c);
        line(rp, cx + s / 3, cy - s / 3, cx + s / 3, cy + s / 2, c);
        line(rp, cx + s / 3, cy + s / 2, cx - s / 3, cy + s / 2, c);
        line(rp, cx - s / 3, cy + s / 2, cx - s / 3, cy - s / 2, c);
        break;
    case AW_GLYPH_FONT:
        text_center(rp, x, y, w, h, "Aa", c);
        break;
    case AW_GLYPH_SCREEN:
        line(rp, cx - s / 2, cy - s / 3, cx + s / 2, cy - s / 3, c);
        line(rp, cx + s / 2, cy - s / 3, cx + s / 2, cy + s / 4, c);
        line(rp, cx + s / 2, cy + s / 4, cx - s / 2, cy + s / 4, c);
        line(rp, cx - s / 2, cy + s / 4, cx - s / 2, cy - s / 3, c);
        line(rp, cx - s / 4, cy + s / 2, cx + s / 4, cy + s / 2, c);
        line(rp, cx, cy + s / 4, cx, cy + s / 2, c);
        break;
    }
}

static void glyph_draw(AWidget *w, struct ARastPort *rp)
{
    fill(rp, w->x, w->y, w->x + w->w - 1, w->y + w->h - 1, PEN_BACKGROUND);
    draw_glyph(rp, ((Glyph *)w)->kind, w->x, w->y, w->w, w->h, tcol(w));
}

static const AWClass glyph_class = { "glyph", NULL, sizeof(Glyph), glyph_measure, NULL, glyph_draw,
                                     NULL, NULL, NULL, NULL, NULL, NULL, NULL };

AWidget *aw_glyph(int kind)
{
    Glyph *g = (Glyph *)aw_new(&glyph_class);
    g->kind = kind;
    return &g->base;
}

/* ------------------------------------------------------------------ fuelgauge.gadget */

typedef struct { AWidget base; long min, max, value; char *text; } Fuel;

static void fuel_measure(AWidget *w, int *mw, int *mh)
{
    (void)w;
    *mw = 120;
    *mh = std_h();
}

static void fuel_draw(AWidget *w, struct ARastPort *rp)
{
    Fuel *f = (Fuel *)w;
    recess_box(rp, w->x, w->y, w->w, w->h);
    long range = f->max - f->min;
    int span = w->w - 4, fx = range > 0 ? (int)((long)span * (f->value - f->min) / range) : 0;
    fill(rp, w->x + 2, w->y + 2, w->x + 1 + fx, w->y + w->h - 3, w->disabled ? PEN_GHOST : PEN_FILL);
    /* the tick marks of 3.2, every tenth */
    for (int t = 1; t < 10; t++)
    {
        int tx = w->x + 2 + span * t / 10;
        line(rp, tx, w->y + w->h - 5, tx, w->y + w->h - 3, tx <= w->x + 1 + fx ? PEN_LIGHT : PEN_SHINE);
    }
    char pc[16];
    const char *s = f->text;
    if (!s)
    {
        snprintf(pc, sizeof(pc), "%ld%%", range > 0 ? (f->value - f->min) * 100 / range : 0);
        s = pc;
    }
    /* the text in FILLTEXT over the bar, in TEXT over the rest */
    int tx = w->x + (w->w - text_w(s)) / 2;
    int cx1 = rp->cx1;
    if (rp->cx1 > w->x + 2 + fx) rp->cx1 = w->x + 2 + fx;
    text_at(rp, tx, w->y, w->h, s, PEN_FILLTEXT);
    rp->cx1 = cx1;
    int cx0 = rp->cx0;
    if (rp->cx0 < w->x + 2 + fx) rp->cx0 = w->x + 2 + fx;
    text_at(rp, tx, w->y, w->h, s, tcol(w));
    rp->cx0 = cx0;
}

static void fuel_set(AWidget *w, long v)
{
    Fuel *f = (Fuel *)w;
    f->value = v < f->min ? f->min : v > f->max ? f->max : v;
}

static long fuel_get(AWidget *w) { return ((Fuel *)w)->value; }
static void fuel_destroy(AWidget *w) { free(((Fuel *)w)->text); }

static const char *fuel_gettext(AWidget *w) { return ((Fuel *)w)->text ? ((Fuel *)w)->text : ""; }

static void fuel_text(AWidget *w, const char *text)
{
    Fuel *f = (Fuel *)w;
    free(f->text);
    f->text = text ? strdup(text) : NULL;
}

static const AWClass fuel_class = { "fuelgauge", NULL, sizeof(Fuel), fuel_measure, NULL, fuel_draw,
                                    NULL, fuel_set, fuel_get, NULL, fuel_destroy, fuel_text, fuel_gettext };

AWidget *aw_fuelgauge(long min, long max, long value)
{
    Fuel *f = (Fuel *)aw_new(&fuel_class);
    f->min = min;
    f->max = max > min ? max : min + 1;
    fuel_set(&f->base, value);
    f->base.hstretch = 1;
    return &f->base;
}

/* ------------------------------------------------------------------ scroller.gadget */

typedef struct { AWidget base; int horiz; long total, visible, top; int drag, off, press; } Scroller;

static void scroller_measure(AWidget *w, int *mw, int *mh)
{
    Scroller *s = (Scroller *)w;
    if (s->horiz) { *mw = 80; *mh = ARROW_W; }
    else          { *mw = ARROW_W; *mh = 80; }
}

/* along the scroller: the track (without the arrows) and the knob in it */
static void sc_track(Scroller *s, int *t0, int *len)
{
    AWidget *w = &s->base;
    *t0 = (s->horiz ? w->x : w->y) + 2;
    *len = (s->horiz ? w->w : w->h) - 2 * ARROW_W - 4;
}

static void sc_knob(Scroller *s, int *k0, int *klen)
{
    int t0, len;
    sc_track(s, &t0, &len);
    long tot = s->total > s->visible ? s->total : s->visible;
    *klen = tot > 0 ? (int)(len * s->visible / tot) : len;
    if (*klen < 10) *klen = 10;
    if (*klen > len) *klen = len;
    long maxtop = s->total - s->visible;
    *k0 = t0 + (maxtop > 0 ? (int)((len - *klen) * s->top / maxtop) : 0);
}

static void scroller_draw(AWidget *w, struct ARastPort *rp)
{
    Scroller *s = (Scroller *)w;
    int t0, len, k0, kl;
    sc_track(s, &t0, &len);
    sc_knob(s, &k0, &kl);
    if (s->horiz)
    {
        int tw = w->w - 2 * ARROW_W;
        fill(rp, w->x, w->y, w->x + tw - 1, w->y + w->h - 1, PEN_RECESS);
        aeth_bevel(rp, w->x, w->y, tw, w->h, 1);
        fill(rp, k0, w->y + 2, k0 + kl - 1, w->y + w->h - 3, s->drag ? PEN_FILL : PEN_BUTTON);
        aeth_bevel(rp, k0, w->y + 2, kl, w->h - 4, 0);
        for (int a = 0; a < 2; a++)
        {
            int ax = w->x + tw + a * ARROW_W;
            button_box(rp, ax, w->y, ARROW_W, w->h, s->press == a + 1);
            arrow(rp, ax + ARROW_W / 2, w->y + w->h / 2, a ? AW_GLYPH_RIGHT : AW_GLYPH_LEFT, 4, tcol(w));
        }
    }
    else
    {
        int th = w->h - 2 * ARROW_W;
        fill(rp, w->x, w->y, w->x + w->w - 1, w->y + th - 1, PEN_RECESS);
        aeth_bevel(rp, w->x, w->y, w->w, th, 1);
        fill(rp, w->x + 2, k0, w->x + w->w - 3, k0 + kl - 1, s->drag ? PEN_FILL : PEN_BUTTON);
        aeth_bevel(rp, w->x + 2, k0, w->w - 4, kl, 0);
        for (int a = 0; a < 2; a++)
        {
            int ay = w->y + th + a * ARROW_W;
            button_box(rp, w->x, ay, w->w, ARROW_W, s->press == a + 1);
            arrow(rp, w->x + w->w / 2, ay + ARROW_W / 2, a ? AW_GLYPH_DOWN : AW_GLYPH_UP, 4, tcol(w));
        }
    }
}

static void sc_clamp(Scroller *s)
{
    long maxtop = s->total - s->visible;
    if (s->top > maxtop) s->top = maxtop;
    if (s->top < 0) s->top = 0;
}

static int scroller_input(AWidget *w, const AWInput *in)
{
    Scroller *s = (Scroller *)w;
    long before = s->top;
    int pos = s->horiz ? in->x : in->y, t0, len, k0, kl;
    sc_track(s, &t0, &len);
    sc_knob(s, &k0, &kl);
    int end = t0 + len + 2;         /* where the arrows begin */
    if (in->type == AWE_DOWN)
    {
        if (pos >= end)
        {
            s->press = pos < end + ARROW_W ? 1 : 2;
            s->top += s->press == 1 ? -1 : 1;
        }
        else if (pos >= k0 && pos < k0 + kl)
        {
            s->drag = 1;
            s->off = pos - k0;
        }
        else
            s->top += pos < k0 ? -s->visible : s->visible;
    }
    else if (in->type == AWE_MOVE && s->drag)
    {
        long maxtop = s->total - s->visible;
        if (maxtop > 0 && len > kl)
            s->top = ((long)(pos - s->off - t0) * maxtop + (len - kl) / 2) / (len - kl);
    }
    else if (in->type == AWE_UP)
        s->drag = s->press = 0;
    else if (in->type == AWE_WHEEL)
        s->top += (int)in->code * 3;
    sc_clamp(s);
    aw_redraw(w);
    if (s->top != before)
        aw_changed(w, s->top);
    return 1;
}

static void scroller_set(AWidget *w, long v)
{
    Scroller *s = (Scroller *)w;
    s->top = v;
    sc_clamp(s);
}

static long scroller_get(AWidget *w) { return ((Scroller *)w)->top; }

static const AWClass scroller_class = { "scroller", NULL, sizeof(Scroller), scroller_measure, NULL, scroller_draw,
                                        scroller_input, scroller_set, scroller_get, NULL, NULL, NULL, NULL };

AWidget *aw_scroller(int horizontal, long total, long visible, long top)
{
    Scroller *s = (Scroller *)aw_new(&scroller_class);
    s->horiz = horizontal != 0;
    aw_scroller_set(&s->base, total, visible, top);
    if (s->horiz) s->base.hstretch = 1;
    else          s->base.vstretch = 1;
    return &s->base;
}

void aw_scroller_set(AWidget *w, long total, long visible, long top)
{
    Scroller *s = (Scroller *)w;
    s->total = total > 0 ? total : 0;
    s->visible = visible > 0 ? visible : 1;
    s->top = top;
    sc_clamp(s);
    aw_redraw(w);
}

/* ------------------------------------------------------------------ page */

typedef struct { AWidget base; int shown; } Pages;

static void pages_measure(AWidget *w, int *mw, int *mh)
{
    for (int i = 0; i < w->nkids; i++)
    {
        AWidget *k = w->kids[i];
        const AWClass *c = k->cls;
        while (c && !c->measure) c = c->super;
        int kw = 0, kh = 0;
        if (c) c->measure(k, &kw, &kh);
        if (kw < k->minw) kw = k->minw;
        if (kh < k->minh) kh = k->minh;
        if (kw > *mw) *mw = kw;
        if (kh > *mh) *mh = kh;
    }
}

static void arrange_kid(AWidget *k)
{
    const AWClass *c = k->cls;
    while (c && !c->arrange) c = c->super;
    if (c) c->arrange(k);
}

static void pages_place(AWidget *w, int x, int y, int ww, int hh, int shown)
{
    for (int i = 0; i < w->nkids; i++)
    {
        AWidget *k = w->kids[i];
        set_hidden(k, i != shown);
        k->x = x; k->y = y; k->w = ww; k->h = hh;
        arrange_kid(k);
    }
    drop_hidden_focus(w);
}

static void pages_arrange(AWidget *w)
{
    pages_place(w, w->x, w->y, w->w, w->h, ((Pages *)w)->shown);
}

static void pages_draw(AWidget *w, struct ARastPort *rp)
{
    fill(rp, w->x, w->y, w->x + w->w - 1, w->y + w->h - 1, PEN_BACKGROUND);
}

static void pages_set(AWidget *w, long v)
{
    Pages *p = (Pages *)w;
    p->shown = v >= 0 && v < w->nkids ? (int)v : 0;
    arrange_kid(w);         /* the clicktab's own arrange: inside its frame */
}

static long pages_get(AWidget *w) { return ((Pages *)w)->shown; }

static const AWClass pages_class = { "page", NULL, sizeof(Pages), pages_measure, pages_arrange, pages_draw,
                                     NULL, pages_set, pages_get, NULL, NULL, NULL, NULL };

static void add_kids(AWidget *w, va_list ap)
{
    AWidget *k;
    while ((k = va_arg(ap, AWidget *)))
    {
        aw_add(w, k);
        if (k->hstretch) w->hstretch = 1;
        if (k->vstretch) w->vstretch = 1;
    }
}

AWidget *aw_pages(int shown, ...)
{
    Pages *p = (Pages *)aw_new(&pages_class);
    va_list ap;
    va_start(ap, shown);
    add_kids(&p->base, ap);
    va_end(ap);
    p->shown = shown >= 0 && shown < p->base.nkids ? shown : 0;
    for (int i = 0; i < p->base.nkids; i++)
        set_hidden(p->base.kids[i], i != p->shown);
    p->base.hstretch = 1;
    return &p->base;
}

/* ------------------------------------------------------------------ clicktab.gadget */

typedef struct { Pages p; const char **labels; int n, press; } ClickTab;

#define TAB_PAD 8

static int tab_h(void) { return aw_font()->height + 8; }
static int tab_w(ClickTab *c, int i) { return text_w(c->labels[i]) + 24; }

static void clicktab_measure(AWidget *w, int *mw, int *mh)
{
    ClickTab *c = (ClickTab *)w;
    pages_measure(w, mw, mh);
    int tw = 8;
    for (int i = 0; i < c->n; i++)
        tw += tab_w(c, i);
    *mw += 2 * TAB_PAD;
    if (*mw < tw) *mw = tw;
    *mh += tab_h() + 2 * TAB_PAD;
}

static void clicktab_arrange(AWidget *w)
{
    int th = tab_h();
    pages_place(w, w->x + TAB_PAD, w->y + th + TAB_PAD, w->w - 2 * TAB_PAD, w->h - th - 2 * TAB_PAD,
                ((Pages *)w)->shown);
}

static void clicktab_draw(AWidget *w, struct ARastPort *rp)
{
    ClickTab *c = (ClickTab *)w;
    int th = tab_h(), fy = w->y + th - 1;
    fill(rp, w->x, w->y, w->x + w->w - 1, w->y + w->h - 1, PEN_BACKGROUND);
    /* the frame of the pages */
    aeth_bevel(rp, w->x, fy, w->w, w->h - th + 1, 0);
    int x = w->x + 4, selx = 0, selw = 0;
    for (int i = 0; i < c->n; i++)
    {
        int tw = tab_w(c, i), sel = i == c->p.shown, y0 = sel ? w->y : w->y + 3;
        if (sel)
        {
            selx = x;
            selw = tw;
        }
        fill(rp, x + 1, y0 + 1, x + tw - 2, fy, sel ? PEN_BACKGROUND : PEN_BUTTON);
        /* the sides and the top, with cut corners as on 3.2 */
        line(rp, x, y0 + 2, x, fy, PEN_SHINE);
        line(rp, x + 2, y0, x + tw - 3, y0, PEN_SHINE);
        aeth_write_pixel(rp, x + 1, y0 + 1);
        line(rp, x + tw - 1, y0 + 2, x + tw - 1, fy, PEN_SHADOW);
        aeth_write_pixel(rp, x + tw - 2, y0 + 1);
        if (sel)
            line(rp, x + 2, y0 + 1, x + tw - 3, y0 + 1, w->disabled ? PEN_GHOST : PEN_FILL);
        text_center(rp, x, y0 + 1, tw, fy - y0, c->labels[i],
                    w->disabled ? PEN_GHOST : sel ? PEN_FILLTEXT : PEN_DIM);
        x += tw;
    }
    /* the selected tab opens into the frame */
    fill(rp, selx + 1, fy, selx + selw - 2, fy, PEN_BACKGROUND);
}

static int clicktab_input(AWidget *w, const AWInput *in)
{
    ClickTab *c = (ClickTab *)w;
    if (in->type != AWE_DOWN || in->y >= w->y + tab_h())
        return in->type == AWE_DOWN ? 0 : 1;
    int x = w->x + 4;
    for (int i = 0; i < c->n; i++)
    {
        int tw = tab_w(c, i);
        if (in->x >= x && in->x < x + tw)
        {
            if (i != c->p.shown)
            {
                pages_set(w, i);
                aw_redraw(w);
                aw_changed(w, i);
            }
            break;
        }
        x += tw;
    }
    return 1;
}

static const AWClass clicktab_class = { "clicktab", &pages_class, sizeof(ClickTab), clicktab_measure,
                                        clicktab_arrange, clicktab_draw, clicktab_input, NULL, NULL, NULL, NULL, NULL, NULL };

AWidget *aw_clicktab(const char **labels, int n, int sel, ...)
{
    ClickTab *c = (ClickTab *)aw_new(&clicktab_class);
    c->labels = labels;
    c->n = n;
    va_list ap;
    va_start(ap, sel);
    add_kids(&c->p.base, ap);
    va_end(ap);
    c->p.shown = sel >= 0 && sel < n ? sel : 0;
    for (int i = 0; i < c->p.base.nkids; i++)
        set_hidden(c->p.base.kids[i], i != c->p.shown);
    c->p.base.hstretch = 1;
    return &c->p.base;
}

/* ------------------------------------------------------------------ palette.gadget */

typedef struct { AWidget base; uint32_t *cols; int n, sel; } Palette;

#define SWATCH 18

static int pal_cols(Palette *p)
{
    int c = (p->base.w - 4) / SWATCH;
    if (c < 1) c = 1;
    if (c > p->n) c = p->n;
    return c;
}

static void palette_measure(AWidget *w, int *mw, int *mh)
{
    Palette *p = (Palette *)w;
    int c = p->n < 8 ? p->n : 8;
    *mw = c * SWATCH + 4;
    *mh = ((p->n + c - 1) / (c ? c : 1)) * SWATCH + 4;
}

static void palette_draw(AWidget *w, struct ARastPort *rp)
{
    Palette *p = (Palette *)w;
    fill(rp, w->x, w->y, w->x + w->w - 1, w->y + w->h - 1, PEN_BACKGROUND);
    int cols = pal_cols(p), rows = (p->n + cols - 1) / cols;
    int sw = (w->w - 4) / cols, sh = (w->h - 4) / (rows ? rows : 1);
    aeth_bevel(rp, w->x, w->y, cols * sw + 4, rows * sh + 4, 1);
    for (int i = 0; i < p->n; i++)
    {
        int x = w->x + 2 + (i % cols) * sw, y = w->y + 2 + (i / cols) * sh;
        if (i == p->sel)
        {
            fill(rp, x, y, x + sw - 1, y + sh - 1, PEN_HIGHLIGHT);
            fill(rp, x + 2, y + 2, x + sw - 3, y + sh - 3, PEN_SHADOW);
            fill(rp, x + 3, y + 3, x + sw - 4, y + sh - 4, p->cols[i]);
        }
        else
        {
            fill(rp, x + 1, y + 1, x + sw - 2, y + sh - 2, p->cols[i]);
            aeth_bevel(rp, x, y, sw, sh, 0);
        }
    }
}

static int palette_input(AWidget *w, const AWInput *in)
{
    Palette *p = (Palette *)w;
    if (in->type != AWE_DOWN && !(in->type == AWE_MOVE && inside(w, in->x, in->y)))
        return 1;
    int cols = pal_cols(p), rows = (p->n + cols - 1) / cols;
    int sw = (w->w - 4) / cols, sh = (w->h - 4) / (rows ? rows : 1);
    int cx = (in->x - w->x - 2) / (sw ? sw : 1), cy = (in->y - w->y - 2) / (sh ? sh : 1);
    int i = cy * cols + cx;
    if (cx >= 0 && cx < cols && cy >= 0 && i < p->n && i != p->sel)
    {
        p->sel = i;
        aw_redraw(w);
        aw_changed(w, i);
    }
    return 1;
}

static void palette_set(AWidget *w, long v) { Palette *p = (Palette *)w; p->sel = v >= 0 && v < p->n ? (int)v : 0; }
static long palette_get(AWidget *w) { return ((Palette *)w)->sel; }
static void palette_destroy(AWidget *w) { free(((Palette *)w)->cols); }

static const AWClass palette_class = { "palette", NULL, sizeof(Palette), palette_measure, NULL, palette_draw,
                                       palette_input, palette_set, palette_get, NULL, palette_destroy, NULL, NULL };

AWidget *aw_palette(const uint32_t *colours, int n, int sel)
{
    Palette *p = (Palette *)aw_new(&palette_class);
    p->n = n > 0 ? n : 1;
    p->cols = calloc((size_t)p->n, sizeof(uint32_t));
    if (colours && n > 0)
        memcpy(p->cols, colours, (size_t)n * sizeof(uint32_t));
    palette_set(&p->base, sel);
    p->base.hstretch = 1;
    return &p->base;
}

/* ------------------------------------------------------------------ bitmap.image / penmap.image */

typedef struct { AWidget base; uint32_t *px; int iw, ih; } Image;

static void image_measure(AWidget *w, int *mw, int *mh) { *mw = ((Image *)w)->iw; *mh = ((Image *)w)->ih; }

static void draw_argb(struct ARastPort *rp, const uint32_t *px, int iw, int ih, int x, int y, int ghost)
{
    for (int j = 0; j < ih; j++)
        for (int i = 0; i < iw; i++)
        {
            uint32_t c = px[(size_t)j * iw + i];
            if (ghost)
                c = (c & 0xFF000000u) | mix(c & 0xFFFFFF, PEN_BACKGROUND, 2, 3);
            blend(rp, x + i, y + j, c);
        }
}

static void image_draw(AWidget *w, struct ARastPort *rp)
{
    Image *m = (Image *)w;
    fill(rp, w->x, w->y, w->x + w->w - 1, w->y + w->h - 1, PEN_BACKGROUND);
    draw_argb(rp, m->px, m->iw, m->ih, w->x + (w->w - m->iw) / 2, w->y + (w->h - m->ih) / 2, w->disabled);
}

static void image_destroy(AWidget *w) { free(((Image *)w)->px); }

static const AWClass image_class = { "bitmap", NULL, sizeof(Image), image_measure, NULL, image_draw,
                                     NULL, NULL, NULL, NULL, image_destroy, NULL, NULL };

AWidget *aw_image(const uint32_t *argb, int w, int h)
{
    Image *m = (Image *)aw_new(&image_class);
    if (argb && w > 0 && h > 0)
    {
        m->px = malloc((size_t)w * h * sizeof(uint32_t));
        memcpy(m->px, argb, (size_t)w * h * sizeof(uint32_t));
        m->iw = w;
        m->ih = h;
    }
    return &m->base;
}

static uint32_t *load_png(const char *path, int *w, int *h)
{
    char host[4096];
    if (path[0] == '/')
        snprintf(host, sizeof(host), "%s", path);
    else if (aeth_resolve(path, 0, host, sizeof(host)) != 0)
        return NULL;
    FILE *f = fopen(host, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *data = len > 0 && len < (64L << 20) ? malloc((size_t)len) : NULL;
    uint32_t *px = NULL;
    if (data && fread(data, 1, (size_t)len, f) == (size_t)len)
        px = aeth_png_decode(data, (size_t)len, w, h);
    free(data);
    fclose(f);
    return px;
}

AWidget *aw_image_png(const char *path)
{
    int w = 0, h = 0;
    uint32_t *px = load_png(path, &w, &h);
    AWidget *m = aw_image(px, w, h);
    free(px);
    return m;
}

/* ------------------------------------------------------------------ bevel.image as a separator */

typedef struct { AWidget base; int vertical; } Sep;

static void sep_measure(AWidget *w, int *mw, int *mh)
{
    if (((Sep *)w)->vertical) { *mw = 6; *mh = 8; }
    else                      { *mw = 8; *mh = 6; }
}

static void sep_draw(AWidget *w, struct ARastPort *rp)
{
    fill(rp, w->x, w->y, w->x + w->w - 1, w->y + w->h - 1, PEN_BACKGROUND);
    if (((Sep *)w)->vertical)
    {
        int x = w->x + w->w / 2 - 1;
        line(rp, x, w->y, x, w->y + w->h - 1, PEN_SHADOW);
        line(rp, x + 1, w->y, x + 1, w->y + w->h - 1, PEN_SHINE);
    }
    else
    {
        int y = w->y + w->h / 2 - 1;
        line(rp, w->x, y, w->x + w->w - 1, y, PEN_SHADOW);
        line(rp, w->x, y + 1, w->x + w->w - 1, y + 1, PEN_SHINE);
    }
}

static const AWClass sep_class = { "bevel", NULL, sizeof(Sep), sep_measure, NULL, sep_draw,
                                   NULL, NULL, NULL, NULL, NULL, NULL, NULL };

AWidget *aw_separator(int vertical)
{
    Sep *s = (Sep *)aw_new(&sep_class);
    s->vertical = vertical != 0;
    if (s->vertical) s->base.vstretch = 1;
    else             s->base.hstretch = 1;
    return &s->base;
}

/* ------------------------------------------------------------------ speedbar.gadget */

typedef struct { AWidget base; char **labels; uint32_t **img; int *iw, *ih; int n, press, last; } Speedbar;

static int sb_w(Speedbar *s, int i)
{
    if (s->img && s->img[i])
        return s->iw[i] + 8;
    return text_w(s->labels[i]) + 16;
}

static int sb_h(Speedbar *s)
{
    int h = std_h();
    for (int i = 0; s->img && i < s->n; i++)
        if (s->img[i] && s->ih[i] + 8 > h)
            h = s->ih[i] + 8;
    return h;
}

static void speedbar_measure(AWidget *w, int *mw, int *mh)
{
    Speedbar *s = (Speedbar *)w;
    *mw = 0;
    for (int i = 0; i < s->n; i++)
        *mw += sb_w(s, i);
    *mh = sb_h(s);
}

static void speedbar_draw(AWidget *w, struct ARastPort *rp)
{
    Speedbar *s = (Speedbar *)w;
    fill(rp, w->x, w->y, w->x + w->w - 1, w->y + w->h - 1, PEN_BACKGROUND);
    int x = w->x;
    for (int i = 0; i < s->n; i++)
    {
        int bw = sb_w(s, i), pr = s->press == i + 1;
        button_box(rp, x, w->y, bw, w->h, pr);
        if (s->img && s->img[i])
            draw_argb(rp, s->img[i], s->iw[i], s->ih[i], x + 4 + pr, w->y + (w->h - s->ih[i]) / 2 + pr, w->disabled);
        else
            text_center(rp, x, w->y, bw, w->h, s->labels[i], pr ? PEN_HIGHLIGHT : tcol(w));
        x += bw;
    }
}

static int sb_at(Speedbar *s, int mx)
{
    int x = s->base.x;
    for (int i = 0; i < s->n; i++)
    {
        int bw = sb_w(s, i);
        if (mx >= x && mx < x + bw)
            return i;
        x += bw;
    }
    return -1;
}

static int speedbar_input(AWidget *w, const AWInput *in)
{
    Speedbar *s = (Speedbar *)w;
    int was = s->press;
    if (in->type == AWE_DOWN)
    {
        s->last = sb_at(s, in->x);
        s->press = s->last + 1;
    }
    else if (in->type == AWE_MOVE)
        s->press = inside(w, in->x, in->y) && sb_at(s, in->x) == s->last ? s->last + 1 : 0;
    else if (in->type == AWE_UP)
    {
        s->press = 0;
        aw_redraw(w);
        if (inside(w, in->x, in->y) && s->last >= 0 && sb_at(s, in->x) == s->last)
            aw_changed(w, s->last);
        return 1;
    }
    if (s->press != was)
        aw_redraw(w);
    return 1;
}

static long speedbar_get(AWidget *w) { return ((Speedbar *)w)->last; }

static void speedbar_destroy(AWidget *w)
{
    Speedbar *s = (Speedbar *)w;
    for (int i = 0; i < s->n; i++)
    {
        free(s->labels[i]);
        if (s->img) free(s->img[i]);
    }
    free(s->labels);
    free(s->img);
    free(s->iw);
    free(s->ih);
}

static const AWClass speedbar_class = { "speedbar", NULL, sizeof(Speedbar), speedbar_measure, NULL, speedbar_draw,
                                        speedbar_input, NULL, speedbar_get, NULL, speedbar_destroy, NULL, NULL };

AWidget *aw_speedbar(const char **labels, int n)
{
    Speedbar *s = (Speedbar *)aw_new(&speedbar_class);
    s->n = n > 0 ? n : 0;
    s->labels = calloc((size_t)s->n + 1, sizeof(char *));
    for (int i = 0; i < s->n; i++)
        s->labels[i] = strdup(labels[i] ? labels[i] : "");
    s->last = -1;
    return &s->base;
}

void aw_speedbar_images(AWidget *w, const char **paths)
{
    Speedbar *s = (Speedbar *)w;
    if (!s->img)
    {
        s->img = calloc((size_t)s->n + 1, sizeof(uint32_t *));
        s->iw = calloc((size_t)s->n + 1, sizeof(int));
        s->ih = calloc((size_t)s->n + 1, sizeof(int));
    }
    for (int i = 0; i < s->n; i++)
        if (paths[i])
        {
            free(s->img[i]);
            s->img[i] = load_png(paths[i], &s->iw[i], &s->ih[i]);
        }
}

/* ------------------------------------------------------------------ datebrowser.gadget */

typedef struct { AWidget base; int year, month, day; } DateB;

static const char *wdays[7] = { "Pn", "Wt", "Śr", "Cz", "Pt", "So", "Nd" };

static int days_in(int y, int m)
{
    static const int d[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    return m == 2 && ((y % 4 == 0 && y % 100) || y % 400 == 0) ? 29 : d[(m - 1) % 12];
}

/* the weekday of the 1st, Monday = 0 (Sakamoto) */
static int first_wday(int y, int m)
{
    static const int t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    int yy = m < 3 ? y - 1 : y;
    int dow = (yy + yy / 4 - yy / 100 + yy / 400 + t[m - 1] + 1) % 7;    /* Sunday = 0 */
    return (dow + 6) % 7;
}

static int cell_w(void) { return text_w("00") + 12; }
static int cell_h(void) { return aw_font()->height + 4; }

static void date_measure(AWidget *w, int *mw, int *mh)
{
    (void)w;
    *mw = 7 * cell_w() + 4;
    *mh = 7 * cell_h() + 4;
}

static void date_draw(AWidget *w, struct ARastPort *rp)
{
    DateB *d = (DateB *)w;
    int cw = (w->w - 4) / 7, ch = (w->h - 4) / 7;
    recess_box(rp, w->x, w->y, 7 * cw + 4, 7 * ch + 4);
    for (int i = 0; i < 7; i++)
        text_center(rp, w->x + 2 + i * cw, w->y + 2, cw, ch, wdays[i], i >= 5 ? PEN_FILL : PEN_DIM);
    line(rp, w->x + 3, w->y + 2 + ch - 1, w->x + 7 * cw, w->y + 2 + ch - 1, PEN_SHINE);
    int off = first_wday(d->year, d->month), nd = days_in(d->year, d->month);
    for (int day = 1; day <= nd; day++)
    {
        int c = (off + day - 1) % 7, r = (off + day - 1) / 7 + 1;
        int x = w->x + 2 + c * cw, y = w->y + 2 + r * ch;
        char s[4];
        snprintf(s, sizeof(s), "%d", day);
        if (day == d->day)
            fill(rp, x + 1, y + 1, x + cw - 2, y + ch - 2, w->disabled ? PEN_GHOST : PEN_FILL);
        text_center(rp, x, y, cw, ch, s, w->disabled ? PEN_GHOST : day == d->day ? PEN_FILLTEXT : PEN_TEXT);
    }
}

static int date_input(AWidget *w, const AWInput *in)
{
    DateB *d = (DateB *)w;
    if (in->type != AWE_DOWN)
        return 1;
    int cw = (w->w - 4) / 7, ch = (w->h - 4) / 7;
    int c = (in->x - w->x - 2) / (cw ? cw : 1), r = (in->y - w->y - 2) / (ch ? ch : 1);
    int day = (r - 1) * 7 + c - first_wday(d->year, d->month) + 1;
    if (r >= 1 && c >= 0 && c < 7 && day >= 1 && day <= days_in(d->year, d->month) && day != d->day)
    {
        d->day = day;
        aw_redraw(w);
        aw_changed(w, day);
    }
    return 1;
}

static void date_set(AWidget *w, long v)
{
    DateB *d = (DateB *)w;
    d->day = v >= 1 && v <= days_in(d->year, d->month) ? (int)v : d->day;
}

static long date_get(AWidget *w) { return ((DateB *)w)->day; }

static const AWClass date_class = { "datebrowser", NULL, sizeof(DateB), date_measure, NULL, date_draw,
                                    date_input, date_set, date_get, NULL, NULL, NULL, NULL };

AWidget *aw_datebrowser(int year, int month, int day)
{
    DateB *d = (DateB *)aw_new(&date_class);
    aw_datebrowser_set(&d->base, year, month, day);
    return &d->base;
}

void aw_datebrowser_set(AWidget *w, int year, int month, int day)
{
    DateB *d = (DateB *)w;
    d->year = year;
    d->month = month >= 1 && month <= 12 ? month : 1;
    int nd = days_in(d->year, d->month);
    d->day = day < 1 ? 1 : day > nd ? nd : day;
    aw_redraw(w);
}

void aw_datebrowser_get(AWidget *w, int *year, int *month, int *day)
{
    DateB *d = (DateB *)w;
    if (year) *year = d->year;
    if (month) *month = d->month;
    if (day) *day = d->day;
}

/* ------------------------------------------------------------------ gradientslider.gadget */

typedef struct { AWidget base; int horiz; uint32_t from, to; long max, value; int drag; } Grad;

#define GKNOB 8

static void grad_measure(AWidget *w, int *mw, int *mh)
{
    if (((Grad *)w)->horiz) { *mw = 120; *mh = std_h(); }
    else                    { *mw = std_h(); *mh = 100; }
}

static void grad_draw(AWidget *w, struct ARastPort *rp)
{
    Grad *g = (Grad *)w;
    aeth_bevel(rp, w->x, w->y, w->w, w->h, 1);
    int len = (g->horiz ? w->w : w->h) - 4;
    for (int i = 0; i < len; i++)
    {
        uint32_t c = mix(g->from, g->to, i, len - 1);
        if (g->horiz) line(rp, w->x + 2 + i, w->y + 2, w->x + 2 + i, w->y + w->h - 3, c);
        else          line(rp, w->x + 2, w->y + 2 + i, w->x + w->w - 3, w->y + 2 + i, c);
    }
    int k = 2 + (int)((long)(len - GKNOB) * g->value / (g->max > 0 ? g->max : 1));
    if (g->horiz)
    {
        fill(rp, w->x + k, w->y + 1, w->x + k + GKNOB - 1, w->y + w->h - 2, g->drag ? PEN_FILL : PEN_BUTTON);
        aeth_bevel(rp, w->x + k, w->y + 1, GKNOB, w->h - 2, 0);
    }
    else
    {
        fill(rp, w->x + 1, w->y + k, w->x + w->w - 2, w->y + k + GKNOB - 1, g->drag ? PEN_FILL : PEN_BUTTON);
        aeth_bevel(rp, w->x + 1, w->y + k, w->w - 2, GKNOB, 0);
    }
}

static int grad_input(AWidget *w, const AWInput *in)
{
    Grad *g = (Grad *)w;
    long before = g->value;
    if (in->type == AWE_DOWN)
        g->drag = 1;
    if (in->type == AWE_UP)
        g->drag = 0;
    if ((in->type == AWE_DOWN || in->type == AWE_MOVE) && g->drag)
    {
        int len = (g->horiz ? w->w : w->h) - 4 - GKNOB;
        int pos = (g->horiz ? in->x - w->x : in->y - w->y) - 2 - GKNOB / 2;
        if (pos < 0) pos = 0;
        if (pos > len) pos = len;
        g->value = len > 0 ? ((long)pos * g->max + len / 2) / len : 0;
    }
    if (in->type == AWE_WHEEL)
    {
        g->value -= (long)(int)in->code;
        if (g->value < 0) g->value = 0;
        if (g->value > g->max) g->value = g->max;
    }
    aw_redraw(w);
    if (g->value != before)
        aw_changed(w, g->value);
    return 1;
}

static void grad_set(AWidget *w, long v) { Grad *g = (Grad *)w; g->value = v < 0 ? 0 : v > g->max ? g->max : v; }
static long grad_get(AWidget *w) { return ((Grad *)w)->value; }

static const AWClass grad_class = { "gradientslider", NULL, sizeof(Grad), grad_measure, NULL, grad_draw,
                                    grad_input, grad_set, grad_get, NULL, NULL, NULL, NULL };

AWidget *aw_gradientslider(int horizontal, uint32_t from, uint32_t to, long max, long value)
{
    Grad *g = (Grad *)aw_new(&grad_class);
    g->horiz = horizontal != 0;
    g->from = from;
    g->to = to;
    g->max = max > 0 ? max : 1;
    grad_set(&g->base, value);
    if (g->horiz) g->base.hstretch = 1;
    else          g->base.vstretch = 1;
    return &g->base;
}

void aw_gradientslider_colours(AWidget *w, uint32_t from, uint32_t to)
{
    Grad *g = (Grad *)w;
    g->from = from;
    g->to = to;
    aw_redraw(w);
}

/* ------------------------------------------------------------------ tapedeck.gadget */

typedef struct { AWidget base; int press, last, playing; } Tape;

#define TAPE_N 5

static void tape_measure(AWidget *w, int *mw, int *mh) { (void)w; *mh = std_h(); *mw = TAPE_N * (*mh + 8); }

static void tape_glyph(struct ARastPort *rp, int b, int x, int y, int w, int h, uint32_t c)
{
    int cx = x + w / 2, cy = y + h / 2, s = h / 2 - 3;
    switch (b)
    {
    case AW_TAPE_REWIND:
        arrow(rp, cx - s / 2, cy, AW_GLYPH_LEFT, s, c);
        arrow(rp, cx + s / 2, cy, AW_GLYPH_LEFT, s, c);
        break;
    case AW_TAPE_PLAY:
        arrow(rp, cx, cy, AW_GLYPH_RIGHT, s + 1, c);
        break;
    case AW_TAPE_FORWARD:
        arrow(rp, cx - s / 2, cy, AW_GLYPH_RIGHT, s, c);
        arrow(rp, cx + s / 2, cy, AW_GLYPH_RIGHT, s, c);
        break;
    case AW_TAPE_STOP:
        fill(rp, cx - s + 2, cy - s + 2, cx + s - 2, cy + s - 2, c);
        break;
    case AW_TAPE_PAUSE:
        fill(rp, cx - s + 2, cy - s + 2, cx - 2, cy + s - 2, c);
        fill(rp, cx + 2, cy - s + 2, cx + s - 2, cy + s - 2, c);
        break;
    }
}

static void tape_draw(AWidget *w, struct ARastPort *rp)
{
    Tape *t = (Tape *)w;
    int bw = w->w / TAPE_N;
    for (int b = 0; b < TAPE_N; b++)
    {
        int x = w->x + b * bw, on = t->press == b + 1 || (b == AW_TAPE_PLAY && t->playing);
        button_box(rp, x, w->y, b == TAPE_N - 1 ? w->w - b * bw : bw, w->h, on);
        tape_glyph(rp, b, x, w->y, bw, w->h, w->disabled ? PEN_GHOST : on ? PEN_HIGHLIGHT : PEN_TEXT);
    }
}

static int tape_input(AWidget *w, const AWInput *in)
{
    Tape *t = (Tape *)w;
    int bw = w->w / TAPE_N, b = (in->x - w->x) / (bw ? bw : 1);
    if (b >= TAPE_N) b = TAPE_N - 1;
    if (in->type == AWE_DOWN)
        t->last = b, t->press = b + 1;
    else if (in->type == AWE_MOVE)
        t->press = inside(w, in->x, in->y) && b == t->last ? b + 1 : 0;
    else if (in->type == AWE_UP)
    {
        t->press = 0;
        if (inside(w, in->x, in->y) && b == t->last)
        {
            if (b == AW_TAPE_PLAY) t->playing = 1;
            if (b == AW_TAPE_STOP || b == AW_TAPE_PAUSE) t->playing = 0;
            aw_redraw(w);
            aw_changed(w, b);
            return 1;
        }
    }
    aw_redraw(w);
    return 1;
}

static long tape_get(AWidget *w) { return ((Tape *)w)->last; }

static const AWClass tape_class = { "tapedeck", NULL, sizeof(Tape), tape_measure, NULL, tape_draw,
                                    tape_input, NULL, tape_get, NULL, NULL, NULL, NULL };

AWidget *aw_tapedeck(void)
{
    Tape *t = (Tape *)aw_new(&tape_class);
    t->last = -1;
    return &t->base;
}

/* ------------------------------------------------------------------ led.image */

typedef struct { AWidget base; int digits; long value; char *text; } Led;

/* segments a..g as bits 0..6 */
static const unsigned char seg7[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };

static int led_dw(AWidget *w) { (void)w; return aw_font()->height * 3 / 4 + 2; }

static void led_measure(AWidget *w, int *mw, int *mh)
{
    Led *l = (Led *)w;
    int n = l->text ? (int)strlen(l->text) : l->digits;
    *mh = aw_font()->height + 8;
    *mw = n * led_dw(w) + 8;
}

static void led_digit(struct ARastPort *rp, int x, int y, int w, int h, unsigned segs, uint32_t on, uint32_t off)
{
    int t = 2, mid = y + h / 2;
    struct { int x0, y0, x1, y1; } s[7] = {
        { x + t, y, x + w - t - 1, y + t - 1 },                       /* a */
        { x + w - t, y + t, x + w - 1, mid - 1 },                     /* b */
        { x + w - t, mid + 1, x + w - 1, y + h - t - 1 },             /* c */
        { x + t, y + h - t, x + w - t - 1, y + h - 1 },               /* d */
        { x, mid + 1, x + t - 1, y + h - t - 1 },                     /* e */
        { x, y + t, x + t - 1, mid - 1 },                             /* f */
        { x + t, mid - t / 2, x + w - t - 1, mid - t / 2 + t - 1 },   /* g */
    };
    for (int i = 0; i < 7; i++)
        fill(rp, s[i].x0, s[i].y0, s[i].x1, s[i].y1, (segs >> i) & 1 ? on : off);
}

static void led_draw(AWidget *w, struct ARastPort *rp)
{
    Led *l = (Led *)w;
    char buf[32];
    const char *s = l->text;
    if (!s)
    {
        snprintf(buf, sizeof(buf), "%*ld", l->digits, l->value);
        s = buf;
    }
    recess_box(rp, w->x, w->y, w->w, w->h);
    int n = (int)strlen(s), dw = led_dw(w), x = w->x + (w->w - n * dw) / 2 + 1, y = w->y + 4, h = w->h - 8;
    uint32_t on = w->disabled ? PEN_GHOST : PEN_FILL, off = mix(PEN_RECESS, PEN_LIGHT, 1, 2);
    for (int i = 0; i < n; i++, x += dw)
    {
        char c = s[i];
        if (c >= '0' && c <= '9')
            led_digit(rp, x, y, dw - 3, h, seg7[c - '0'], on, off);
        else if (c == '-')
            led_digit(rp, x, y, dw - 3, h, 0x40, on, off);
        else if (c == ':' || c == '.')
        {
            int cx = x + (dw - 3) / 2;
            if (c == ':')
                fill(rp, cx - 1, y + h / 3 - 1, cx, y + h / 3, on);
            fill(rp, cx - 1, y + h * 2 / 3, cx, y + h * 2 / 3 + 1, on);
        }
        else
            led_digit(rp, x, y, dw - 3, h, 0, on, off);
    }
}

static void led_set(AWidget *w, long v)
{
    Led *l = (Led *)w;
    l->value = v;
    free(l->text);
    l->text = NULL;
}

static long led_get(AWidget *w) { return ((Led *)w)->value; }
static void led_destroy(AWidget *w) { free(((Led *)w)->text); }

static void led_text(AWidget *w, const char *text)
{
    Led *l = (Led *)w;
    free(l->text);
    l->text = text ? strdup(text) : NULL;
}

static const AWClass led_class = { "led", NULL, sizeof(Led), led_measure, NULL, led_draw,
                                   NULL, led_set, led_get, NULL, led_destroy, led_text, NULL };

AWidget *aw_led(int digits, long value)
{
    Led *l = (Led *)aw_new(&led_class);
    l->digits = digits > 0 && digits < 20 ? digits : 2;
    l->value = value;
    return &l->base;
}


/* ------------------------------------------------------------------ listbrowser.gadget */

typedef struct { char **cells; int level, flags, sel; } LBRow;

typedef struct
{
    AWidget base;
    int     ncols, nrows, cap, rows;      /* rows: how many it asks room for */
    char  **titles;
    int    *weight, *cflags;
    LBRow  *row;
    int    *vis, nvis;                     /* the rows shown (closed parents hide their children) */
    int     top, sel, multi, drag, off;
    int     sortcol, sortdesc;
    uint32_t ls, lm;
    int     anchor, tree;             /* tree: some row has children or depth */
} LB;

#define LB_SB   16
#define LB_IND  14

static int lb_rh(void) { return aw_font()->height + 2; }
static int lb_th(LB *l) { return l->titles ? std_h() : 0; }
static int lb_rows(LB *l) { int r = (l->base.h - 4 - lb_th(l)) / lb_rh(); return r > 0 ? r : 1; }

static void lb_visible(LB *l)
{
    free(l->vis);
    l->vis = malloc((size_t)(l->nrows + 1) * sizeof(int));
    l->nvis = 0;
    l->tree = 0;
    for (int i = 0; i < l->nrows; i++)
        if (l->row[i].level > 0 || (l->row[i].flags & AW_LB_PARENT))
            l->tree = 1;
    int hide_below = -1;            /* the level under which rows are hidden */
    for (int i = 0; i < l->nrows; i++)
    {
        LBRow *r = &l->row[i];
        if (hide_below >= 0 && r->level > hide_below)
            continue;
        hide_below = -1;
        l->vis[l->nvis++] = i;
        if ((r->flags & AW_LB_PARENT) && !(r->flags & AW_LB_OPEN))
            hide_below = r->level;
    }
}

static void lb_clamp(LB *l)
{
    int maxtop = l->nvis - lb_rows(l);
    if (l->top > maxtop) l->top = maxtop;
    if (l->top < 0) l->top = 0;
}

static void lb_measure(AWidget *w, int *mw, int *mh)
{
    LB *l = (LB *)w;
    *mw = 0;
    for (int c = 0; c < l->ncols; c++)
        *mw += 60;
    if (*mw < 160) *mw = 160;
    *mw += LB_SB;
    *mh = l->rows * lb_rh() + 4 + lb_th(l);
}

/* the columns' left edges, over the width without the scroller */
static void lb_cols(LB *l, int *x, int *cw)
{
    int tw = 0, lw = l->base.w - LB_SB - 4, pos = l->base.x + 2;
    for (int c = 0; c < l->ncols; c++)
        tw += l->weight[c];
    for (int c = 0; c < l->ncols; c++)
    {
        x[c] = pos;
        cw[c] = c == l->ncols - 1 ? l->base.x + 2 + lw - pos : lw * l->weight[c] / (tw ? tw : 1);
        pos += cw[c];
    }
}

static void lb_knob(LB *l, int *ky, int *kh)
{
    AWidget *w = &l->base;
    int rows = lb_rows(l), area = w->h - 4 - 2 * LB_SB;
    int n = l->nvis > rows ? l->nvis : rows;
    *kh = n ? area * rows / n : area;
    if (*kh < 10) *kh = 10;
    if (*kh > area) *kh = area;
    int maxtop = l->nvis - rows;
    *ky = w->y + 2 + (maxtop > 0 ? (area - *kh) * l->top / maxtop : 0);
}

static void lb_draw(AWidget *w, struct ARastPort *rp)
{
    LB *l = (LB *)w;
    int lw = w->w - LB_SB, rh = lb_rh(), rows = lb_rows(l), th = lb_th(l);
    int cx[64], cw[64];
    lb_cols(l, cx, cw);
    recess_box(rp, w->x, w->y, lw, w->h);
    int sx0 = rp->cx0, sx1 = rp->cx1, sy0 = rp->cy0, sy1 = rp->cy1;
    /* the title bar: one button a column, the sorted one with its arrow */
    for (int c = 0; l->titles && c < l->ncols; c++)
    {
        button_box(rp, cx[c], w->y + 2, cw[c], th, 0);
        rp->cx0 = cx[c] + 2; rp->cx1 = cx[c] + cw[c] - 2;
        uint32_t tc = c == l->sortcol ? PEN_FILLTEXT : PEN_DIM;
        if (l->cflags[c] & AW_LB_RIGHT)
            text_at(rp, cx[c] + cw[c] - 6 - text_w(l->titles[c]) - (c == l->sortcol ? 12 : 0), w->y + 2, th, l->titles[c], tc);
        else
            text_at(rp, cx[c] + 6, w->y + 2, th, l->titles[c], tc);
        if (c == l->sortcol)
            arrow(rp, cx[c] + cw[c] - 10, w->y + 2 + th / 2, l->sortdesc ? AW_GLYPH_DOWN : AW_GLYPH_UP, 4, PEN_FILL);
        rp->cx0 = sx0; rp->cx1 = sx1;
    }
    int y0 = w->y + 2 + th;
    if (rp->cy0 < y0) rp->cy0 = y0;
    if (rp->cy1 > w->y + w->h - 2) rp->cy1 = w->y + w->h - 2;
    for (int r = 0; r < rows && l->top + r < l->nvis; r++)
    {
        int i = l->vis[l->top + r], y = y0 + r * rh;
        LBRow *row = &l->row[i];
        int sel = l->multi ? row->sel : i == l->sel;
        int dis = w->disabled || (row->flags & AW_LB_DISABLED);
        if (sel)
            fill(rp, w->x + 2, y, w->x + lw - 3, y + rh - 1, dis ? PEN_GHOST : PEN_FILL);
        uint32_t tc = dis ? PEN_GHOST : sel ? PEN_FILLTEXT : (row->flags & AW_LB_EMPH) ? PEN_FILLTEXT : PEN_TEXT;
        for (int c = 0; c < l->ncols; c++)
        {
            int x = cx[c] + 4;
            if (c == 0)
            {
                x += row->level * LB_IND;
                if (row->flags & AW_LB_PARENT)
                    arrow(rp, x + 4, y + rh / 2, (row->flags & AW_LB_OPEN) ? AW_GLYPH_DOWN : AW_GLYPH_RIGHT, 4,
                          sel ? PEN_FILLTEXT : PEN_DIM);
                if (l->tree)
                    x += LB_IND;
                if (row->flags & AW_LB_CHECK)
                {
                    int b = rh - 4;
                    fill(rp, x, y + 2, x + b - 1, y + 2 + b - 1, PEN_RECESS);
                    aeth_bevel(rp, x, y + 2, b, b, 1);
                    if (row->flags & AW_LB_CHECKED)
                        draw_glyph(rp, AW_GLYPH_CHECK, x, y + 2, b, b, dis ? PEN_GHOST : PEN_FILLTEXT);
                    x += b + 4;
                }
            }
            rp->cx0 = cx[c] > sx0 ? cx[c] : sx0;
            rp->cx1 = cx[c] + cw[c] - 2 < sx1 ? cx[c] + cw[c] - 2 : sx1;
            const char *t = row->cells[c] ? row->cells[c] : "";
            if (l->cflags[c] & AW_LB_RIGHT)
                x = cx[c] + cw[c] - 6 - text_w(t);
            text_at(rp, x, y, rh, t, tc);
            rp->cx0 = sx0; rp->cx1 = sx1;
        }
    }
    rp->cy0 = sy0; rp->cy1 = sy1;
    /* the scroller */
    int sx = w->x + lw, ay1 = w->y + w->h - 2 * LB_SB;
    fill(rp, sx, w->y, sx + LB_SB - 1, ay1 - 1, PEN_RECESS);
    aeth_bevel(rp, sx, w->y, LB_SB, ay1 - w->y, 1);
    int ky, kh;
    lb_knob(l, &ky, &kh);
    fill(rp, sx + 2, ky, sx + LB_SB - 3, ky + kh - 1, l->drag ? PEN_FILL : PEN_BUTTON);
    aeth_bevel(rp, sx + 2, ky, LB_SB - 4, kh, 0);
    for (int a = 0; a < 2; a++)
    {
        int ay = ay1 + a * LB_SB;
        button_box(rp, sx, ay, LB_SB, LB_SB, 0);
        arrow(rp, sx + LB_SB / 2, ay + LB_SB / 2, a ? AW_GLYPH_DOWN : AW_GLYPH_UP, 4, tcol(w));
    }
}

static int lb_cmp_col, lb_cmp_desc;
static LB *lb_cmp_l;

static int lb_numeric(const char *s, double *v)
{
    char *e;
    if (!s || !*s)
        return 0;
    *v = strtod(s, &e);
    return *e == 0;
}

static int lb_cmp(const void *a, const void *b)
{
    const int *ia = a, *ib = b;
    const char *x = lb_cmp_l->row[*ia].cells[lb_cmp_col], *y = lb_cmp_l->row[*ib].cells[lb_cmp_col];
    double dx, dy;
    int r, ex = !x || !*x, ey = !y || !*y;
    if (ex || ey)
        r = ey - ex;            /* empty cells first */
    else if (lb_numeric(x, &dx) && lb_numeric(y, &dy))
        r = dx < dy ? -1 : dx > dy;
    else
        r = strcasecmp(x ? x : "", y ? y : "");
    if (!r)
        r = *ia - *ib;          /* stable */
    return lb_cmp_desc ? -r : r;
}

void aw_lb_sort(AWidget *w, int col, int desc)
{
    LB *l = (LB *)w;
    if (col < 0 || col >= l->ncols || !l->nrows)
        return;
    /* the top-level rows, each carrying its children */
    int *heads = malloc((size_t)l->nrows * sizeof(int)), nh = 0;
    for (int i = 0; i < l->nrows; i++)
        if (l->row[i].level == 0)
            heads[nh++] = i;
    lb_cmp_l = l; lb_cmp_col = col; lb_cmp_desc = desc;
    qsort(heads, (size_t)nh, sizeof(int), lb_cmp);
    LBRow *nr = malloc((size_t)l->cap * sizeof(LBRow));
    int n = 0, selrow = l->sel;
    l->sel = -1;
    for (int h = 0; h < nh; h++)
    {
        int i = heads[h];
        do
        {
            if (i == selrow) l->sel = n;
            nr[n++] = l->row[i++];
        } while (i < l->nrows && l->row[i].level > 0);
    }
    free(l->row);
    l->row = nr;
    free(heads);
    l->sortcol = col;
    l->sortdesc = desc;
    lb_visible(l);
    lb_clamp(l);
    aw_redraw(w);
}

static void lb_scroll(LB *l, int by)
{
    l->top += by;
    lb_clamp(l);
}

static int lb_input(AWidget *w, const AWInput *in)
{
    LB *l = (LB *)w;
    int lw = w->w - LB_SB, th = lb_th(l);
    if (in->type == AWE_WHEEL)
    {
        lb_scroll(l, (int)in->code * 3);
        aw_redraw(w);
        return 1;
    }
    if (in->type == AWE_MOVE && l->drag)
    {
        int area = w->h - 4 - 2 * LB_SB, ky, kh;
        lb_knob(l, &ky, &kh);
        int maxtop = l->nvis - lb_rows(l), pos = in->y - l->off - (w->y + 2);
        if (maxtop > 0 && area > kh)
        {
            l->top = (pos * maxtop + (area - kh) / 2) / (area - kh);
            lb_clamp(l);
            aw_redraw(w);
        }
        return 1;
    }
    if (in->type == AWE_UP)
    {
        if (l->drag)
        {
            l->drag = 0;
            aw_redraw(w);
        }
        return 1;
    }
    if (in->type != AWE_DOWN)
        return 0;
    if (in->x >= w->x + lw)
    {
        int ay1 = w->y + w->h - 2 * LB_SB;
        if (in->y >= ay1)
            lb_scroll(l, in->y < ay1 + LB_SB ? -1 : 1);
        else
        {
            int ky, kh;
            lb_knob(l, &ky, &kh);
            if (in->y >= ky && in->y < ky + kh)
                l->drag = 1, l->off = in->y - ky;
            else
                lb_scroll(l, in->y < ky ? -lb_rows(l) : lb_rows(l));
        }
        aw_redraw(w);
        return 1;
    }
    int cx[64], cw[64];
    lb_cols(l, cx, cw);
    if (l->titles && in->y < w->y + 2 + th)
    {
        for (int c = 0; c < l->ncols; c++)
            if (in->x >= cx[c] && in->x < cx[c] + cw[c] && !(l->cflags[c] & AW_LB_NOSORT))
                aw_lb_sort(w, c, c == l->sortcol ? !l->sortdesc : 0);
        return 1;
    }
    int vr = l->top + (in->y - w->y - 2 - th) / lb_rh();
    if (vr < 0 || vr >= l->nvis)
        return 1;
    int i = l->vis[vr];
    LBRow *row = &l->row[i];
    if (row->flags & AW_LB_DISABLED)
        return 1;
    int x = cx[0] + 4 + row->level * LB_IND;
    /* the tree triangle opens and closes */
    if ((row->flags & AW_LB_PARENT) && in->x < x + LB_IND)
    {
        row->flags ^= AW_LB_OPEN;
        lb_visible(l);
        lb_clamp(l);
        aw_redraw(w);
        return 1;
    }
    if (l->tree)
        x += LB_IND;
    if ((row->flags & AW_LB_CHECK) && in->x >= x && in->x < x + lb_rh())
    {
        row->flags ^= AW_LB_CHECKED;
        aw_redraw(w);
        aw_changed(w, i);
        return 1;
    }
    int dbl = i == l->sel && aeth_double_click(l->ls, l->lm, in->secs, in->micros);
    l->ls = dbl ? 0 : in->secs;
    l->lm = in->micros;
    if (l->multi)
    {
        int shift = (in->qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
        if (shift && l->anchor >= 0)
        {
            /* Shift: from the last clicked to this one */
            int a = -1, b = vr;
            for (int k = 0; k < l->nvis; k++)
                if (l->vis[k] == l->anchor) a = k;
            if (a < 0) a = vr;
            if (a > b) { int t = a; a = b; b = t; }
            for (int k = a; k <= b; k++)
                l->row[l->vis[k]].sel = 1;
        }
        else if (!dbl)
        {
            row->sel = !row->sel;
            l->anchor = i;
        }
    }
    l->sel = i;
    aw_redraw(w);
    if (w->win)
        aw_changed_dbl(w, i, dbl);
    return 1;
}

static void lb_set(AWidget *w, long v)
{
    LB *l = (LB *)w;
    l->sel = v >= -1 && v < l->nrows ? (int)v : -1;
    if (l->sel >= 0)
    {
        /* open its parents and bring it into view */
        int lev = l->row[l->sel].level;
        for (int i = l->sel - 1; i >= 0 && lev > 0; i--)
            if (l->row[i].level < lev)
            {
                l->row[i].flags |= AW_LB_OPEN;
                lev = l->row[i].level;
            }
        lb_visible(l);
        for (int k = 0; k < l->nvis; k++)
            if (l->vis[k] == l->sel && (k < l->top || k >= l->top + lb_rows(l)))
                l->top = k - 1;
        lb_clamp(l);
    }
}

static long lb_get(AWidget *w) { return ((LB *)w)->sel; }

static void lb_free_rows(LB *l)
{
    for (int i = 0; i < l->nrows; i++)
    {
        for (int c = 0; c < l->ncols; c++)
            free(l->row[i].cells[c]);
        free(l->row[i].cells);
    }
    l->nrows = 0;
}

static void lb_destroy(AWidget *w)
{
    LB *l = (LB *)w;
    lb_free_rows(l);
    for (int c = 0; l->titles && c < l->ncols; c++)
        free(l->titles[c]);
    free(l->titles);
    free(l->weight);
    free(l->cflags);
    free(l->row);
    free(l->vis);
}

static const AWClass lb_class = { "listbrowser", NULL, sizeof(LB), lb_measure, NULL, lb_draw, lb_input,
                                  lb_set, lb_get, NULL, lb_destroy, NULL, NULL };

AWidget *aw_listbrowser(int ncols, const char **titles, int rows)
{
    LB *l = (LB *)aw_new(&lb_class);
    l->ncols = ncols < 1 ? 1 : ncols > 64 ? 64 : ncols;
    l->rows = rows > 0 ? rows : 6;
    l->weight = calloc((size_t)l->ncols, sizeof(int));
    l->cflags = calloc((size_t)l->ncols, sizeof(int));
    for (int c = 0; c < l->ncols; c++)
        l->weight[c] = 1;
    if (titles)
    {
        l->titles = calloc((size_t)l->ncols, sizeof(char *));
        for (int c = 0; c < l->ncols; c++)
            l->titles[c] = strdup(titles[c] ? titles[c] : "");
    }
    l->sel = l->anchor = l->sortcol = -1;
    lb_visible(l);
    l->base.hstretch = l->base.vstretch = 1;
    return &l->base;
}

void aw_lb_column(AWidget *w, int col, int weight, int flags)
{
    LB *l = (LB *)w;
    if (col < 0 || col >= l->ncols)
        return;
    l->weight[col] = weight > 0 ? weight : 1;
    l->cflags[col] = flags;
}

void aw_lb_clear(AWidget *w)
{
    LB *l = (LB *)w;
    lb_free_rows(l);
    l->sel = l->anchor = -1;
    l->top = 0;
    lb_visible(l);
    aw_redraw(w);
}

int aw_lb_add(AWidget *w, const char **cells, int level, int flags)
{
    LB *l = (LB *)w;
    if (l->nrows == l->cap)
    {
        l->cap = l->cap ? l->cap * 2 : 32;
        l->row = realloc(l->row, (size_t)l->cap * sizeof(LBRow));
    }
    LBRow *r = &l->row[l->nrows];
    r->cells = calloc((size_t)l->ncols, sizeof(char *));
    for (int c = 0; c < l->ncols; c++)
        r->cells[c] = strdup(cells && cells[c] ? cells[c] : "");
    r->level = level < 0 ? 0 : level;
    r->flags = flags;
    r->sel = 0;
    l->nrows++;
    lb_visible(l);
    return l->nrows - 1;
}

int aw_lb_count(AWidget *w) { return ((LB *)w)->nrows; }

const char *aw_lb_cell(AWidget *w, int row, int col)
{
    LB *l = (LB *)w;
    return row >= 0 && row < l->nrows && col >= 0 && col < l->ncols ? l->row[row].cells[col] : "";
}

int aw_lb_flags(AWidget *w, int row)
{
    LB *l = (LB *)w;
    return row >= 0 && row < l->nrows ? l->row[row].flags : 0;
}

void aw_lb_set_flags(AWidget *w, int row, int flags)
{
    LB *l = (LB *)w;
    if (row < 0 || row >= l->nrows)
        return;
    l->row[row].flags = flags;
    lb_visible(l);
    lb_clamp(l);
    aw_redraw(w);
}

void aw_lb_multi(AWidget *w, int on) { ((LB *)w)->multi = on; }

int aw_lb_selected(AWidget *w, int row)
{
    LB *l = (LB *)w;
    if (row < 0 || row >= l->nrows)
        return 0;
    return l->multi ? l->row[row].sel : row == l->sel;
}

void aw_lb_select(AWidget *w, int row, int on)
{
    LB *l = (LB *)w;
    if (row < 0 || row >= l->nrows)
        return;
    if (l->multi)
        l->row[row].sel = on;
    else
        l->sel = on ? row : -1;
    aw_redraw(w);
}

/* ------------------------------------------------------------------ colorwheel.gadget */

typedef struct { AWidget base; double h, s; int drag; } Wheel;

uint32_t aw_hsv(double h, double s, double v);
uint32_t aw_hsv(double h, double s, double v)
{
    /* h 0..360, s, v 0..1 */
    double c = v * s, hh = h / 60.0, x = c * (1 - __builtin_fabs(__builtin_fmod(hh, 2) - 1)), m = v - c;
    double r = 0, g = 0, b = 0;
    if (hh < 1)      { r = c; g = x; }
    else if (hh < 2) { r = x; g = c; }
    else if (hh < 3) { g = c; b = x; }
    else if (hh < 4) { g = x; b = c; }
    else if (hh < 5) { r = x; b = c; }
    else             { r = c; b = x; }
    return ((uint32_t)((r + m) * 255 + .5) << 16) | ((uint32_t)((g + m) * 255 + .5) << 8) | (uint32_t)((b + m) * 255 + .5);
}

void aw_rgb_hsv(uint32_t rgb, double *h, double *s, double *v);
void aw_rgb_hsv(uint32_t rgb, double *h, double *s, double *v)
{
    double r = ((rgb >> 16) & 255) / 255.0, g = ((rgb >> 8) & 255) / 255.0, b = (rgb & 255) / 255.0;
    double mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b), d = mx - mn;
    *v = mx;
    *s = mx > 0 ? d / mx : 0;
    if (d <= 0)      *h = 0;
    else if (mx == r) *h = 60 * __builtin_fmod((g - b) / d + 6, 6);
    else if (mx == g) *h = 60 * ((b - r) / d + 2);
    else              *h = 60 * ((r - g) / d + 4);
}

static void wheel_measure(AWidget *w, int *mw, int *mh) { (void)w; *mw = *mh = 120; }

static void wheel_geom(AWidget *w, int *cx, int *cy, int *rad)
{
    int d = w->w < w->h ? w->w : w->h;
    *rad = d / 2 - 3;
    *cx = w->x + w->w / 2;
    *cy = w->y + w->h / 2;
}

static void wheel_draw(AWidget *w, struct ARastPort *rp)
{
    Wheel *wh = (Wheel *)w;
    fill(rp, w->x, w->y, w->x + w->w - 1, w->y + w->h - 1, PEN_BACKGROUND);
    int cx, cy, r;
    wheel_geom(w, &cx, &cy, &r);
    for (int y = -r - 2; y <= r + 2; y++)
        for (int x = -r - 2; x <= r + 2; x++)
        {
            double d = __builtin_sqrt((double)(x * x + y * y));
            if (d <= r)
            {
                double ang = __builtin_atan2(-(double)y, (double)x) * 180.0 / 3.14159265358979;
                if (ang < 0) ang += 360;
                uint32_t c = aw_hsv(ang, d / r, w->disabled ? 0.4 : 1.0);
                unsigned a = d > r - 1 ? (unsigned)((r - d + 1) * 255) : 255;
                blend(rp, cx + x, cy + y, (a << 24) | c);
            }
            else if (d <= r + 2)
                blend(rp, cx + x, cy + y, 0xFF000000u | (d <= r + 1 ? PEN_SHADOW : PEN_SHINE));
        }
    /* the picked point: a small ring */
    double a = wh->h * 3.14159265358979 / 180.0;
    int px = cx + (int)(__builtin_cos(a) * wh->s * r), py = cy - (int)(__builtin_sin(a) * wh->s * r);
    for (int k = 0; k < 24; k++)
    {
        double t = k * 3.14159265358979 / 12;
        blend(rp, px + (int)(__builtin_cos(t) * 4), py + (int)(__builtin_sin(t) * 4), 0xFF000000u | PEN_SHADOW);
        blend(rp, px + (int)(__builtin_cos(t) * 3), py + (int)(__builtin_sin(t) * 3), 0xFF000000u | PEN_FILLTEXT);
    }
}

static int wheel_input(AWidget *w, const AWInput *in)
{
    Wheel *wh = (Wheel *)w;
    if (in->type == AWE_UP) { wh->drag = 0; return 1; }
    if (in->type == AWE_DOWN) wh->drag = 1;
    if (!wh->drag || (in->type != AWE_DOWN && in->type != AWE_MOVE))
        return 1;
    int cx, cy, r;
    wheel_geom(w, &cx, &cy, &r);
    double dx = in->x - cx, dy = cy - in->y, d = __builtin_sqrt(dx * dx + dy * dy);
    double ang = __builtin_atan2(dy, dx) * 180.0 / 3.14159265358979;
    if (ang < 0) ang += 360;
    wh->h = ang;
    wh->s = d / r > 1 ? 1 : d / r;
    aw_redraw(w);
    aw_changed(w, (long)aw_hsv(wh->h, wh->s, 1));
    return 1;
}

static void wheel_set(AWidget *w, long v)
{
    Wheel *wh = (Wheel *)w;
    double val;
    aw_rgb_hsv((uint32_t)v, &wh->h, &wh->s, &val);
}

static long wheel_get(AWidget *w) { Wheel *wh = (Wheel *)w; return (long)aw_hsv(wh->h, wh->s, 1); }

static const AWClass wheel_class = { "colorwheel", NULL, sizeof(Wheel), wheel_measure, NULL, wheel_draw,
                                     wheel_input, wheel_set, wheel_get, NULL, NULL, NULL, NULL };

AWidget *aw_colorwheel(uint32_t rgb)
{
    Wheel *wh = (Wheel *)aw_new(&wheel_class);
    wheel_set(&wh->base, (long)rgb);
    return &wh->base;
}
