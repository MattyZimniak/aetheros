/*
 * AetherOS libaether — more ReAction classes of AmigaOS 3.2 (see include/aether/reaction.h):
 * texteditor.gadget, virtual.gadget, popupmenu.class, requester.class, sketchboard.gadget.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/reaction.h>
#include <aether/gadtools.h>

#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SB 16

static int text_w(const char *s, int n) { return aeth_text_length(aw_font(), s ? s : "", n); }

static void fill(struct ARastPort *rp, int x0, int y0, int x1, int y1, uint32_t c)
{
    if (x1 < x0 || y1 < y0)
        return;
    rp->apen = c;
    aeth_rect_fill(rp, x0, y0, x1, y1);
}

static void arrow(struct ARastPort *rp, int cx, int cy, int up, uint32_t c)
{
    rp->apen = c;
    for (int k = 0; k < 4; k++)
    {
        int y = up ? cy - 2 + k : cy + 1 - k;
        aeth_move(rp, cx - k, y);
        aeth_draw(rp, cx + k, y);
    }
}

static void kid_measure(AWidget *k, int *mw, int *mh)
{
    const AWClass *c = k->cls;
    while (c && !c->measure) c = c->super;
    *mw = *mh = 0;
    if (c) c->measure(k, mw, mh);
    if (*mw < k->minw) *mw = k->minw;
    if (*mh < k->minh) *mh = k->minh;
}

static void kid_arrange(AWidget *k)
{
    const AWClass *c = k->cls;
    while (c && !c->arrange) c = c->super;
    if (c) c->arrange(k);
}

static int u_next(const char *s, int i) { if (!s[i]) return i; i++; while (s[i] && ((unsigned char)s[i] & 0xC0) == 0x80) i++; return i; }
static int u_prev(const char *s, int i) { if (i <= 0) return 0; i--; while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80) i--; return i; }

/* ------------------------------------------------------------------ texteditor.gadget */

typedef struct
{
    AWidget base;
    char  **ln;
    int     n, cap, rows;
    int     cl, cc;             /* the cursor: line, byte in it */
    int     al, ac;             /* the other end of the selection (al < 0: none) */
    int     top, left;          /* the first line shown; pixels scrolled to the right */
    int     ro, focused, drag, sbdrag, sboff, wantx;
    char   *all;
} TE;

static int te_rh(void) { return aw_font()->height + 1; }
static int te_rows(TE *t) { int r = (t->base.h - 4) / te_rh(); return r > 0 ? r : 1; }
static int te_tw(TE *t) { return t->base.w - SB - 8; }

static void te_insert_line(TE *t, int at, const char *s, size_t len)
{
    if (t->n == t->cap)
    {
        t->cap = t->cap ? t->cap * 2 : 64;
        t->ln = realloc(t->ln, (size_t)t->cap * sizeof(char *));
    }
    memmove(&t->ln[at + 1], &t->ln[at], (size_t)(t->n - at) * sizeof(char *));
    t->ln[at] = strndup(s, len);
    t->n++;
}

static void te_load(TE *t, const char *text)
{
    for (int i = 0; i < t->n; i++)
        free(t->ln[i]);
    t->n = 0;
    const char *p = text ? text : "";
    for (;;)
    {
        const char *e = strchr(p, '\n');
        te_insert_line(t, t->n, p, e ? (size_t)(e - p) : strlen(p));
        if (!e)
            break;
        p = e + 1;
    }
    t->cl = t->cc = t->top = t->left = 0;
    t->al = -1;
}

/* selection from (l0,c0) to (l1,c1), in order; 0 when none */
static int te_sel(TE *t, int *l0, int *c0, int *l1, int *c1)
{
    if (t->al < 0 || (t->al == t->cl && t->ac == t->cc))
        return 0;
    if (t->al < t->cl || (t->al == t->cl && t->ac < t->cc))
        *l0 = t->al, *c0 = t->ac, *l1 = t->cl, *c1 = t->cc;
    else
        *l0 = t->cl, *c0 = t->cc, *l1 = t->al, *c1 = t->ac;
    return 1;
}

static char *te_range(TE *t, int l0, int c0, int l1, int c1)
{
    size_t len = 0;
    for (int l = l0; l <= l1; l++)
        len += strlen(t->ln[l]) + 1;
    char *o = malloc(len + 1), *q = o;
    for (int l = l0; l <= l1; l++)
    {
        int a = l == l0 ? c0 : 0, b = l == l1 ? c1 : (int)strlen(t->ln[l]);
        memcpy(q, t->ln[l] + a, (size_t)(b - a));
        q += b - a;
        if (l < l1)
            *q++ = '\n';
    }
    *q = 0;
    return o;
}

