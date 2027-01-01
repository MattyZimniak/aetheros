/*
 * AetherOS libaether — widgets (see include/aether/widget.h): the base, layout groups, the
 * standard widgets in the AmigaOS 3.2 look, the window that runs them.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/widget.h>

#include <linux/input-event-codes.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GHOST    PEN_GHOST
#define SPACING  6
#define PAD      8
#define SCROLL_W 16

struct AWWindow
{
    struct AWindow *win;
    int      wx, wy;            /* where it was opened (for the layout dump) */
    char     title[128];
    AWidget *root;
    AWidget *focus;             /* the text field with the cursor */
    AWidget *grab;              /* the widget the button went down on */
    AWEvent  pending[32];
    int      np;
    int      mx, my;            /* the pointer, for the wheel */
    int      dbl;               /* set by a list for the event being made */
};

struct AFont *aw_font(void)
{
    static struct AFont *f;
    if (!f)
        f = aeth_screen_font();
    if (!f)
        f = aeth_default_font();
    return f;
}

static int std_h(void) { return aw_font()->height + 6; }
static int text_w(const char *s) { return aeth_text_length(aw_font(), s ? s : "", -1); }

/* ------------------------------------------------------------------ the base */

/* a method: this class's, else the nearest super class's */
#define METHOD(w, m) ({ const AWClass *c_ = (w)->cls; while (c_ && !c_->m) c_ = c_->super; c_ ? c_->m : NULL; })

AWidget *aw_new(const AWClass *cls)
{
    AWidget *w = calloc(1, cls->size ? cls->size : sizeof(AWidget));
    w->cls = cls;
    return w;
}

void aw_add(AWidget *g, AWidget *c)
{
    if (!c)
        return;
    g->kids = realloc(g->kids, (size_t)(g->nkids + 1) * sizeof(AWidget *));
    g->kids[g->nkids++] = c;
    c->parent = g;
}

static void set_window(AWidget *w, AWWindow *win)
{
    w->win = win;
    for (int i = 0; i < w->nkids; i++)
        set_window(w->kids[i], win);
}

static void measure(AWidget *w, int *mw, int *mh)
{
    void (*f)(AWidget *, int *, int *) = METHOD(w, measure);
    *mw = *mh = 0;
    if (f)
        f(w, mw, mh);
    if (*mw < w->minw) *mw = w->minw;
    if (*mh < w->minh) *mh = w->minh;
}

static void arrange(AWidget *w)
{
    void (*f)(AWidget *) = METHOD(w, arrange);
    if (f)
        f(w);
}

static void draw(AWidget *w, struct ARastPort *rp)
{
    if (w->hidden)
        return;
    void (*f)(AWidget *, struct ARastPort *) = METHOD(w, draw);
    if (f)
        f(w, rp);
    int (*clip)(AWidget *, int, int *, int *, int *, int *) = METHOD(w, clip_kid);
    for (int i = 0; i < w->nkids; i++)
    {
        int x0, y0, x1, y1, c0 = rp->cx0, c1 = rp->cy0, c2 = rp->cx1, c3 = rp->cy1;
        if (clip && clip(w, i, &x0, &y0, &x1, &y1))
        {
            if (rp->cx0 < x0) rp->cx0 = x0;
            if (rp->cy0 < y0) rp->cy0 = y0;
            if (rp->cx1 > x1) rp->cx1 = x1;
            if (rp->cy1 > y1) rp->cy1 = y1;
        }
        if (rp->cx0 < rp->cx1 && rp->cy0 < rp->cy1)
            draw(w->kids[i], rp);
        rp->cx0 = c0; rp->cy0 = c1; rp->cx1 = c2; rp->cy1 = c3;
    }
}

/* the clip its containers put on a widget (a part of a virtual group) */
static void ancestor_clip(AWidget *w, struct ARastPort *rp)
{
    for (AWidget *k = w, *p = w->parent; p; k = p, p = p->parent)
    {
        int (*clip)(AWidget *, int, int *, int *, int *, int *) = METHOD(p, clip_kid);
        if (!clip)
            continue;
        int idx = 0, x0, y0, x1, y1;
        while (idx < p->nkids && p->kids[idx] != k)
            idx++;
        if (clip(p, idx, &x0, &y0, &x1, &y1))
        {
            if (rp->cx0 < x0) rp->cx0 = x0;
            if (rp->cy0 < y0) rp->cy0 = y0;
            if (rp->cx1 > x1) rp->cx1 = x1;
            if (rp->cy1 > y1) rp->cy1 = y1;
        }
    }
}

static struct ARastPort *rport(AWidget *w)
{
    struct ARastPort *rp = &w->win->win->rp;
    rp->font = aw_font();
    rp->jam2 = 0;
    aeth_set_clip(rp, 0, 0, w->win->win->Width, w->win->win->Height);
    return rp;
}

int aw_shown(AWidget *w)
{
    for (; w; w = w->parent)
        if (w->hidden)
            return 0;
    return 1;
}

void aw_redraw(AWidget *w)
{
    if (!w->win || !w->win->win || w->w <= 0 || !aw_shown(w))
        return;
    struct ARastPort *rp = rport(w);
    ancestor_clip(w, rp);
    if (rp->cx0 >= rp->cx1 || rp->cy0 >= rp->cy1)
        return;
    draw(w, rp);
    aeth_refresh_window(w->win->win, w->x, w->y, w->w, w->h);
}

static void queue(AWWindow *win, AWEvent ev)
{
    if (win && win->np < 32)
        win->pending[win->np++] = ev;
}

static int linking;

void aw_changed(AWidget *w, long value)
{
    for (struct AWConn *c = w->conns; c; c = c->next)
    {
        if (c->fn)
            c->fn(w, value, c->user);
        else if (c->target && !linking)
        {
            /* a link: the value into the other widget, without coming back */
            linking = 1;
            aw_set(c->target, value);
            aw_changed(c->target, value);
            linking = 0;
        }
    }
    if (w->win && !linking)
    {
        AWEvent ev = { .src = w, .id = w->id, .value = value, .kind = AWV_CHANGED, .dbl = w->win->dbl };
        queue(w->win, ev);
    }
    if (w->win)
        w->win->dbl = 0;
}

void aw_changed_dbl(AWidget *w, long value, int dbl)
{
    if (w->win)
        w->win->dbl = dbl;
    aw_changed(w, value);
}

void aw_connect(AWidget *src, AWSignal fn, void *user)
{
    struct AWConn *c = calloc(1, sizeof(*c));
    c->fn = fn;
    c->user = user;
    c->next = src->conns;
    src->conns = c;
}

void aw_link(AWidget *src, AWidget *target)
{
    struct AWConn *c = calloc(1, sizeof(*c));
    c->target = target;
    c->next = src->conns;
    src->conns = c;
}

void aw_set(AWidget *w, long v)
{
    void (*f)(AWidget *, long) = METHOD(w, set_value);
    if (f)
    {
        f(w, v);
        aw_redraw(w);
    }
}

long aw_get(AWidget *w)
{
    long (*f)(AWidget *) = METHOD(w, get_value);
    return f ? f(w) : 0;
}

void aw_disable(AWidget *w, int d)
{
    w->disabled = d;
    if (d && w->win && w->win->focus == w)
        aw_focus(NULL);
    aw_redraw(w);
}

AWidget *aw_id(AWidget *w, int id)
{
    w->id = id;
    return w;
}

AWidget *aw_stretch(AWidget *w, int across, int down)
{
    w->hstretch = across;
    w->vstretch = down;
    return w;
}

AWidget *aw_min_size(AWidget *w, int width, int height)
{
    w->minw = width;
    w->minh = height;
    return w;
}