static void te_delete_sel(TE *t)
{
    int l0, c0, l1, c1;
    if (!te_sel(t, &l0, &c0, &l1, &c1))
    {
        t->al = -1;
        return;
    }
    char *tail = strdup(t->ln[l1] + c1);
    t->ln[l0][c0] = 0;
    t->ln[l0] = realloc(t->ln[l0], (size_t)c0 + strlen(tail) + 1);
    strcat(t->ln[l0], tail);
    free(tail);
    for (int l = l0 + 1; l <= l1; l++)
        free(t->ln[l]);
    memmove(&t->ln[l0 + 1], &t->ln[l1 + 1], (size_t)(t->n - l1 - 1) * sizeof(char *));
    t->n -= l1 - l0;
    t->cl = l0;
    t->cc = c0;
    t->al = -1;
}

static void te_insert(TE *t, const char *s)
{
    te_delete_sel(t);
    for (const char *p = s;;)
    {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        char *cur = t->ln[t->cl];
        size_t cl = strlen(cur);
        if (e)
        {
            /* split the line */
            te_insert_line(t, t->cl + 1, cur + t->cc, cl - (size_t)t->cc);
            cur = t->ln[t->cl];
            cur[t->cc] = 0;
            cur = realloc(cur, (size_t)t->cc + len + 1);
            memcpy(cur + t->cc, p, len);
            cur[t->cc + len] = 0;
            t->ln[t->cl] = cur;
            t->cl++;
            t->cc = 0;
            p = e + 1;
        }
        else
        {
            cur = realloc(cur, cl + len + 1);
            memmove(cur + t->cc + len, cur + t->cc, cl - (size_t)t->cc + 1);
            memcpy(cur + t->cc, p, len);
            t->ln[t->cl] = cur;
            t->cc += (int)len;
            break;
        }
    }
}

static void te_show_cursor(TE *t)
{
    int rows = te_rows(t);
    if (t->cl < t->top) t->top = t->cl;
    if (t->cl >= t->top + rows) t->top = t->cl - rows + 1;
    int x = text_w(t->ln[t->cl], t->cc), tw = te_tw(t);
    if (x - t->left > tw - 8) t->left = x - tw + 24;
    if (x - t->left < 0) t->left = x > 24 ? x - 24 : 0;
    if (t->left < 0) t->left = 0;
}

static int te_col_at(TE *t, int line, int px)
{
    const char *s = t->ln[line];
    int i = 0;
    while (s[i])
    {
        int n = u_next(s, i), mid = (text_w(s, i) + text_w(s, n)) / 2;
        if (px < mid)
            break;
        i = n;
    }
    return i;
}

static void te_knob(TE *t, int *ky, int *kh)
{
    AWidget *w = &t->base;
    int rows = te_rows(t), area = w->h - 4 - 2 * SB, n = t->n > rows ? t->n : rows;
    *kh = area * rows / (n ? n : 1);
    if (*kh < 10) *kh = 10;
    if (*kh > area) *kh = area;
    int maxtop = t->n - rows;
    *ky = w->y + 2 + (maxtop > 0 ? (area - *kh) * t->top / maxtop : 0);
}

static void te_measure(AWidget *w, int *mw, int *mh)
{
    *mw = 240;
    *mh = ((TE *)w)->rows * te_rh() + 4;
}

static void te_draw(AWidget *w, struct ARastPort *rp)
{
    TE *t = (TE *)w;
    struct AFont *f = aw_font();
    int tw = w->w - SB, rh = te_rh(), rows = te_rows(t);
    fill(rp, w->x, w->y, w->x + tw - 1, w->y + w->h - 1, PEN_RECESS);
    aeth_bevel(rp, w->x, w->y, tw, w->h, 1);
    int c0 = rp->cx0, c1 = rp->cy0, c2 = rp->cx1, c3 = rp->cy1;
    if (rp->cx0 < w->x + 2) rp->cx0 = w->x + 2;
    if (rp->cy0 < w->y + 2) rp->cy0 = w->y + 2;
    if (rp->cx1 > w->x + tw - 2) rp->cx1 = w->x + tw - 2;
    if (rp->cy1 > w->y + w->h - 2) rp->cy1 = w->y + w->h - 2;
    int l0 = 0, sc0 = 0, l1 = -1, sc1 = 0;
    int has = te_sel(t, &l0, &sc0, &l1, &sc1);
    int x0 = w->x + 4 - t->left;
    uint32_t tc = w->disabled ? PEN_GHOST : PEN_TEXT;
    for (int r = 0; r < rows && t->top + r < t->n; r++)
    {
        int l = t->top + r, y = w->y + 2 + r * rh;
        const char *s = t->ln[l];
        if (has && l >= l0 && l <= l1)
        {
            int a = l == l0 ? text_w(s, sc0) : 0, b = l == l1 ? text_w(s, sc1) : text_w(s, -1) + 6;
            fill(rp, x0 + a, y, x0 + b - 1, y + rh - 1, PEN_LIGHT);
        }
        rp->apen = tc;
        aeth_move(rp, x0, y + f->baseline);
        aeth_text(rp, s, -1);
        if (l == t->cl && t->focused && !t->ro)
        {
            /* the block cursor of 3.2's editors, in the safelight colour */
            int cx = x0 + text_w(s, t->cc), n = u_next(s, t->cc);
            int cw = n > t->cc ? text_w(s + t->cc, n - t->cc) : text_w(" ", 1);
            fill(rp, cx, y, cx + cw - 1, y + rh - 1, PEN_FILL);
            if (n > t->cc)
            {
                rp->apen = PEN_FILLTEXT;
                aeth_move(rp, cx, y + f->baseline);
                aeth_text(rp, s + t->cc, n - t->cc);
            }
        }
    }
    rp->cx0 = c0; rp->cy0 = c1; rp->cx1 = c2; rp->cy1 = c3;
    /* the scroller */
    int sx = w->x + tw, ay1 = w->y + w->h - 2 * SB;
    fill(rp, sx, w->y, sx + SB - 1, ay1 - 1, PEN_RECESS);
    aeth_bevel(rp, sx, w->y, SB, ay1 - w->y, 1);
    int ky, kh;
    te_knob(t, &ky, &kh);
    fill(rp, sx + 2, ky, sx + SB - 3, ky + kh - 1, t->sbdrag ? PEN_FILL : PEN_BUTTON);
    aeth_bevel(rp, sx + 2, ky, SB - 4, kh, 0);
    for (int a = 0; a < 2; a++)
    {
        int ay = ay1 + a * SB;
        fill(rp, sx, ay, sx + SB - 1, ay + SB - 1, PEN_BUTTON);
        aeth_bevel(rp, sx, ay, SB, SB, 0);
        arrow(rp, sx + SB / 2, ay + SB / 2, !a, w->disabled ? PEN_GHOST : PEN_TEXT);
    }
}

static void te_edited(TE *t)
{
    te_show_cursor(t);
    aw_redraw(&t->base);
    aw_changed(&t->base, t->n);
}

static void te_move(TE *t, int shift, int l, int c)
{
    if (shift && t->al < 0)
        t->al = t->cl, t->ac = t->cc;
    else if (!shift)
        t->al = -1;
    t->cl = l < 0 ? 0 : l >= t->n ? t->n - 1 : l;
    int len = (int)strlen(t->ln[t->cl]);
    t->cc = c < 0 ? 0 : c > len ? len : c;
    te_show_cursor(t);
    aw_redraw(&t->base);
}