AWidget *aw_labeled(const char *label, AWidget *w)
{
    free(w->label);
    w->label = strdup(label ? label : "");
    return w;
}

/* ------------------------------------------------------------------ drawing helpers */

static void fill(struct ARastPort *rp, int x0, int y0, int x1, int y1, uint32_t c)
{
    rp->apen = c;
    aeth_rect_fill(rp, x0, y0, x1, y1);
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

static uint32_t tcol(AWidget *w) { return w->disabled ? GHOST : PEN_TEXT; }

static int inside(AWidget *w, int x, int y)
{
    return x >= w->x && y >= w->y && x < w->x + w->w && y < w->y + w->h;
}

/* ------------------------------------------------------------------ groups */

typedef struct
{
    AWidget base;
    int     horizontal, flags;
    char   *title;
    int     labw;               /* the label column (vertical groups) */
} Group;

static int title_h(Group *g) { return g->title ? aw_font()->height : 0; }
static int pad_of(Group *g) { return (g->flags & AW_FRAME) ? PAD : 0; }

static int label_room(AWidget *k)
{
    return k->label ? text_w(k->label) + 8 : 0;
}

static void group_measure(AWidget *w, int *mw, int *mh)
{
    Group *g = (Group *)w;
    int sum = 0, max = 0, maxlab = 0, n = w->nkids;
    for (int i = 0; i < n; i++)
        if (!g->horizontal && w->kids[i]->label)
        {
            int l = label_room(w->kids[i]);
            if (l > maxlab) maxlab = l;
        }
    g->labw = maxlab;
    int eq = 0;
    for (int i = 0; i < n; i++)
    {
        int cw, ch;
        measure(w->kids[i], &cw, &ch);
        if (g->horizontal)
        {
            cw += label_room(w->kids[i]);
            if (cw > eq) eq = cw;
            sum += cw;
            if (ch > max) max = ch;
        }
        else
        {
            /* labelled children sit after the label column; the others take the whole width */
            if (w->kids[i]->label)
                cw += maxlab;
            sum += ch;
            if (cw > max) max = cw;
        }
    }
    if (g->horizontal && (g->flags & AW_EQUAL))
        sum = eq * n;
    int gaps = n > 1 ? (n - 1) * SPACING : 0, p = pad_of(g);
    if (g->horizontal)
    {
        *mw = sum + gaps + 2 * p;
        *mh = max + 2 * p + title_h(g);
    }
    else
    {
        *mw = max + 2 * p;
        *mh = sum + gaps + 2 * p + title_h(g);
    }
    if (g->title && *mw < text_w(g->title) + 40)
        *mw = text_w(g->title) + 40;
}

static void group_arrange(AWidget *w)
{
    Group *g = (Group *)w;
    int n = w->nkids, p = pad_of(g), th = title_h(g);
    int x0 = w->x + p, y0 = w->y + p + th, aw = w->w - 2 * p, ah = w->h - 2 * p - th;
    int mins[256], minh[256], total = 0, stretchers = 0, eq = 0;
    if (n > 256)
        n = 256;
    int dummyw, dummyh;
    group_measure(w, &dummyw, &dummyh);         /* the label column */
    for (int i = 0; i < n; i++)
    {
        AWidget *k = w->kids[i];
        measure(k, &mins[i], &minh[i]);
        if (g->horizontal)
        {
            mins[i] += label_room(k);
            if (mins[i] > eq) eq = mins[i];
            stretchers += k->hstretch ? 1 : 0;
        }
        else
            stretchers += k->vstretch ? 1 : 0;
    }
    if (g->horizontal && (g->flags & AW_EQUAL))
        for (int i = 0; i < n; i++)
            if (!w->kids[i]->hstretch)
                mins[i] = eq;
    for (int i = 0; i < n; i++)
        total += g->horizontal ? mins[i] : minh[i];
    int extra = (g->horizontal ? aw : ah) - total - (n > 1 ? (n - 1) * SPACING : 0);
    if (extra < 0)
        extra = 0;
    int pos = g->horizontal ? x0 : y0, given = 0, seen = 0;
    for (int i = 0; i < n; i++)
    {
        AWidget *k = w->kids[i];
        int st = g->horizontal ? k->hstretch : k->vstretch;
        int add = 0;
        if (st && stretchers)
        {
            seen++;
            add = seen == stretchers ? extra - given : extra / stretchers;
            given += add;
        }
        if (g->horizontal)
        {
            int lw = label_room(k);
            k->x = pos + lw;
            k->w = mins[i] + add - lw;
            k->h = k->vstretch ? ah : minh[i];
            k->y = y0 + (ah - k->h) / 2;
            pos += mins[i] + add + SPACING;
        }
        else
        {
            int lab = k->label ? g->labw : 0;
            k->x = x0 + lab;
            k->y = pos;
            k->h = minh[i] + add;
            int full = aw - lab;
            k->w = k->hstretch ? full : (mins[i] < full ? mins[i] : full);
            pos += k->h + SPACING;
        }
        arrange(k);
    }
}

static void group_draw(AWidget *w, struct ARastPort *rp)
{
    Group *g = (Group *)w;
    /* the labels of the column, right-aligned before their widgets */
    for (int i = 0; i < w->nkids; i++)
    {
        AWidget *k = w->kids[i];
        if (!k->label || !k->label[0])
            continue;
        int lw = text_w(k->label), h = k->h < std_h() ? k->h : std_h();
        fill(rp, k->x - lw - 8, k->y, k->x - 1, k->y + h - 1, PEN_BACKGROUND);
        text_at(rp, k->x - lw - 8, k->y, h, k->label, tcol(k));
    }
    if (g->flags & AW_FRAME)
    {
        int ty = w->y + title_h(g) / 2;
        aeth_bevel(rp, w->x, ty, w->w, w->h - title_h(g) / 2, 1);
        aeth_bevel(rp, w->x + 1, ty + 1, w->w - 2, w->h - title_h(g) / 2 - 2, 0);
        if (g->title)
        {
            int tw = text_w(g->title);
            fill(rp, w->x + 10, w->y, w->x + 18 + tw, w->y + title_h(g), PEN_BACKGROUND);
            text_at(rp, w->x + 14, w->y, title_h(g), g->title, PEN_TEXT);
        }
    }
}

static void group_destroy(AWidget *w)
{
    free(((Group *)w)->title);
}

static const AWClass group_class = { "group", NULL, sizeof(Group), group_measure, group_arrange, group_draw,
                                     NULL, NULL, NULL, NULL, group_destroy, NULL, NULL };

static AWidget *group_v(int horizontal, int flags, va_list ap)
{
    Group *g = (Group *)aw_new(&group_class);
    g->horizontal = horizontal;
    g->flags = flags;
    AWidget *k;
    while ((k = va_arg(ap, AWidget *)))
    {
        aw_add(&g->base, k);
        if (k->hstretch) g->base.hstretch = 1;
        if (k->vstretch) g->base.vstretch = 1;
    }
    if (!horizontal)
        g->base.hstretch = 1;
    return &g->base;
}

AWidget *aw_vgroup(int flags, ...)
{
    va_list ap;
    va_start(ap, flags);
    AWidget *w = group_v(0, flags, ap);
    va_end(ap);
    return w;
}

AWidget *aw_hgroup(int flags, ...)
{
    va_list ap;
    va_start(ap, flags);
    AWidget *w = group_v(1, flags, ap);
    va_end(ap);
    w->hstretch = 1;
    return w;
}

AWidget *aw_group_title(AWidget *w, const char *title)
{
    Group *g = (Group *)w;
    free(g->title);
    g->title = strdup(title);
    g->flags |= AW_FRAME;
    return w;
}

static const AWClass space_class = { "space", NULL, sizeof(AWidget), NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL };

AWidget *aw_space(void)
{
    return aw_stretch(aw_new(&space_class), 1, 1);
}

/* ------------------------------------------------------------------ button */

typedef struct { AWidget base; char *text; int pressed; } Button;

static void button_measure(AWidget *w, int *mw, int *mh)
{
    *mw = text_w(((Button *)w)->text) + 24;
    *mh = std_h();
}

static void button_draw(AWidget *w, struct ARastPort *rp)
{
    Button *b = (Button *)w;
    fill(rp, w->x, w->y, w->x + w->w - 1, w->y + w->h - 1, b->pressed ? PEN_PRESSED : PEN_BUTTON);
    aeth_bevel(rp, w->x, w->y, w->w, w->h, b->pressed);
    text_center(rp, w->x, w->y, w->w, w->h, b->text, b->pressed ? PEN_SHINE : tcol(w));
}

static int button_input(AWidget *w, const AWInput *in)
{
    Button *b = (Button *)w;
    int was = b->pressed;
    if (in->type == AWE_DOWN)
        b->pressed = 1;
    else if (in->type == AWE_MOVE)
        b->pressed = inside(w, in->x, in->y);
    else if (in->type == AWE_UP)
    {
        b->pressed = 0;
        aw_redraw(w);
        if (inside(w, in->x, in->y))
            aw_changed(w, 1);
        return 1;
    }
    if (b->pressed != was)
        aw_redraw(w);
    return 1;
}

static void text_destroy(AWidget *w) { free(((Button *)w)->text); }

static const AWClass button_class = { "button", NULL, sizeof(Button), button_measure, NULL, button_draw,
                                      button_input, NULL, NULL, NULL, text_destroy, NULL, NULL };

AWidget *aw_button(const char *text, int id)
{
    Button *b = (Button *)aw_new(&button_class);
    b->text = strdup(text ? text : "");
    b->base.id = id;
    return &b->base;
}

/* ------------------------------------------------------------------ checkbox: a button that keeps its state */

typedef struct { Button b; int checked; } Check;

static void check_measure(AWidget *w, int *mw, int *mh)
{
    *mh = std_h();
    *mw = *mh + 10 + 8 + text_w(((Button *)w)->text);
}

static void check_draw(AWidget *w, struct ARastPort *rp)
{
    Check *c = (Check *)w;
    int bh = w->h < std_h() ? w->h : std_h(), bw = bh + 10;
    fill(rp, w->x, w->y, w->x + w->w - 1, w->y + bh - 1, PEN_BACKGROUND);
    aeth_bevel(rp, w->x, w->y, bw, bh, c->b.pressed);
    if (c->checked)
    {
        rp->apen = tcol(w);
        int cx = w->x + bw / 2 - 6, cy = w->y + bh / 2;
        for (int t = 0; t < 2; t++)
        {
            aeth_move(rp, cx, cy + t);
            aeth_draw(rp, cx + 4, cy + 4 + t);
            aeth_draw(rp, cx + 12, cy - 5 + t);
        }
    }
    text_at(rp, w->x + bw + 8, w->y, bh, c->b.text, tcol(w));
}

static int check_input(AWidget *w, const AWInput *in)
{
    Check *c = (Check *)w;
    if (in->type == AWE_UP)
    {
        c->b.pressed = 0;
        if (inside(w, in->x, in->y))
        {
            c->checked = !c->checked;
            aw_redraw(w);
            aw_changed(w, c->checked);
        }
        else
            aw_redraw(w);
        return 1;
    }
    return button_input(w, in);
}

static void check_set(AWidget *w, long v) { ((Check *)w)->checked = v != 0; }
static long check_get(AWidget *w) { return ((Check *)w)->checked; }

static const AWClass check_class = { "checkbox", &button_class, sizeof(Check), check_measure, NULL, check_draw,
                                     check_input, check_set, check_get, NULL, NULL, NULL, NULL };

AWidget *aw_checkbox(const char *text, int checked)
{
    Check *c = (Check *)aw_new(&check_class);
    c->b.text = strdup(text ? text : "");
    c->checked = checked != 0;
    return &c->b.base;
}

/* ------------------------------------------------------------------ chooser (cycle) */

typedef struct { Button b; const char **labels; int n, sel, popup; } Chooser;

int aw_popup_menu_min(AWWindow *w, int x, int y, int minw, const char **items, int n);

static void chooser_measure(AWidget *w, int *mw, int *mh)
{
    Chooser *c = (Chooser *)w;
    int m = 40;
    for (int i = 0; i < c->n; i++)
        if (text_w(c->labels[i]) > m)
            m = text_w(c->labels[i]);
    *mh = std_h();
    *mw = m + *mh + 24;
}

static void chooser_draw(AWidget *w, struct ARastPort *rp)
{
    Chooser *c = (Chooser *)w;
    int pr = c->b.pressed;
    fill(rp, w->x, w->y, w->x + w->w - 1, w->y + w->h - 1, pr ? PEN_PRESSED : PEN_BUTTON);
    aeth_bevel(rp, w->x, w->y, w->w, w->h, pr);
    if (c->popup)
    {
        /* ReAction's pop-up chooser: the choice, then a separator and the drop-down arrow */
        int h = w->h, sep = w->x + w->w - h - 2, cx = sep + 2 + h / 2, cy = w->y + h / 2;
        text_center(rp, w->x + 4, w->y, sep - w->x - 4, h, c->sel < c->n ? c->labels[c->sel] : "",
                    pr ? PEN_HIGHLIGHT : tcol(w));
        rp->apen = PEN_SHADOW; aeth_move(rp, sep, w->y + 3); aeth_draw(rp, sep, w->y + h - 4);
        rp->apen = PEN_SHINE; aeth_move(rp, sep + 1, w->y + 3); aeth_draw(rp, sep + 1, w->y + h - 4);
        rp->apen = pr ? PEN_HIGHLIGHT : tcol(w);
        for (int k = 0; k < 4; k++)
        {
            aeth_move(rp, cx - 3 + k, cy - 2 + k);
            aeth_draw(rp, cx + 3 - k, cy - 2 + k);
        }
        aeth_move(rp, cx - 4, cy + 4); aeth_draw(rp, cx + 4, cy + 4);
        return;
    }
    /* the cycle glyph and its separator */
    int h = w->h, s = h / 2 - 2, cx = w->x + 2 + h / 2, cy = w->y + h / 2;
    rp->apen = pr ? PEN_HIGHLIGHT : tcol(w);
    aeth_move(rp, cx + s / 2, cy - s / 2); aeth_draw(rp, cx - s / 2, cy - s / 2);
    aeth_draw(rp, cx - s / 2, cy + s / 2); aeth_draw(rp, cx + s / 2, cy + s / 2); aeth_draw(rp, cx + s / 2, cy - 1);
    aeth_move(rp, cx + s / 2 - 2, cy - 3); aeth_draw(rp, cx + s / 2, cy - 1); aeth_draw(rp, cx + s / 2 + 2, cy - 3);
    int sep = w->x + h + 2;
    rp->apen = PEN_SHADOW; aeth_move(rp, sep, w->y + 3); aeth_draw(rp, sep, w->y + h - 4);
    rp->apen = PEN_SHINE; aeth_move(rp, sep + 1, w->y + 3); aeth_draw(rp, sep + 1, w->y + h - 4);
    text_center(rp, sep + 2, w->y, w->x + w->w - sep - 2, h, c->sel < c->n ? c->labels[c->sel] : "",
                pr ? PEN_HIGHLIGHT : tcol(w));
}

static int chooser_input(AWidget *w, const AWInput *in)
{
    Chooser *c = (Chooser *)w;
    if (c->popup && in->type == AWE_DOWN && c->n)
    {
        /* ReAction's chooser: the list pops up under it; the popup takes the rest of the click */
        if (w->win)
            w->win->grab = NULL;
        c->b.pressed = 1;
        aw_redraw(w);
        int r = aw_popup_menu_min(w->win, w->x, w->y + w->h, w->w, c->labels, c->n);
        c->b.pressed = 0;
        if (r >= 0 && r != c->sel)
        {
            c->sel = r;
            aw_redraw(w);
            aw_changed(w, r);
        }
        else
            aw_redraw(w);
        return 1;
    }
    if (c->popup)
        return 1;
    if (in->type == AWE_UP)
    {
        c->b.pressed = 0;
        if (inside(w, in->x, in->y) && c->n)
        {
            int back = (in->qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
            c->sel = (c->sel + (back ? c->n - 1 : 1)) % c->n;
            aw_redraw(w);
            aw_changed(w, c->sel);
        }
        else
            aw_redraw(w);
        return 1;
    }
    return button_input(w, in);
}

static void chooser_set(AWidget *w, long v) { Chooser *c = (Chooser *)w; c->sel = v >= 0 && v < c->n ? (int)v : 0; }
static long chooser_get(AWidget *w) { return ((Chooser *)w)->sel; }

static const AWClass chooser_class = { "chooser", &button_class, sizeof(Chooser), chooser_measure, NULL, chooser_draw,
                                       chooser_input, chooser_set, chooser_get, NULL, NULL, NULL, NULL };

void aw_chooser_popup(AWidget *w, int on)
{
    if (w->cls == &chooser_class)
        ((Chooser *)w)->popup = on;
}

AWidget *aw_chooser(const char **labels, int n, int sel)
{
    Chooser *c = (Chooser *)aw_new(&chooser_class);
    c->b.text = strdup("");
    c->labels = labels;
    c->n = n;
    c->sel = sel >= 0 && sel < n ? sel : 0;
    c->b.base.hstretch = 1;
    return &c->b.base;
}

static const AWClass label_class, boxtext_class;

/* ------------------------------------------------------------------ string, password, integer */

typedef struct
{
    AWidget base;
    char *text;
    int   max, cursor, scroll, secret, numeric;
    long  min, maxv, value;
} String;

static int u_next(const char *s, int i) { if (!s[i]) return i; i++; while (s[i] && ((unsigned char)s[i] & 0xC0) == 0x80) i++; return i; }
static int u_prev(const char *s, int i) { if (i <= 0) return 0; i--; while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80) i--; return i; }

static void string_measure(AWidget *w, int *mw, int *mh)
{
    String *s = (String *)w;
    *mh = std_h();
    *mw = s->numeric ? text_w("0000000") + 16 : 120;
}

/* what is shown: the text, or a bullet per character */
static void shown(String *s, char *out, size_t size, int *cur)
{
    if (!s->secret)
    {
        snprintf(out, size, "%s", s->text);
        *cur = s->cursor;
        return;
    }
    size_t o = 0;
    int chars = 0;
    for (int i = 0; s->text[i] && o + 4 < size; i++)
        if (((unsigned char)s->text[i] & 0xC0) != 0x80)
        {
            if (i < s->cursor) chars++;
            memcpy(out + o, "•", 3);
            o += 3;
        }
    out[o] = 0;
    *cur = chars * 3;
}

static void string_draw(AWidget *w, struct ARastPort *rp)
{
    String *s = (String *)w;
    int act = w->win && w->win->focus == w;
    aeth_bevel(rp, w->x, w->y, w->w, w->h, 0);
    aeth_bevel(rp, w->x + 1, w->y + 1, w->w - 2, w->h - 2, 1);
    fill(rp, w->x + 2, w->y + 2, w->x + w->w - 3, w->y + w->h - 3, PEN_RECESS);
    char buf[4200];
    int cur;
    shown(s, buf, sizeof(buf), &cur);
    int ix = w->x + 4, iw = w->w - 8;
    if (s->scroll > cur) s->scroll = cur;
    while (s->scroll < cur && aeth_text_length(aw_font(), buf + s->scroll, cur - s->scroll) > iw - 8)
        s->scroll = u_next(buf, s->scroll);
    int sx0 = rp->cx0, sx1 = rp->cx1;
    if (rp->cx0 < ix) rp->cx0 = ix;
    if (rp->cx1 > ix + iw) rp->cx1 = ix + iw;
    int cx = ix + aeth_text_length(aw_font(), buf + s->scroll, cur - s->scroll);
    if (act)
    {
        int cw = buf[cur] ? aeth_text_length(aw_font(), buf + cur, u_next(buf, cur) - cur) : aw_font()->width / 2 + 2;
        fill(rp, cx, w->y + 3, cx + cw - 1, w->y + w->h - 4, PEN_FILL);
    }
    text_at(rp, ix, w->y, w->h, buf + s->scroll, tcol(w));
    if (act && buf[cur])
    {
        char one[8] = { 0 };
        memcpy(one, buf + cur, (size_t)(u_next(buf, cur) - cur));
        text_at(rp, cx, w->y, w->h, one, PEN_FILLTEXT);
    }
    rp->cx0 = sx0;
    rp->cx1 = sx1;
}

static void string_commit(String *s)
{
    if (s->numeric)
    {
        long v = strtol(s->text, NULL, 10);
        if (v < s->min) v = s->min;
        if (v > s->maxv) v = s->maxv;
        s->value = v;
        snprintf(s->text, (size_t)s->max + 1, "%ld", v);
    }
}

static void insert_text(String *s, const char *t, size_t l)
{
    size_t have = strlen(s->text);
    if (have + l > (size_t)s->max)
        return;
    memmove(s->text + s->cursor + l, s->text + s->cursor, have - (size_t)s->cursor + 1);
    memcpy(s->text + s->cursor, t, l);
    s->cursor += (int)l;
}

static int string_input(AWidget *w, const AWInput *in)
{
    String *s = (String *)w;
    if (in->type == AWE_DOWN)
    {
        aw_focus(w);
        /* the cursor at the click */
        char buf[4200];
        int cur;
        shown(s, buf, sizeof(buf), &cur);
        int x = in->x - (w->x + 4), pos = s->scroll;
        while (buf[pos] && aeth_text_length(aw_font(), buf + s->scroll, u_next(buf, pos) - s->scroll) <= x)
            pos = u_next(buf, pos);
        if (s->secret)
        {
            int chars = pos / 3, k = 0;
            for (int i = 0; i < chars && s->text[k]; i++)
                k = u_next(s->text, k);
            pos = k;
        }
        s->cursor = pos;
        aw_redraw(w);
        return 1;
    }
    if (in->type == AWE_KEY)
    {
        switch (in->code)
        {
        case KEY_LEFT: s->cursor = u_prev(s->text, s->cursor); break;
        case KEY_RIGHT: s->cursor = u_next(s->text, s->cursor); break;
        case KEY_HOME: s->cursor = 0; break;
        case KEY_END: s->cursor = (int)strlen(s->text); break;
        default: return 0;
        }
        aw_redraw(w);
        return 1;
    }
    if (in->type != AWE_TEXT)
        return 0;
    unsigned char c = (unsigned char)in->text[0];
    int amiga = (in->qual & (IEQUALIFIER_LCOMMAND | IEQUALIFIER_RCOMMAND)) != 0;
    if (c == '\r' || c == '\n')
    {
        string_commit(s);
        aw_redraw(w);
        aw_changed(w, s->numeric ? s->value : 1);     /* text: 1 = Return (Tab gives 0) */
        return 1;
    }
    if (amiga && (c == 'c' || c == 'C'))
    {
        if (!s->secret)
            aeth_clip_set(s->text, strlen(s->text));
        return 1;
    }
    if (amiga && (c == 'v' || c == 'V'))
    {
        size_t len;
        char *t = aeth_clip_get(&len);
        if (t)
        {
            t[strcspn(t, "\r\n")] = 0;
            if (!s->numeric)
                insert_text(s, t, strlen(t));
            free(t);
        }
    }
    else if (amiga && (c == 'x' || c == 'X'))
    {
        s->text[0] = 0;
        s->cursor = s->scroll = 0;
    }
    else if (c == '\b')
    {
        int p = u_prev(s->text, s->cursor);
        memmove(s->text + p, s->text + s->cursor, strlen(s->text + s->cursor) + 1);
        s->cursor = p;
    }
    else if (c == 0x7f)
    {
        int n = u_next(s->text, s->cursor);
        memmove(s->text + s->cursor, s->text + n, strlen(s->text + n) + 1);
    }
    else if (c >= 0x20 && !amiga)
    {
        if (s->numeric && !((c >= '0' && c <= '9') || (c == '-' && s->cursor == 0)))
            return 1;
        insert_text(s, in->text, strlen(in->text));
    }
    else
        return 0;
    aw_redraw(w);
    return 1;
}

static void string_focus(AWidget *w, int on)
{
    String *s = (String *)w;
    if (on)
        s->cursor = (int)strlen(s->text);
    else if (s->numeric)
    {
        long before = s->value;
        string_commit(s);
        if (s->value != before)
            aw_changed(w, s->value);
    }
    aw_redraw(w);
}

static void string_set(AWidget *w, long v)
{
    String *s = (String *)w;
    if (!s->numeric)
        return;
    if (v < s->min) v = s->min;
    if (v > s->maxv) v = s->maxv;
    s->value = v;
    snprintf(s->text, (size_t)s->max + 1, "%ld", v);
    s->cursor = (int)strlen(s->text);
}

static long string_get(AWidget *w) { return ((String *)w)->value; }

static void string_destroy(AWidget *w)
{
    String *s = (String *)w;
    /* a password does not stay in memory */
    memset(s->text, 0, (size_t)s->max + 1);
    free(s->text);
}

static const AWClass string_class = { "string", NULL, sizeof(String), string_measure, NULL, string_draw,
                                      string_input, string_set, string_get, string_focus, string_destroy, NULL, NULL };

static AWidget *new_string(const char *text, int maxchars)
{
    String *s = (String *)aw_new(&string_class);
    s->max = maxchars > 0 ? maxchars : 256;
    s->text = calloc(1, (size_t)s->max + 1);
    snprintf(s->text, (size_t)s->max + 1, "%s", text ? text : "");
    s->cursor = (int)strlen(s->text);
    s->base.focusable = 1;
    s->base.hstretch = 1;
    return &s->base;
}

AWidget *aw_string(const char *text, int maxchars) { return new_string(text, maxchars * 4); }

AWidget *aw_password(int maxchars)
{
    AWidget *w = new_string("", maxchars * 4);
    ((String *)w)->secret = 1;
    return w;
}

AWidget *aw_integer(long min, long max, long value)
{
    AWidget *w = new_string("", 24);
    String *s = (String *)w;
    s->numeric = 1;
    s->min = min;
    s->maxv = max;
    string_set(w, value);
    w->hstretch = 0;
    return w;
}

void aw_set_text(AWidget *w, const char *text)
{
    void (*st)(AWidget *, const char *) = METHOD(w, set_text);
    if (st)
    {
        st(w, text);
        aw_redraw(w);
        return;
    }
    if (w->cls == &string_class)
    {
        String *s = (String *)w;
        snprintf(s->text, (size_t)s->max + 1, "%s", text ? text : "");
        s->cursor = (int)strlen(s->text);
        s->scroll = 0;
        if (s->numeric)
            s->value = strtol(s->text, NULL, 10);
    }
    else if (w->cls == &button_class || w->cls == &check_class || w->cls == &label_class || w->cls == &boxtext_class)
    {
        Button *b = (Button *)w;
        free(b->text);
        b->text = strdup(text ? text : "");
    }
    aw_redraw(w);
}

const char *aw_get_text(AWidget *w)
{
    const char *(*gt)(AWidget *) = METHOD(w, get_text);
    if (gt)
        return gt(w);
    if (w->cls == &string_class)
        return ((String *)w)->text;
    if (w->cls == &button_class || w->cls == &check_class || w->cls == &label_class || w->cls == &boxtext_class)
        return ((Button *)w)->text ? ((Button *)w)->text : "";
    return "";
}

void aw_unfocus(AWidget *any)
{
    if (!any || !any->win || !any->win->focus)
        return;
    AWidget *old = any->win->focus;
    any->win->focus = NULL;
    void (*f)(AWidget *, int) = METHOD(old, focus);
    if (f) f(old, 0);
}

void aw_focus(AWidget *w)
{
    if (!w || !w->win)
        return;
    AWWindow *win = w->win;
    if (win->focus == w)
        return;
    AWidget *old = win->focus;
    win->focus = w->focusable && !w->disabled ? w : NULL;
    if (old)
    {
        void (*f)(AWidget *, int) = METHOD(old, focus);
        if (f) f(old, 0);
    }
    if (win->focus)
    {
        void (*f)(AWidget *, int) = METHOD(win->focus, focus);
        if (f) f(win->focus, 1);
    }
}

/* ------------------------------------------------------------------ slider */

typedef struct { AWidget base; long min, max, value; int drag, off; } Slider;

static void slider_measure(AWidget *w, int *mw, int *mh) { *mw = 100; *mh = std_h(); }

static void knob(Slider *s, int *kx, int *kw)
{
    AWidget *w = &s->base;
    int span = w->w - 4;
    long range = s->max - s->min + 1;
    *kw = range > 0 ? span / (int)(range < span ? range : span) : span;
    if (*kw < 14) *kw = 14;
    if (*kw > span) *kw = span;
    *kx = w->x + 2 + (range > 1 ? (int)((long)(span - *kw) * (s->value - s->min) / (range - 1)) : 0);
}

static void slider_draw(AWidget *w, struct ARastPort *rp)
{
    Slider *s = (Slider *)w;
    fill(rp, w->x, w->y, w->x + w->w - 1, w->y + w->h - 1, PEN_BACKGROUND);
    aeth_bevel(rp, w->x, w->y, w->w, w->h, 1);
    int kx, kw;
    knob(s, &kx, &kw);
    fill(rp, kx, w->y + 2, kx + kw - 1, w->y + w->h - 3, s->drag ? PEN_FILL : PEN_BACKGROUND);
    aeth_bevel(rp, kx, w->y + 2, kw, w->h - 4, 0);
}

static int slider_input(AWidget *w, const AWInput *in)
{
    Slider *s = (Slider *)w;
    int kx, kw;
    knob(s, &kx, &kw);
    long before = s->value;
    if (in->type == AWE_DOWN)
    {
        if (in->x >= kx && in->x < kx + kw)
        {
            s->drag = 1;
            s->off = in->x - kx;
        }
        else
        {
            long step = (s->max - s->min) / 10;
            if (step < 1) step = 1;
            s->value += in->x < kx ? -step : step;
        }
    }
    else if (in->type == AWE_MOVE && s->drag)
    {
        int span = w->w - 4 - kw, pos = in->x - s->off - (w->x + 2);
        if (pos < 0) pos = 0;
        if (pos > span) pos = span;
        s->value = s->min + (span > 0 ? ((s->max - s->min) * pos + span / 2) / span : 0);
    }
    else if (in->type == AWE_UP)
        s->drag = 0;
    else if (in->type == AWE_WHEEL)
        s->value -= in->code;
    if (s->value < s->min) s->value = s->min;
    if (s->value > s->max) s->value = s->max;
    aw_redraw(w);
    if (s->value != before)
        aw_changed(w, s->value);
    return 1;
}

static void slider_set(AWidget *w, long v)
{
    Slider *s = (Slider *)w;
    s->value = v < s->min ? s->min : v > s->max ? s->max : v;
}

static long slider_get(AWidget *w) { return ((Slider *)w)->value; }

static const AWClass slider_class = { "slider", NULL, sizeof(Slider), slider_measure, NULL, slider_draw,
                                      slider_input, slider_set, slider_get, NULL, NULL, NULL, NULL };

AWidget *aw_slider(long min, long max, long value)
{
    Slider *s = (Slider *)aw_new(&slider_class);
    s->min = min;
    s->max = max > min ? max : min;
    slider_set(&s->base, value);
    s->base.hstretch = 1;
    return &s->base;
}

/* ------------------------------------------------------------------ list (listbrowser) */

typedef struct { AWidget base; const char **items; int n, sel, top, rows, drag, off; uint32_t ls, lm; } List;

static int row_h(void) { return aw_font()->height + 2; }
static int list_rows(List *l) { return (l->base.h - 4) / row_h(); }

static void list_measure(AWidget *w, int *mw, int *mh)
{
    List *l = (List *)w;
    *mw = 160;
    *mh = l->rows * row_h() + 4;
}

static void list_knob(List *l, int *ky, int *kh)
{
    AWidget *w = &l->base;
    int rows = list_rows(l), area = w->h - 4 - 2 * SCROLL_W;
    int n = l->n > rows ? l->n : rows;
    *kh = n ? area * rows / n : area;
    if (*kh < 10) *kh = 10;
    if (*kh > area) *kh = area;
    int maxtop = l->n - rows;
    *ky = w->y + 2 + (maxtop > 0 ? (area - *kh) * l->top / maxtop : 0);
}

static void list_draw(AWidget *w, struct ARastPort *rp)
{
    List *l = (List *)w;
    int lw = w->w - SCROLL_W, rh = row_h(), rows = list_rows(l);
    aeth_bevel(rp, w->x, w->y, lw, w->h, 1);
    fill(rp, w->x + 1, w->y + 1, w->x + lw - 2, w->y + w->h - 2, PEN_RECESS);
    int sx1 = rp->cx1;
    if (rp->cx1 > w->x + lw - 2) rp->cx1 = w->x + lw - 2;
    for (int r = 0; r < rows && l->top + r < l->n; r++)
    {
        int i = l->top + r, y = w->y + 2 + r * rh, sel = i == l->sel;
        if (sel)
            fill(rp, w->x + 2, y, w->x + lw - 3, y + rh - 1, PEN_FILL);
        text_at(rp, w->x + 6, y, rh, l->items[i], w->disabled ? GHOST : sel ? PEN_FILLTEXT : PEN_TEXT);
    }
    rp->cx1 = sx1;
    int sx = w->x + lw, ay1 = w->y + w->h - 2 * SCROLL_W;
    fill(rp, sx, w->y, sx + SCROLL_W - 1, ay1 - 1, PEN_BACKGROUND);
    aeth_bevel(rp, sx, w->y, SCROLL_W, ay1 - w->y, 1);
    int ky, kh;
    list_knob(l, &ky, &kh);
    aeth_bevel(rp, sx + 2, ky, SCROLL_W - 4, kh, 0);
    for (int a = 0; a < 2; a++)
    {
        int ay = ay1 + a * SCROLL_W;
        fill(rp, sx, ay, sx + SCROLL_W - 1, ay + SCROLL_W - 1, PEN_BACKGROUND);
        aeth_bevel(rp, sx, ay, SCROLL_W, SCROLL_W, 0);
        rp->apen = PEN_TEXT;
        int cx = sx + SCROLL_W / 2, cy = ay + SCROLL_W / 2;
        for (int k = 0; k < 4; k++)
        {
            int yy = a == 0 ? cy - 2 + k : cy + 1 - k;
            aeth_move(rp, cx - k, yy);
            aeth_draw(rp, cx + k, yy);
        }
    }
}

static void list_scroll(List *l, int by)
{
    int maxtop = l->n - list_rows(l);
    l->top += by;
    if (l->top > maxtop) l->top = maxtop;
    if (l->top < 0) l->top = 0;
}

static int list_input(AWidget *w, const AWInput *in)
{
    List *l = (List *)w;
    int lw = w->w - SCROLL_W;
    if (in->type == AWE_WHEEL)
    {
        list_scroll(l, (int)in->code * 3);
        aw_redraw(w);
        return 1;
    }
    if (in->type == AWE_MOVE && l->drag)
    {
        int area = w->h - 4 - 2 * SCROLL_W, ky, kh;
        list_knob(l, &ky, &kh);
        int maxtop = l->n - list_rows(l), pos = in->y - l->off - (w->y + 2);
        if (maxtop > 0 && area > kh)
        {
            l->top = (pos * maxtop + (area - kh) / 2) / (area - kh);
            list_scroll(l, 0);
            aw_redraw(w);
        }
        return 1;
    }
    if (in->type == AWE_UP)
    {
        l->drag = 0;
        return 1;
    }
    if (in->type != AWE_DOWN)
        return 0;
    if (in->x < w->x + lw)
    {
        int i = l->top + (in->y - w->y - 2) / row_h();
        if (i < 0 || i >= l->n)
            return 1;
        int dbl = i == l->sel && aeth_double_click(l->ls, l->lm, in->secs, in->micros);
        l->ls = dbl ? 0 : in->secs;
        l->lm = in->micros;
        l->sel = i;
        aw_redraw(w);
        if (w->win)
            w->win->dbl = dbl;
        aw_changed(w, i);
        return 1;
    }
    int ay1 = w->y + w->h - 2 * SCROLL_W;
    if (in->y >= ay1)
        list_scroll(l, in->y < ay1 + SCROLL_W ? -1 : 1);
    else
    {
        int ky, kh;
        list_knob(l, &ky, &kh);
        if (in->y >= ky && in->y < ky + kh)
        {
            l->drag = 1;
            l->off = in->y - ky;
        }
        else
            list_scroll(l, in->y < ky ? -list_rows(l) : list_rows(l));
    }
    aw_redraw(w);
    return 1;
}

static void list_set(AWidget *w, long v)
{
    List *l = (List *)w;
    l->sel = v >= -1 && v < l->n ? (int)v : -1;
    if (l->sel >= 0 && (l->sel < l->top || l->sel >= l->top + list_rows(l)))
    {
        l->top = l->sel - 1;
        list_scroll(l, 0);
    }
}

static long list_get(AWidget *w) { return ((List *)w)->sel; }

static const AWClass list_class = { "list", NULL, sizeof(List), list_measure, NULL, list_draw, list_input,
                                    list_set, list_get, NULL, NULL, NULL, NULL };

AWidget *aw_list(const char **items, int n, int rows)
{
    List *l = (List *)aw_new(&list_class);
    l->items = items;
    l->n = n;
    l->sel = -1;
    l->rows = rows > 0 ? rows : 6;
    l->base.hstretch = l->base.vstretch = 1;
    return &l->base;
}

/* ------------------------------------------------------------------ radio (MX) */

typedef struct { AWidget base; const char **labels; int n, sel; } Radio;

static void radio_measure(AWidget *w, int *mw, int *mh)
{
    Radio *r = (Radio *)w;
    int m = 0;
    for (int i = 0; i < r->n; i++)
        if (text_w(r->labels[i]) > m) m = text_w(r->labels[i]);
    *mw = m + std_h() + 14;
    *mh = r->n * std_h();
}

static void radio_draw(AWidget *w, struct ARastPort *rp)
{
    Radio *r = (Radio *)w;
    int h = std_h(), bs = h - 6;
    fill(rp, w->x, w->y, w->x + w->w - 1, w->y + w->h - 1, PEN_BACKGROUND);
    for (int i = 0; i < r->n; i++)
    {
        int y = w->y + i * h;
        aeth_bevel(rp, w->x, y + 3, bs + 4, bs, i == r->sel);
        if (i == r->sel)
            fill(rp, w->x + 4, y + 6, w->x + bs - 1, y + bs, PEN_FILL);
        text_at(rp, w->x + bs + 12, y, h, r->labels[i], tcol(w));
    }
}

static int radio_input(AWidget *w, const AWInput *in)
{
    Radio *r = (Radio *)w;
    if (in->type != AWE_DOWN)
        return 1;
    int i = (in->y - w->y) / std_h();
    if (i >= 0 && i < r->n && i != r->sel)
    {
        r->sel = i;
        aw_redraw(w);
        aw_changed(w, i);
    }
    return 1;
}

static void radio_set(AWidget *w, long v) { Radio *r = (Radio *)w; r->sel = v >= 0 && v < r->n ? (int)v : 0; }
static long radio_get(AWidget *w) { return ((Radio *)w)->sel; }

static const AWClass radio_class = { "radio", NULL, sizeof(Radio), radio_measure, NULL, radio_draw, radio_input,
                                     radio_set, radio_get, NULL, NULL, NULL, NULL };

AWidget *aw_radio(const char **labels, int n, int sel)
{
    Radio *r = (Radio *)aw_new(&radio_class);
    r->labels = labels;
    r->n = n;
    r->sel = sel >= 0 && sel < n ? sel : 0;
    return &r->base;
}

void aw_set_items(AWidget *w, const char **items, int n)
{
    if (w->cls == &list_class)
    {
        List *l = (List *)w;
        l->items = items;
        l->n = n;
        if (l->sel >= n) l->sel = -1;
        list_scroll(l, 0);
    }
    else if (w->cls == &chooser_class)
    {
        Chooser *c = (Chooser *)w;
        c->labels = items;
        c->n = n;
        if (c->sel >= n) c->sel = 0;
    }
    else if (w->cls == &radio_class)
    {
        Radio *r = (Radio *)w;
        r->labels = items;
        r->n = n;
        if (r->sel >= n) r->sel = 0;
    }
    aw_redraw(w);
}

/* ------------------------------------------------------------------ label, text */

static void label_measure(AWidget *w, int *mw, int *mh)
{
    *mw = text_w(((Button *)w)->text) + 4;
    *mh = std_h();
}

static void label_draw(AWidget *w, struct ARastPort *rp)
{
    fill(rp, w->x, w->y, w->x + w->w - 1, w->y + w->h - 1, PEN_BACKGROUND);
    text_at(rp, w->x + 2, w->y, w->h, ((Button *)w)->text, tcol(w));
}

static void boxtext_measure(AWidget *w, int *mw, int *mh)
{
    *mw = text_w(((Button *)w)->text) + 16;
    if (*mw < 60) *mw = 60;
    *mh = std_h();
}

static void boxtext_draw(AWidget *w, struct ARastPort *rp)
{
    fill(rp, w->x, w->y, w->x + w->w - 1, w->y + w->h - 1, PEN_BACKGROUND);
    aeth_bevel(rp, w->x, w->y, w->w, w->h, 1);
    int sx1 = rp->cx1;
    if (rp->cx1 > w->x + w->w - 3) rp->cx1 = w->x + w->w - 3;
    text_at(rp, w->x + 6, w->y, w->h, ((Button *)w)->text, tcol(w));
    rp->cx1 = sx1;
}

static const AWClass label_class = { "label", NULL, sizeof(Button), label_measure, NULL, label_draw, NULL,
                                     NULL, NULL, NULL, text_destroy, NULL, NULL };
static const AWClass boxtext_class = { "text", NULL, sizeof(Button), boxtext_measure, NULL, boxtext_draw, NULL,
                                       NULL, NULL, NULL, text_destroy, NULL, NULL };

AWidget *aw_label(const char *text)
{
    Button *b = (Button *)aw_new(&label_class);
    b->text = strdup(text ? text : "");
    return &b->base;
}

AWidget *aw_text(const char *text)
{
    Button *b = (Button *)aw_new(&boxtext_class);
    b->text = strdup(text ? text : "");
    b->base.hstretch = 1;
    return &b->base;
}

/* ------------------------------------------------------------------ the window */

static AWidget *widget_at(AWidget *w, int x, int y)
{
    int (*clip)(AWidget *, int, int *, int *, int *, int *) = METHOD(w, clip_kid);
    for (int i = w->nkids - 1; i >= 0; i--)
    {
        AWidget *k = w->kids[i];
        int x0, y0, x1, y1;
        if (clip && clip(w, i, &x0, &y0, &x1, &y1) && (x < x0 || y < y0 || x >= x1 || y >= y1))
            continue;
        if (!k->hidden && inside(k, x, y))
        {
            AWidget *deep = widget_at(k, x, y);
            if (deep)
                return deep;
            if (METHOD(k, input) && !k->disabled)
                return k;
        }
    }
    return NULL;
}

static void focusables(AWidget *w, AWidget **out, int *n, int max)
{
    if (w->hidden)
        return;
    if (w->focusable && !w->disabled && *n < max)
        out[(*n)++] = w;
    for (int i = 0; i < w->nkids; i++)
        focusables(w->kids[i], out, n, max);
}

/* tests: AETHER_LAYOUT_DUMP=dir writes dir/TITLE.layout: one widget a line, with its place on the
 * screen, so a test finds "Zapisz" by name */
static void dump_one(FILE *f, AWWindow *win, AWidget *w)
{
    if (w->hidden)
        return;
    const char *text = aw_get_text(w);
    int ox = win->wx + 4, oy = win->wy + aw_font()->height + 6;
    fprintf(f, "%s\t%s\t%s\t%d\t%d\t%d\t%d\t%d\n", w->cls->name, w->label ? w->label : "", text, w->id,
            ox + w->x, oy + w->y, w->w, w->h);
    for (int i = 0; i < w->nkids; i++)
        dump_one(f, win, w->kids[i]);
}

static void dump_layout(AWWindow *win)
{
    const char *dir = getenv("AETHER_LAYOUT_DUMP");
    if (!dir)
        return;
    char path[600];
    snprintf(path, sizeof(path), "%s/%s.layout", dir, win->title);
    FILE *f = fopen(path, "w");
    if (!f)
        return;
    dump_one(f, win, win->root);
    fclose(f);
}

static void layout_window(AWWindow *win)
{
    AWidget *r = win->root;
    r->x = PAD;
    r->y = PAD;
    r->w = win->win->Width - 2 * PAD;
    r->h = win->win->Height - 2 * PAD;
    arrange(r);
    dump_layout(win);
}

void aw_relayout(AWWindow *win)
{
    layout_window(win);
    aw_window_redraw(win);
}

void aw_window_redraw(AWWindow *win)
{
    struct ARastPort *rp = &win->win->rp;
    rp->font = aw_font();
    aeth_set_clip(rp, 0, 0, win->win->Width, win->win->Height);
    rp->apen = PEN_BACKGROUND;
    aeth_rect_fill(rp, 0, 0, win->win->Width - 1, win->win->Height - 1);
    draw(win->root, rp);
    aeth_refresh_window(win->win, 0, 0, 0, 0);
}

AWWindow *aw_window_open_at(const char *title, AWidget *root, int flags, int x, int y)
{
    AWWindow *win = calloc(1, sizeof(*win));
    win->root = root;
    win->wx = x;
    win->wy = y;
    snprintf(win->title, sizeof(win->title), "%s", title ? title : "");
    set_window(root, win);
    int mw, mh;
    measure(root, &mw, &mh);
    uint32_t wf = WFLG_DRAGBAR | WFLG_DEPTHGADGET | WFLG_ACTIVATE;
    if (flags & AW_CLOSE) wf |= WFLG_CLOSEGADGET;
    if (flags & AW_SIZE) wf |= WFLG_SIZEGADGET;
    win->win = aeth_open_window(x, y, mw + 2 * PAD, mh + 2 * PAD, title, wf,
                                IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_VANILLAKEY | IDCMP_RAWKEY |
                                IDCMP_MENUPICK | IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE);
    if (!win->win)
    {
        free(win);
        return NULL;
    }
    layout_window(win);
    aw_window_redraw(win);
    /* the first text field (not a number) gets the cursor */
    AWidget *f[64];
    int n = 0;
    focusables(root, f, &n, 64);
    for (int i = 0; i < n; i++)
        if (f[i]->cls == &string_class && !((String *)f[i])->numeric)
        {
            aw_focus(f[i]);
            break;
        }
    return win;
}

AWWindow *aw_window_open(const char *title, AWidget *root, int flags)
{
    int sw, sh, mw, mh;
    aeth_screen_size(&sw, &sh);
    measure(root, &mw, &mh);
    /* in the middle of the screen, as requesters and Prefs on 3.2 */
    return aw_window_open_at(title, root, flags, (sw - mw - 2 * PAD) / 2, (sh - mh - 2 * PAD) / 2);
}

struct AWindow *aw_window_win(AWWindow *w) { return w->win; }

static void destroy(AWidget *w)
{
    for (int i = 0; i < w->nkids; i++)
        destroy(w->kids[i]);
    void (*f)(AWidget *) = METHOD(w, destroy);
    if (f)
        f(w);
    struct AWConn *c = w->conns;
    while (c)
    {
        struct AWConn *n = c->next;
        free(c);
        c = n;
    }
    free(w->kids);
    free(w->label);
    free(w);
}

void aw_window_close(AWWindow *w)
{
    if (!w)
        return;
    aeth_close_window(w->win);
    destroy(w->root);
    free(w);
}

static int pop(AWWindow *w, AWEvent *ev)
{
    if (!w->np)
        return 0;
    *ev = w->pending[0];
    memmove(&w->pending[0], &w->pending[1], (size_t)(--w->np) * sizeof(AWEvent));
    return 1;
}

int aw_window_handle(AWWindow *win, const struct AIntuiMessage *m, AWEvent *ev)
{
    memset(ev, 0, sizeof(*ev));
    if (pop(win, ev))
        return 1;
    if (!m || m->IDCMPWindow != win->win)
        return 0;
    AWInput in = { .x = m->MouseX, .y = m->MouseY, .qual = m->Qualifier, .secs = m->Seconds, .micros = m->Micros };
    switch (m->Class)
    {
    case IDCMP_CLOSEWINDOW:
        ev->kind = AWV_CLOSE;
        return 1;
    case IDCMP_MENUPICK:
        ev->kind = AWV_MENU;
        ev->menu = m->Code;
        ev->menu_flags = m->MenuFlags;
        return 1;
    case IDCMP_NEWSIZE:
        layout_window(win);
        aw_window_redraw(win);
        return 0;
    case IDCMP_MOUSEBUTTONS:
        win->mx = m->MouseX;
        win->my = m->MouseY;
        if (m->Code == SELECTDOWN)
        {
            AWidget *t = widget_at(win->root, m->MouseX, m->MouseY);
            if (win->focus && win->focus != t)
                aw_focus(NULL), win->focus = NULL;
            if (!t)
                break;
            win->grab = t;
            in.type = AWE_DOWN;
            METHOD(t, input)(t, &in);
        }
        else if (m->Code == SELECTUP && win->grab)
        {
            AWidget *t = win->grab;
            win->grab = NULL;
            in.type = AWE_UP;
            METHOD(t, input)(t, &in);
        }
        break;
    case IDCMP_MOUSEMOVE:
        win->mx = m->MouseX;
        win->my = m->MouseY;
        if (win->grab)
        {
            in.type = AWE_MOVE;
            METHOD(win->grab, input)(win->grab, &in);
        }
        break;
    case IDCMP_RAWKEY:
        if (m->Code == NM_WHEEL_UP || m->Code == NM_WHEEL_DOWN)
        {
            AWidget *t = widget_at(win->root, win->mx, win->my);
            if (t)
            {
                in.type = AWE_WHEEL;
                in.code = m->Code == NM_WHEEL_UP ? (uint32_t)-1 : 1;
                METHOD(t, input)(t, &in);
            }
            break;
        }
        if (win->focus && !(m->Code & IEQUALIFIER_RELEASE))
        {
            in.type = AWE_KEY;
            in.code = m->Code;
            if (METHOD(win->focus, input)(win->focus, &in))
                break;
        }
        break;
    case IDCMP_VANILLAKEY:
        if (m->Text[0] == '\t' && !(win->focus && win->focus->focusable == 2 &&
                                     !(m->Qualifier & (IEQUALIFIER_LALT | IEQUALIFIER_RALT))))
        {
            /* Tab / Shift+Tab: the next text field */
            AWidget *f[64];
            int n = 0, k = -1;
            focusables(win->root, f, &n, 64);
            for (int i = 0; i < n; i++)
                if (f[i] == win->focus)
                    k = i;
            if (n)
            {
                int back = (m->Qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
                AWidget *nx = f[((k + (back ? -1 : 1)) % n + n) % n];
                if (win->focus)
                {
                    /* leaving a field reports it, as Return does */
                    AWidget *old = win->focus;
                    aw_focus(nx);
                    if (old->cls == &string_class && !((String *)old)->numeric)
                        aw_changed(old, 0);
                }
                else
                    aw_focus(nx);
            }
            break;
        }
        if (win->focus)
        {
            in.type = AWE_TEXT;
            memcpy(in.text, m->Text, sizeof(in.text));
            if (METHOD(win->focus, input)(win->focus, &in))
                break;
        }
        ev->kind = AWV_KEY;
        ev->msg = m;
        return 1;
    }
    return pop(win, ev);
}

int aw_window_wait(AWWindow *win, AWEvent *ev)
{
    for (;;)
    {
        if (pop(win, ev))
            return 1;
        struct AIntuiMessage *m = aeth_wait_imsg();
        if (!m)
            return 0;
        if (aw_window_handle(win, m, ev))
            return 1;
    }
}

int aw_window_wait_timeout(AWWindow *win, AWEvent *ev, int ms)
{
    for (;;)
    {
        if (pop(win, ev))
            return 1;
        struct AIntuiMessage *m = aeth_get_imsg();
        if (m)
        {
            if (aw_window_handle(win, m, ev))
                return 1;
            continue;
        }
        struct pollfd pf = { aeth_intuition_fd(), POLLIN, 0 };
        int r = poll(&pf, 1, ms);
        if (r == 0)
            return -1;
        if (r < 0 || (pf.revents & (POLLHUP | POLLERR)))
            return 0;
    }
}

void aw_set_secret(AWidget *w, int on)
{
    if (w->cls == &string_class)
    {
        ((String *)w)->secret = on;
        aw_redraw(w);
    }
}

int aw_has_focus(AWidget *w)
{
    return w && w->win && w->win->focus == w;
}