static int te_input(AWidget *w, const AWInput *in)
{
    TE *t = (TE *)w;
    int tw = w->w - SB, rh = te_rh();
    int shift = (in->qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
    int amiga = (in->qual & (IEQUALIFIER_LCOMMAND | IEQUALIFIER_RCOMMAND)) != 0;
    switch (in->type)
    {
    case AWE_WHEEL:
        t->top += (int)in->code * 3;
        if (t->top > t->n - te_rows(t)) t->top = t->n - te_rows(t);
        if (t->top < 0) t->top = 0;
        aw_redraw(w);
        return 1;
    case AWE_DOWN:
        if (in->x >= w->x + tw)
        {
            int ay1 = w->y + w->h - 2 * SB, ky, kh, rows = te_rows(t);
            te_knob(t, &ky, &kh);
            if (in->y >= ay1)
                t->top += in->y < ay1 + SB ? -1 : 1;
            else if (in->y >= ky && in->y < ky + kh)
                t->sbdrag = 1, t->sboff = in->y - ky;
            else
                t->top += in->y < ky ? -rows : rows;
            if (t->top > t->n - rows) t->top = t->n - rows;
            if (t->top < 0) t->top = 0;
            aw_redraw(w);
            return 1;
        }
        aw_focus(w);
        {
            int l = t->top + (in->y - w->y - 2) / rh;
            if (l >= t->n) l = t->n - 1;
            if (l < 0) l = 0;
            te_move(t, shift, l, te_col_at(t, l, in->x - (w->x + 4) + t->left));
            if (!shift)
                t->al = t->cl, t->ac = t->cc;
            t->drag = 1;
        }
        return 1;
    case AWE_MOVE:
        if (t->sbdrag)
        {
            int area = w->h - 4 - 2 * SB, ky, kh, rows = te_rows(t);
            te_knob(t, &ky, &kh);
            int maxtop = t->n - rows, pos = in->y - t->sboff - (w->y + 2);
            if (maxtop > 0 && area > kh)
            {
                t->top = (pos * maxtop + (area - kh) / 2) / (area - kh);
                if (t->top > maxtop) t->top = maxtop;
                if (t->top < 0) t->top = 0;
                aw_redraw(w);
            }
        }
        else if (t->drag)
        {
            int l = t->top + (in->y - w->y - 2) / rh;
            if (in->y < w->y + 2) l = t->top - 1;
            if (l >= t->n) l = t->n - 1;
            if (l < 0) l = 0;
            t->cl = l;
            t->cc = te_col_at(t, l, in->x - (w->x + 4) + t->left);
            te_show_cursor(t);
            aw_redraw(w);
        }
        return 1;
    case AWE_UP:
        t->drag = t->sbdrag = 0;
        aw_redraw(w);
        return 1;
    case AWE_KEY:
    {
        int rows = te_rows(t), len = (int)strlen(t->ln[t->cl]);
        int xpix = text_w(t->ln[t->cl], t->cc);
        switch (in->code)
        {
        case KEY_LEFT:
            if (t->cc > 0) te_move(t, shift, t->cl, amiga ? 0 : u_prev(t->ln[t->cl], t->cc));
            else if (t->cl > 0) te_move(t, shift, t->cl - 1, (int)strlen(t->ln[t->cl - 1]));
            break;
        case KEY_RIGHT:
            if (t->cc < len) te_move(t, shift, t->cl, amiga ? len : u_next(t->ln[t->cl], t->cc));
            else if (t->cl < t->n - 1) te_move(t, shift, t->cl + 1, 0);
            break;
        case KEY_UP:
            if (!t->wantx) t->wantx = xpix + 1;
            te_move(t, shift, amiga ? 0 : t->cl - 1, 0);
            t->cc = te_col_at(t, t->cl, t->wantx - 1);
            aw_redraw(w);
            return 1;
        case KEY_DOWN:
            if (!t->wantx) t->wantx = xpix + 1;
            te_move(t, shift, amiga ? t->n - 1 : t->cl + 1, 0);
            t->cc = te_col_at(t, t->cl, t->wantx - 1);
            aw_redraw(w);
            return 1;
        case KEY_PAGEUP: te_move(t, shift, t->cl - rows, t->cc); break;
        case KEY_PAGEDOWN: te_move(t, shift, t->cl + rows, t->cc); break;
        case KEY_HOME: te_move(t, shift, t->cl, 0); break;
        case KEY_END: te_move(t, shift, t->cl, len); break;
        default: return 0;
        }
        t->wantx = 0;
        return 1;
    }
    case AWE_TEXT:
    {
        unsigned char c = (unsigned char)in->text[0];
        t->wantx = 0;
        if (amiga)
        {
            int l0, c0, l1, c1;
            switch (c | 0x20)
            {
            case 'a':
                t->al = 0; t->ac = 0;
                t->cl = t->n - 1; t->cc = (int)strlen(t->ln[t->cl]);
                aw_redraw(w);
                return 1;
            case 'c':
            case 'x':
                if (te_sel(t, &l0, &c0, &l1, &c1))
                {
                    char *s = te_range(t, l0, c0, l1, c1);
                    aeth_clip_set(s, strlen(s));
                    free(s);
                    if ((c | 0x20) == 'x' && !t->ro)
                    {
                        te_delete_sel(t);
                        te_edited(t);
                    }
                }
                return 1;
            case 'v':
                if (!t->ro)
                {
                    size_t len;
                    char *s = aeth_clip_get(&len);
                    if (s)
                    {
                        /* the clipboard's line ends as \n */
                        char *o = s;
                        for (char *p = s; *p; p++)
                            if (*p != '\r')
                                *o++ = *p;
                        *o = 0;
                        te_insert(t, s);
                        free(s);
                        te_edited(t);
                    }
                }
                return 1;
            }
            return 0;
        }
        if (t->ro)
            return c >= 0x20 || c == '\r' || c == '\b' || c == 0x7f || c == '\t';
        if (c == '\r' || c == '\n')
            te_insert(t, "\n");
        else if (c == '\t')
            te_insert(t, "    ");
        else if (c == '\b')
        {
            int l0, c0, l1, c1;
            if (te_sel(t, &l0, &c0, &l1, &c1))
                te_delete_sel(t);
            else if (t->cc > 0)
            {
                t->al = t->cl; t->ac = u_prev(t->ln[t->cl], t->cc);
                te_delete_sel(t);
            }
            else if (t->cl > 0)
            {
                t->al = t->cl - 1; t->ac = (int)strlen(t->ln[t->cl - 1]);
                te_delete_sel(t);
            }
        }
        else if (c == 0x7f)
        {
            int l0, c0, l1, c1;
            if (te_sel(t, &l0, &c0, &l1, &c1))
                te_delete_sel(t);
            else if (t->ln[t->cl][t->cc])
            {
                t->al = t->cl; t->ac = u_next(t->ln[t->cl], t->cc);
                te_delete_sel(t);
            }
            else if (t->cl < t->n - 1)
            {
                t->al = t->cl + 1; t->ac = 0;
                te_delete_sel(t);
            }
        }
        else if (c >= 0x20)
            te_insert(t, in->text);
        else
            return 0;
        te_edited(t);
        return 1;
    }
    }
    return 0;
}

static void te_focus(AWidget *w, int on)
{
    ((TE *)w)->focused = on;
    aw_redraw(w);
}

static void te_set_text(AWidget *w, const char *text) { te_load((TE *)w, text); }

static const char *te_get_text(AWidget *w)
{
    TE *t = (TE *)w;
    free(t->all);
    t->all = te_range(t, 0, 0, t->n - 1, (int)strlen(t->ln[t->n - 1]));
    return t->all;
}

static long te_get(AWidget *w) { return ((TE *)w)->n; }

static void te_destroy(AWidget *w)
{
    TE *t = (TE *)w;
    for (int i = 0; i < t->n; i++)
        free(t->ln[i]);
    free(t->ln);
    free(t->all);
}

static const AWClass te_class = { "texteditor", NULL, sizeof(TE), te_measure, NULL, te_draw, te_input,
                                  NULL, te_get, te_focus, te_destroy, te_set_text, te_get_text };

AWidget *aw_texteditor(const char *text, int rows)
{
    TE *t = (TE *)aw_new(&te_class);
    t->rows = rows > 0 ? rows : 8;
    te_load(t, text);
    t->base.focusable = 2;
    t->base.hstretch = t->base.vstretch = 1;
    return &t->base;
}

void aw_te_readonly(AWidget *w, int on) { ((TE *)w)->ro = on; aw_redraw(w); }

void aw_te_cursor(AWidget *w, int *line, int *column)
{
    TE *t = (TE *)w;
    if (line) *line = t->cl;
    if (column)
    {
        int n = 0;
        for (int i = 0; i < t->cc; i = u_next(t->ln[t->cl], i))
            n++;
        *column = n;
    }
}

/* ------------------------------------------------------------------ virtual.gadget */

typedef struct { AWidget base; int vw, vh, sx, sy, cw, ch, aw, ah; } Virtual;

static void virt_measure(AWidget *w, int *mw, int *mh)
{
    Virtual *v = (Virtual *)w;
    *mw = v->vw;
    *mh = v->vh;
}

static void virt_arrange(AWidget *w)
{
    Virtual *v = (Virtual *)w;
    AWidget *c = w->kids[0], *vs = w->kids[1], *hs = w->kids[2];
    kid_measure(c, &v->cw, &v->ch);
    int needv = v->ch > w->h, needh = v->cw > w->w - (needv ? SB : 0);
    if (needh && !needv) needv = v->ch > w->h - SB;
    v->aw = w->w - (needv ? SB : 0);
    v->ah = w->h - (needh ? SB : 0);
    if (v->sx > v->cw - v->aw) v->sx = v->cw - v->aw;
    if (v->sy > v->ch - v->ah) v->sy = v->ch - v->ah;
    if (v->sx < 0) v->sx = 0;
    if (v->sy < 0) v->sy = 0;
    c->x = w->x - v->sx;
    c->y = w->y - v->sy;
    c->w = v->cw > v->aw ? v->cw : v->aw;
    c->h = v->ch > v->ah ? v->ch : v->ah;
    kid_arrange(c);
    vs->hidden = !needv;
    hs->hidden = !needh;
    vs->x = w->x + v->aw; vs->y = w->y; vs->w = SB; vs->h = v->ah;
    hs->x = w->x; hs->y = w->y + v->ah; hs->w = v->aw; hs->h = SB;
    aw_scroller_set(vs, v->ch, v->ah, v->sy);
    aw_scroller_set(hs, v->cw, v->aw, v->sx);
}

static void virt_draw(AWidget *w, struct ARastPort *rp)
{
    Virtual *v = (Virtual *)w;
    fill(rp, w->x, w->y, w->x + w->w - 1, w->y + w->h - 1, PEN_BACKGROUND);
    (void)v;
}

static int virt_clip(AWidget *w, int kid, int *x0, int *y0, int *x1, int *y1)
{
    Virtual *v = (Virtual *)w;
    if (kid != 0)
        return 0;
    *x0 = w->x; *y0 = w->y; *x1 = w->x + v->aw; *y1 = w->y + v->ah;
    return 1;
}

static void virt_scrolled(AWidget *src, long value, void *user)
{
    Virtual *v = user;
    if (src == v->base.kids[1]) v->sy = (int)value;
    else                        v->sx = (int)value;
    virt_arrange(&v->base);
    aw_redraw(&v->base);
}

static const AWClass virt_class = { "virtual", NULL, sizeof(Virtual), virt_measure, virt_arrange, virt_draw,
                                    NULL, NULL, NULL, NULL, NULL, NULL, NULL, virt_clip };

AWidget *aw_virtual(AWidget *child, int width, int height)
{
    Virtual *v = (Virtual *)aw_new(&virt_class);
    v->vw = width > 0 ? width : 200;
    v->vh = height > 0 ? height : 150;
    AWidget *vs = aw_scroller(0, 1, 1, 0), *hs = aw_scroller(1, 1, 1, 0);
    aw_add(&v->base, child);
    aw_add(&v->base, vs);
    aw_add(&v->base, hs);
    aw_connect(vs, virt_scrolled, v);
    aw_connect(hs, virt_scrolled, v);
    v->base.hstretch = v->base.vstretch = 1;
    return &v->base;
}

/* ------------------------------------------------------------------ popupmenu.class */

int aw_popup_menu_min(AWWindow *aw, int x, int y, int minw, const char **items, int n);

int aw_popup_menu(AWWindow *aw, int x, int y, const char **items, int n)
{
    return aw_popup_menu_min(aw, x, y, 0, items, n);
}

/* the same, at least minw wide (a chooser's list is as wide as the chooser) */
int aw_popup_menu_min(AWWindow *aw, int x, int y, int minw, const char **items, int n)
{
    struct AWindow *parent = aw_window_win(aw);
    if (!parent || n <= 0)
        return -1;
    struct AFont *f = aw_font();
    int rh = f->height + 4, pw = minw > 60 ? minw : 60;
    for (int i = 0; i < n; i++)
        if (text_w(items[i], -1) + 28 > pw)
            pw = text_w(items[i], -1) + 28;
    int ph = n * rh + 4;
    struct AWindow *pop = aeth_open_popup(parent, x, y, pw, ph, IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_RAWKEY);
    if (!pop)
        return -1;
    int hot = -1, drawn = -2, sticky = 0, moved = 0, res = -1;
    for (;;)
    {
        if (hot != drawn)
        {
            struct ARastPort *rp = &pop->rp;
            rp->font = f;
            aeth_set_clip(rp, 0, 0, pw, ph);
            fill(rp, 0, 0, pw - 1, ph - 1, PEN_BACKGROUND);
            aeth_bevel(rp, 0, 0, pw, ph, 0);
            for (int i = 0; i < n; i++)
            {
                int iy = 2 + i * rh;
                if (i == hot)
                    fill(rp, 2, iy, pw - 3, iy + rh - 1, PEN_FILL);
                rp->apen = i == hot ? PEN_FILLTEXT : PEN_TEXT;
                aeth_move(rp, 12, iy + (rh - f->height) / 2 + f->baseline);
                aeth_text(rp, items[i], -1);
            }
            aeth_refresh_window(pop, 0, 0, 0, 0);
            drawn = hot;
        }
        struct AIntuiMessage *m = aeth_wait_imsg();
        if (!m)
            break;
        int mx, my;
        if (m->IDCMPWindow == pop)
            mx = m->MouseX, my = m->MouseY;
        else if (m->IDCMPWindow == parent)
            mx = m->MouseX - x, my = m->MouseY - y;
        else
            continue;
        int in = mx >= 0 && my >= 2 && mx < pw && my < ph - 2;
        int item = in ? (my - 2) / rh : -1;
        if (item >= n) item = -1;
        if (m->Class == IDCMP_RAWKEY && m->Code == KEY_ESC)
            break;
        if (m->Class == IDCMP_MOUSEMOVE)
        {
            if (item != hot)
                moved = 1;
            hot = item;
        }
        else if (m->Class == IDCMP_MOUSEBUTTONS)
        {
            hot = item;
            if (m->Code == SELECTUP)
            {
                if (item >= 0 && (moved || sticky))
                {
                    res = item;
                    break;
                }
                if (sticky || moved)
                    break;          /* let go outside the list */
                sticky = 1;         /* a click: the list stays until the next one */
            }
            else if (m->Code == SELECTDOWN && sticky && item < 0)
                break;
            else if (m->Code == SELECTDOWN)
                moved = 1;
        }
    }
    aeth_close_window(pop);
    return res;
}

/* ------------------------------------------------------------------ requester.class */

int aw_request(const char *title, const char *body, const char *buttons)
{
    return ag_easy_request(title, body, buttons);
}

enum { RQ_OK = 1, RQ_CANCEL, RQ_FIELD };

static AWWindow *field_window(const char *title, const char *body, AWidget *field)
{
    AWidget *root = aw_vgroup(0, aw_label(body ? body : ""), aw_id(field, RQ_FIELD),
        aw_hgroup(AW_EQUAL, aw_button("OK", RQ_OK), aw_space(), aw_button("Anuluj", RQ_CANCEL), NULL), NULL);
    AWWindow *w = aw_window_open(title && title[0] ? title : "Podaj", root, AW_CLOSE);
    if (w)
        aw_focus(field);
    return w;
}

static int field_wait(AWWindow *w)
{
    AWEvent ev;
    while (aw_window_wait(w, &ev))
    {
        if (ev.kind == AWV_CLOSE)
            return 0;
        if (ev.kind != AWV_CHANGED)
            continue;
        if (ev.id == RQ_OK)
            return 1;
        if (ev.id == RQ_CANCEL)
            return 0;
    }
    return 0;
}

char *aw_request_string(const char *title, const char *body, const char *initial, int maxchars)
{
    AWidget *f = aw_string(initial ? initial : "", maxchars > 0 ? maxchars : 255);
    aw_min_size(f, 260, 0);
    AWWindow *w = field_window(title, body, f);
    if (!w)
        return NULL;
    int ok = 0;
    AWEvent ev;
    while (aw_window_wait(w, &ev))
    {
        if (ev.kind == AWV_CLOSE)
            break;
        if (ev.kind != AWV_CHANGED)
            continue;
        if (ev.id == RQ_OK || (ev.id == RQ_FIELD && ev.value == 1)) { ok = 1; break; }
        if (ev.id == RQ_CANCEL)
            break;
    }
    char *r = ok ? strdup(aw_get_text(f)) : NULL;
    aw_window_close(w);
    return r;
}

int aw_request_integer(const char *title, const char *body, long min, long max, long initial, long *out)
{
    AWidget *f = aw_integer(min, max, initial);
    AWWindow *w = field_window(title, body, f);
    if (!w)
        return 0;
    int ok = field_wait(w);
    if (ok && out)
    {
        long v = strtol(aw_get_text(f), NULL, 10);
        *out = v < min ? min : v > max ? max : v;
    }
    aw_window_close(w);
    return ok;
}

/* ------------------------------------------------------------------ sketchboard.gadget */

typedef struct { AWidget base; uint32_t *px, paper, colour; int pw, ph, tool, size, drag, ax, ay, lx, ly, mx, my; } Sketch;

static void sk_dot(Sketch *s, int x, int y, uint32_t c)
{
    int r = s->size / 2;
    for (int j = y - r; j <= y - r + s->size - 1; j++)
        for (int i = x - r; i <= x - r + s->size - 1; i++)
            if (i >= 0 && j >= 0 && i < s->pw && j < s->ph)
                s->px[(size_t)j * s->pw + i] = 0xFF000000u | c;
}

static void sk_line(Sketch *s, int x0, int y0, int x1, int y1, uint32_t c)
{
    int dx = abs(x1 - x0), dy = -abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy;
    for (;;)
    {
        sk_dot(s, x0, y0, c);
        if (x0 == x1 && y0 == y1)
            break;
        int e2 = 2 * e;
        if (e2 >= dy) { e += dy; x0 += sx; }
        if (e2 <= dx) { e += dx; y0 += sy; }
    }
}

static void sk_rect(Sketch *s, int x0, int y0, int x1, int y1, uint32_t c, int filled)
{
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    if (filled)
    {
        for (int j = y0 < 0 ? 0 : y0; j <= y1 && j < s->ph; j++)
            for (int i = x0 < 0 ? 0 : x0; i <= x1 && i < s->pw; i++)
                s->px[(size_t)j * s->pw + i] = 0xFF000000u | c;
        return;
    }
    sk_line(s, x0, y0, x1, y0, c);
    sk_line(s, x1, y0, x1, y1, c);
    sk_line(s, x1, y1, x0, y1, c);
    sk_line(s, x0, y1, x0, y0, c);
}

static void sk_measure(AWidget *w, int *mw, int *mh) { Sketch *s = (Sketch *)w; *mw = s->pw + 4; *mh = s->ph + 4; }

static void sk_draw(AWidget *w, struct ARastPort *rp)
{
    Sketch *s = (Sketch *)w;
    fill(rp, w->x, w->y, w->x + w->w - 1, w->y + w->h - 1, PEN_BACKGROUND);
    aeth_bevel(rp, w->x, w->y, s->pw + 4, s->ph + 4, 1);
    aeth_blit(rp, w->x + 2, w->y + 2, s->px, s->pw, 0, 0, s->pw, s->ph);
    if (s->drag && (s->tool == AW_SKETCH_LINE || s->tool == AW_SKETCH_RECT || s->tool == AW_SKETCH_FILLRECT))
    {
        /* the shape being drawn, before it goes into the picture */
        int ox = w->x + 2, oy = w->y + 2, c0 = rp->cx0, c1 = rp->cy0, c2 = rp->cx1, c3 = rp->cy1;
        if (rp->cx0 < ox) rp->cx0 = ox;
        if (rp->cy0 < oy) rp->cy0 = oy;
        if (rp->cx1 > ox + s->pw) rp->cx1 = ox + s->pw;
        if (rp->cy1 > oy + s->ph) rp->cy1 = oy + s->ph;
        rp->apen = s->colour;
        if (s->tool == AW_SKETCH_LINE)
        {
            aeth_move(rp, ox + s->ax, oy + s->ay);
            aeth_draw(rp, ox + s->mx, oy + s->my);
        }
        else if (s->tool == AW_SKETCH_FILLRECT)
            aeth_rect_fill(rp, ox + (s->ax < s->mx ? s->ax : s->mx), oy + (s->ay < s->my ? s->ay : s->my),
                           ox + (s->ax > s->mx ? s->ax : s->mx), oy + (s->ay > s->my ? s->ay : s->my));
        else
        {
            aeth_move(rp, ox + s->ax, oy + s->ay);
            aeth_draw(rp, ox + s->mx, oy + s->ay);
            aeth_draw(rp, ox + s->mx, oy + s->my);
            aeth_draw(rp, ox + s->ax, oy + s->my);
            aeth_draw(rp, ox + s->ax, oy + s->ay);
        }
        rp->cx0 = c0; rp->cy0 = c1; rp->cx1 = c2; rp->cy1 = c3;
    }
}

static int sk_input(AWidget *w, const AWInput *in)
{
    Sketch *s = (Sketch *)w;
    int x = in->x - w->x - 2, y = in->y - w->y - 2;
    uint32_t c = s->tool == AW_SKETCH_ERASER ? s->paper : s->colour;
    if (in->type == AWE_DOWN)
    {
        s->drag = 1;
        s->ax = s->lx = s->mx = x;
        s->ay = s->ly = s->my = y;
        if (s->tool == AW_SKETCH_PEN || s->tool == AW_SKETCH_ERASER)
            sk_dot(s, x, y, c);
    }
    else if (in->type == AWE_MOVE && s->drag)
    {
        if (s->tool == AW_SKETCH_PEN || s->tool == AW_SKETCH_ERASER)
            sk_line(s, s->lx, s->ly, x, y, c);
        s->lx = s->mx = x;
        s->ly = s->my = y;
    }
    else if (in->type == AWE_UP && s->drag)
    {
        s->drag = 0;
        if (s->tool == AW_SKETCH_LINE) sk_line(s, s->ax, s->ay, x, y, c);
        if (s->tool == AW_SKETCH_RECT) sk_rect(s, s->ax, s->ay, x, y, c, 0);
        if (s->tool == AW_SKETCH_FILLRECT) sk_rect(s, s->ax, s->ay, x, y, c, 1);
        aw_redraw(w);
        aw_changed(w, 1);
        return 1;
    }
    else
        return 1;
    aw_redraw(w);
    return 1;
}

static void sk_destroy(AWidget *w) { free(((Sketch *)w)->px); }

static const AWClass sk_class = { "sketchboard", NULL, sizeof(Sketch), sk_measure, NULL, sk_draw, sk_input,
                                  NULL, NULL, NULL, sk_destroy };

AWidget *aw_sketchboard(int width, int height, uint32_t paper)
{
    Sketch *s = (Sketch *)aw_new(&sk_class);
    s->pw = width > 0 ? width : 200;
    s->ph = height > 0 ? height : 150;
    s->paper = paper & 0xFFFFFF;
    s->px = malloc((size_t)s->pw * s->ph * sizeof(uint32_t));
    s->colour = PEN_FILL;
    s->size = 2;
    aw_sketch_clear(&s->base);
    return &s->base;
}

void aw_sketch_tool(AWidget *w, int tool, uint32_t colour, int size)
{
    Sketch *s = (Sketch *)w;
    s->tool = tool;
    s->colour = colour & 0xFFFFFF;
    s->size = size > 0 ? size : 1;
}

void aw_sketch_clear(AWidget *w)
{
    Sketch *s = (Sketch *)w;
    for (size_t i = 0; i < (size_t)s->pw * s->ph; i++)
        s->px[i] = 0xFF000000u | s->paper;
    aw_redraw(w);
}

uint32_t *aw_sketch_pixels(AWidget *w, int *width, int *height)
{
    Sketch *s = (Sketch *)w;
    if (width) *width = s->pw;
    if (height) *height = s->ph;
    return s->px;
}
