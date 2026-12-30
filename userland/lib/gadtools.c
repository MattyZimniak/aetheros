/*
 * AetherOS libaether — gadtools (see include/aether/gadtools.h): the AmigaOS 3.x gadgets, drawn
 * with the Workbench pens: raised bevels for buttons, ridges for string gadgets, recessed boxes
 * for lists and sliders.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/gadtools.h>

#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GHOST     0x888888u
#define SCROLL_W  16

struct AGadList *ag_new(struct AWindow *win)
{
    struct AGadList *gl = calloc(1, sizeof(*gl));
    gl->win = win;
    gl->font = aeth_screen_font();
    if (!gl->font)
        gl->font = win->rp.font;
    return gl;
}

void ag_free(struct AGadList *gl)
{
    if (!gl)
        return;
    for (int i = 0; i < gl->n; i++)
    {
        free(gl->gads[i]->text);
        free(gl->gads[i]);
    }
    free(gl);
}

int ag_std_height(struct AGadList *gl)
{
    return gl->font->height + 6;
}

int ag_label_width(struct AGadList *gl, const char *label)
{
    return aeth_text_length(gl->font, label, -1);
}

static int row_h(struct AGadList *gl)
{
    return gl->font->height + 2;
}

struct AGadget *ag_add(struct AGadList *gl, int kind, int x, int y, int w, int h, const char *label, int id)
{
    if (gl->n >= 64)
        return NULL;
    struct AGadget *g = calloc(1, sizeof(*g));
    g->kind = kind;
    g->id = id;
    g->x = x;
    g->y = y;
    g->w = w;
    g->h = h ? h : ag_std_height(gl);
    if (kind == CHECKBOX_KIND && !w)
        g->w = g->h + 10;
    snprintf(g->label, sizeof(g->label), "%s", label ? label : "");
    g->max = 100;
    if (kind == STRING_KIND || kind == INTEGER_KIND || kind == TEXT_KIND)
    {
        g->maxchars = 1024;
        g->text = calloc(1, (size_t)g->maxchars + 1);
        if (kind == INTEGER_KIND)
        {
            g->min = -2147483647L;
            g->max = 2147483647L;
            strcpy(g->text, "0");
        }
    }
    gl->gads[gl->n++] = g;
    return g;
}

void ag_set_labels(struct AGadget *g, const char **labels, int n)
{
    g->labels = labels;
    g->nlabels = n;
    if (g->value >= n)
        g->value = n ? n - 1 : 0;
    if (g->top > n)
        g->top = 0;
}

void ag_set_text(struct AGadList *gl, struct AGadget *g, const char *text)
{
    if (!g->text)
        return;
    snprintf(g->text, (size_t)g->maxchars + 1, "%s", text ? text : "");
    g->cursor = (int)strlen(g->text);
    g->scroll = 0;
    if (g->kind == INTEGER_KIND)
        g->value = strtol(g->text, NULL, 10);
    ag_draw(gl, g);
}

const char *ag_text(struct AGadget *g)
{
    return g->text ? g->text : "";
}

void ag_set_value(struct AGadList *gl, struct AGadget *g, long v)
{
    if (g->kind == SLIDER_KIND || g->kind == INTEGER_KIND)
    {
        if (v < g->min) v = g->min;
        if (v > g->max) v = g->max;
    }
    g->value = v;
    if (g->kind == INTEGER_KIND)
        snprintf(g->text, (size_t)g->maxchars + 1, "%ld", v);
    ag_draw(gl, g);
}

void ag_set_range(struct AGadget *g, long min, long max)
{
    g->min = min;
    g->max = max > min ? max : min;
    if (g->value < g->min) g->value = g->min;
    if (g->value > g->max) g->value = g->max;
}

void ag_disable(struct AGadList *gl, struct AGadget *g, int d)
{
    g->disabled = d;
    if (d && gl->active == g)
        gl->active = NULL;
    ag_draw(gl, g);
}

void ag_activate(struct AGadList *gl, struct AGadget *g)
{
    struct AGadget *old = gl->active;
    gl->active = (g && (g->kind == STRING_KIND || g->kind == INTEGER_KIND) && !g->disabled) ? g : NULL;
    if (old && old != gl->active)
        ag_draw(gl, old);
    if (gl->active)
    {
        gl->active->cursor = (int)strlen(gl->active->text);
        ag_draw(gl, gl->active);
    }
}

/* ------------------------------------------------------------------ drawing */

static struct ARastPort *rport(struct AGadList *gl)
{
    struct ARastPort *rp = &gl->win->rp;
    rp->font = gl->font;
    rp->jam2 = 0;
    return rp;
}

static void fill(struct ARastPort *rp, int x0, int y0, int x1, int y1, uint32_t c)
{
    rp->apen = c;
    aeth_rect_fill(rp, x0, y0, x1, y1);
}

static void text_at(struct ARastPort *rp, struct AFont *f, int x, int y, int h, const char *s, uint32_t c)
{
    rp->apen = c;
    aeth_move(rp, x, y + (h - f->height) / 2 + f->baseline);
    aeth_text(rp, s, -1);
}

static void text_center(struct ARastPort *rp, struct AFont *f, int x, int y, int w, int h, const char *s, uint32_t c)
{
    int tw = aeth_text_length(f, s, -1);
    text_at(rp, f, x + (w - tw) / 2, y, h, s, c);
}

/* the GadTools string border: a raised frame around a recessed one */
static void ridge(struct ARastPort *rp, int x, int y, int w, int h)
{
    aeth_bevel(rp, x, y, w, h, 0);
    aeth_bevel(rp, x + 1, y + 1, w - 2, h - 2, 1);
}

static void label_left(struct AGadList *gl, struct ARastPort *rp, struct AGadget *g)
{
    if (!g->label[0])
        return;
    int tw = aeth_text_length(gl->font, g->label, -1);
    /* the label's background: the window's */
    fill(rp, g->x - tw - 10, g->y, g->x - 1, g->y + g->h - 1, PEN_BACKGROUND);
    text_at(rp, gl->font, g->x - tw - 8, g->y, g->h, g->label, g->disabled ? GHOST : PEN_TEXT);
}

static void draw_cycle_glyph(struct ARastPort *rp, int x, int y, int h, uint32_t c)
{
    /* a circular arrow: three sides of a box and an arrow head */
    int s = h / 2 - 2, cx = x + h / 2, cy = y + h / 2;
    rp->apen = c;
    aeth_move(rp, cx + s / 2, cy - s / 2);
    aeth_draw(rp, cx - s / 2, cy - s / 2);
    aeth_draw(rp, cx - s / 2, cy + s / 2);
    aeth_draw(rp, cx + s / 2, cy + s / 2);
    aeth_draw(rp, cx + s / 2, cy - 1);
    aeth_move(rp, cx + s / 2 - 2, cy - 3);
    aeth_draw(rp, cx + s / 2, cy - 1);
    aeth_draw(rp, cx + s / 2 + 2, cy - 3);
}

static int utf8_prev(const char *s, int i)
{
    if (i <= 0) return 0;
    i--;
    while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80)
        i--;
    return i;
}

static int utf8_nextpos(const char *s, int i)
{
    if (!s[i]) return i;
    i++;
    while (s[i] && ((unsigned char)s[i] & 0xC0) == 0x80)
        i++;
    return i;
}

static void shown_text(struct AGadget *g, char *out, size_t size)
{
    if (!g->secret)
    {
        snprintf(out, size, "%s", g->text);
        return;
    }
    /* one bullet per character */
    size_t o = 0;
    for (const char *p = g->text; *p && o + 4 < size; p++)
        if (((unsigned char)*p & 0xC0) != 0x80)
        {
            memcpy(out + o, "•", 3);
            o += 3;
        }
    out[o] = 0;
}

/* byte index in the shown text for a byte index in the real text */
static int shown_index(struct AGadget *g, int i)
{
    if (!g->secret)
        return i;
    int chars = 0;
    for (int k = 0; k < i; k++)
        if (((unsigned char)g->text[k] & 0xC0) != 0x80)
            chars++;
    return chars * 3;
}

static void draw_string(struct AGadList *gl, struct ARastPort *rp, struct AGadget *g)
{
    struct AFont *f = gl->font;
    int act = gl->active == g;
    ridge(rp, g->x, g->y, g->w, g->h);
    int ix = g->x + 4, iw = g->w - 8;
    fill(rp, g->x + 2, g->y + 2, g->x + g->w - 3, g->y + g->h - 3, PEN_BACKGROUND);
    char shown[4200];
    shown_text(g, shown, sizeof(shown));
    int cur = shown_index(g, g->cursor);
    /* keep the cursor visible */
    if (g->scroll > cur)
        g->scroll = cur;
    while (g->scroll < cur && aeth_text_length(f, shown + g->scroll, cur - g->scroll) > iw - 8)
        g->scroll = utf8_nextpos(shown, g->scroll);
    int save_x0 = rp->cx0, save_x1 = rp->cx1;
    if (rp->cx0 < ix) rp->cx0 = ix;
    if (rp->cx1 > ix + iw) rp->cx1 = ix + iw;
    int cx = ix + aeth_text_length(f, shown + g->scroll, cur - g->scroll);
    if (act)
    {
        /* the cursor: a block in the fill pen, the character under it in white */
        int cw = shown[cur] ? aeth_text_length(f, shown + cur, utf8_nextpos(shown, cur) - cur) : f->width / 2 + 2;
        fill(rp, cx, g->y + 3, cx + cw - 1, g->y + g->h - 4, PEN_FILL);
    }
    text_at(rp, f, ix, g->y, g->h, shown + g->scroll, g->disabled ? GHOST : PEN_TEXT);
    if (act && shown[cur])
    {
        char one[8] = { 0 };
        memcpy(one, shown + cur, (size_t)(utf8_nextpos(shown, cur) - cur));
        text_at(rp, f, cx, g->y, g->h, one, PEN_SHINE);
    }
    rp->cx0 = save_x0;
    rp->cx1 = save_x1;
}

static void knob_geom(struct AGadget *g, int *kx, int *kw)
{
    int span = g->w - 4;
    long range = g->max - g->min + 1;
    *kw = range > 0 ? span / (int)(range < span ? range : span) : span;
    if (*kw < 12) *kw = 12;
    if (*kw > span) *kw = span;
    long pos = g->value - g->min;
    *kx = g->x + 2 + (range > 1 ? (int)((long)(span - *kw) * pos / (range - 1)) : 0);
}

static int list_rows(struct AGadList *gl, struct AGadget *g)
{
    return (g->h - 4) / row_h(gl);
}

static void list_knob(struct AGadList *gl, struct AGadget *g, int *ky, int *kh)
{
    int rows = list_rows(gl, g), area = g->h - 4 - 2 * SCROLL_W;
    int n = g->nlabels > rows ? g->nlabels : rows;
    *kh = n ? area * rows / n : area;
    if (*kh < 10) *kh = 10;
    if (*kh > area) *kh = area;
    int maxtop = g->nlabels - rows;
    *ky = g->y + 2 + (maxtop > 0 ? (area - *kh) * g->top / maxtop : 0);
}

static void draw_list(struct AGadList *gl, struct ARastPort *rp, struct AGadget *g)
{
    struct AFont *f = gl->font;
    int lw = g->w - SCROLL_W;
    aeth_bevel(rp, g->x, g->y, lw, g->h, 1);
    fill(rp, g->x + 1, g->y + 1, g->x + lw - 2, g->y + g->h - 2, PEN_BACKGROUND);
    int rows = list_rows(gl, g), rh = row_h(gl);
    int save_x1 = rp->cx1;
    if (rp->cx1 > g->x + lw - 2) rp->cx1 = g->x + lw - 2;
    for (int r = 0; r < rows && g->top + r < g->nlabels; r++)
    {
        int i = g->top + r, y = g->y + 2 + r * rh;
        int sel = i == g->value;
        if (sel)
            fill(rp, g->x + 2, y, g->x + lw - 3, y + rh - 1, PEN_FILL);
        text_at(rp, f, g->x + 6, y, rh, g->labels[i], g->disabled ? GHOST : sel ? PEN_SHINE : PEN_TEXT);
    }
    rp->cx1 = save_x1;
    /* the scroller: a recessed track with a raised knob, two arrow buttons below */
    int sx = g->x + lw;
    int area_y1 = g->y + g->h - 2 * SCROLL_W;
    fill(rp, sx, g->y, sx + SCROLL_W - 1, area_y1 - 1, PEN_BACKGROUND);
    aeth_bevel(rp, sx, g->y, SCROLL_W, area_y1 - g->y, 1);
    int ky, kh;
    list_knob(gl, g, &ky, &kh);
    fill(rp, sx + 2, ky, sx + SCROLL_W - 3, ky + kh - 1, PEN_BACKGROUND);
    aeth_bevel(rp, sx + 2, ky, SCROLL_W - 4, kh, 0);
    for (int a = 0; a < 2; a++)
    {
        int ay = area_y1 + a * SCROLL_W;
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

void ag_draw(struct AGadList *gl, struct AGadget *g)
{
    struct ARastPort *rp = rport(gl);
    struct AFont *f = gl->font;
    int pressed = gl->pressed == g;
    uint32_t tc = g->disabled ? GHOST : PEN_TEXT;
    switch (g->kind)
    {
    case BUTTON_KIND:
        fill(rp, g->x, g->y, g->x + g->w - 1, g->y + g->h - 1, pressed ? PEN_FILL : PEN_BACKGROUND);
        aeth_bevel(rp, g->x, g->y, g->w, g->h, pressed);
        text_center(rp, f, g->x, g->y, g->w, g->h, g->label, pressed ? PEN_SHINE : tc);
        break;
    case CHECKBOX_KIND:
    {
        fill(rp, g->x, g->y, g->x + g->w - 1, g->y + g->h - 1, PEN_BACKGROUND);
        aeth_bevel(rp, g->x, g->y, g->w, g->h, pressed);
        if (g->value)
        {
            rp->apen = tc;
            int cx = g->x + g->w / 2 - 6, cy = g->y + g->h / 2;
            for (int t = 0; t < 2; t++)
            {
                aeth_move(rp, cx, cy + t);
                aeth_draw(rp, cx + 4, cy + 4 + t);
                aeth_draw(rp, cx + 12, cy - 5 + t);
            }
        }
        if (g->label[0])
        {
            int tw = aeth_text_length(f, g->label, -1);
            fill(rp, g->x + g->w + 1, g->y, g->x + g->w + 10 + tw, g->y + g->h - 1, PEN_BACKGROUND);
            text_at(rp, f, g->x + g->w + 8, g->y, g->h, g->label, tc);
        }
        return;
    }
    case CYCLE_KIND:
    {
        label_left(gl, rp, g);
        fill(rp, g->x, g->y, g->x + g->w - 1, g->y + g->h - 1, pressed ? PEN_FILL : PEN_BACKGROUND);
        aeth_bevel(rp, g->x, g->y, g->w, g->h, pressed);
        draw_cycle_glyph(rp, g->x + 2, g->y, g->h, pressed ? PEN_SHINE : tc);
        int sep = g->x + g->h + 2;
        rp->apen = PEN_SHADOW;
        aeth_move(rp, sep, g->y + 3);
        aeth_draw(rp, sep, g->y + g->h - 4);
        rp->apen = PEN_SHINE;
        aeth_move(rp, sep + 1, g->y + 3);
        aeth_draw(rp, sep + 1, g->y + g->h - 4);
        const char *cur = g->value < g->nlabels ? g->labels[g->value] : "";
        text_center(rp, f, sep + 2, g->y, g->x + g->w - sep - 2, g->h, cur, pressed ? PEN_SHINE : tc);
        break;
    }
    case STRING_KIND:
    case INTEGER_KIND:
        label_left(gl, rp, g);
        draw_string(gl, rp, g);
        break;
    case TEXT_KIND:
        label_left(gl, rp, g);
        fill(rp, g->x, g->y, g->x + g->w - 1, g->y + g->h - 1, PEN_BACKGROUND);
        aeth_bevel(rp, g->x, g->y, g->w, g->h, 1);
        {
            int save = rp->cx1;
            if (rp->cx1 > g->x + g->w - 3) rp->cx1 = g->x + g->w - 3;
            text_at(rp, f, g->x + 6, g->y, g->h, g->text, tc);
            rp->cx1 = save;
        }
        break;
    case SLIDER_KIND:
    {
        label_left(gl, rp, g);
        fill(rp, g->x, g->y, g->x + g->w - 1, g->y + g->h - 1, PEN_BACKGROUND);
        aeth_bevel(rp, g->x, g->y, g->w, g->h, 1);
        int kx, kw;
        knob_geom(g, &kx, &kw);
        fill(rp, kx, g->y + 2, kx + kw - 1, g->y + g->h - 3, gl->drag_kind == 1 && pressed ? PEN_FILL : PEN_BACKGROUND);
        aeth_bevel(rp, kx, g->y + 2, kw, g->h - 4, 0);
        break;
    }
    case LISTVIEW_KIND:
        draw_list(gl, rp, g);
        break;
    case MX_KIND:
    {
        int rh = g->h;
        for (int i = 0; i < g->nlabels; i++)
        {
            int y = g->y + i * rh;
            int bs = rh - 6;
            fill(rp, g->x, y, g->x + g->w + 10 + aeth_text_length(f, g->labels[i], -1), y + rh - 1, PEN_BACKGROUND);
            aeth_bevel(rp, g->x, y + 3, bs + 4, bs, i == g->value);
            if (i == g->value)
                fill(rp, g->x + 4, y + 6, g->x + bs - 1, y + bs, PEN_FILL);
            text_at(rp, f, g->x + bs + 12, y, rh, g->labels[i], tc);
        }
        if (g->label[0])
            text_at(rp, f, g->x, g->y - rh, rh, g->label, tc);
        aeth_refresh_window(gl->win, g->x, g->y - rh, g->w + 300, rh * (g->nlabels + 1));
        return;
    }
    }
    int lx = g->x - 300 < 0 ? 0 : g->x - 300;
    aeth_refresh_window(gl->win, lx, g->y, g->x + g->w - lx, g->h);
}

void ag_render(struct AGadList *gl)
{
    for (int i = 0; i < gl->n; i++)
        ag_draw(gl, gl->gads[i]);
}

/* ------------------------------------------------------------------ input */

static int inside(struct AGadget *g, int x, int y)
{
    int h = g->kind == MX_KIND ? g->h * g->nlabels : g->h;
    int w = g->w;
    if (g->kind == CHECKBOX_KIND || g->kind == MX_KIND)
        w += 300;            /* the label is clickable too */
    return x >= g->x && y >= g->y && x < g->x + w && y < g->y + h;
}

static struct AGadget *gad_at(struct AGadList *gl, int x, int y)
{
    for (int i = gl->n - 1; i >= 0; i--)
        if (!gl->gads[i]->disabled && gl->gads[i]->kind != TEXT_KIND && inside(gl->gads[i], x, y))
            return gl->gads[i];
    return NULL;
}

static int report(struct AGadEvent *ev, struct AGadget *g, int dbl)
{
    ev->gad = g;
    ev->id = g->id;
    ev->value = g->value;
    ev->dbl = dbl;
    return 1;
}

static void slider_to(struct AGadget *g, int px, int off)
{
    int kx, kw;
    knob_geom(g, &kx, &kw);
    int span = g->w - 4 - kw;
    long range = g->max - g->min;
    int pos = px - off - (g->x + 2);
    if (pos < 0) pos = 0;
    if (pos > span) pos = span;
    g->value = g->min + (span > 0 ? (range * pos + span / 2) / span : 0);
}

static void list_scroll(struct AGadList *gl, struct AGadget *g, int by)
{
    int rows = list_rows(gl, g), maxtop = g->nlabels - rows;
    g->top += by;
    if (g->top > maxtop) g->top = maxtop;
    if (g->top < 0) g->top = 0;
}

static uint32_t last_s, last_m;
static int last_item = -1;
static int mouse_x, mouse_y;

static void finish_string(struct AGadget *g)
{
    if (g->kind == INTEGER_KIND)
    {
        long v = strtol(g->text, NULL, 10);
        if (v < g->min) v = g->min;
        if (v > g->max) v = g->max;
        g->value = v;
        snprintf(g->text, (size_t)g->maxchars + 1, "%ld", v);
    }
}

static struct AGadget *next_string(struct AGadList *gl, struct AGadget *from, int back)
{
    int k = 0;
    for (; k < gl->n && gl->gads[k] != from; k++)
        ;
    for (int step = 1; step <= gl->n; step++)
    {
        struct AGadget *g = gl->gads[((back ? k - step : k + step) % gl->n + gl->n) % gl->n];
        if ((g->kind == STRING_KIND || g->kind == INTEGER_KIND) && !g->disabled)
            return g;
    }
    return NULL;
}

static int string_key(struct AGadList *gl, const struct AIntuiMessage *m, struct AGadEvent *ev)
{
    struct AGadget *g = gl->active;
    if (m->Class == IDCMP_RAWKEY)
    {
        if (m->Code & IEQUALIFIER_RELEASE)
            return 0;
        switch (m->Code)
        {
        case KEY_LEFT: g->cursor = utf8_prev(g->text, g->cursor); break;
        case KEY_RIGHT: g->cursor = utf8_nextpos(g->text, g->cursor); break;
        case KEY_HOME: g->cursor = 0; break;
        case KEY_END: g->cursor = (int)strlen(g->text); break;
        default: return 0;
        }
        ag_draw(gl, g);
        return 0;
    }
    const char *t = m->Text;
    unsigned char c = (unsigned char)t[0];
    if (c == '\r' || c == '\n' || c == '\t' || c == 0x1b)
    {
        finish_string(g);
        struct AGadget *nx = c == '\t' ? next_string(gl, g, (m->Qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0) : NULL;
        gl->active = NULL;
        ag_draw(gl, g);
        if (nx)
            ag_activate(gl, nx);
        return c == 0x1b ? 0 : report(ev, g, 0);
    }
    int amiga = (m->Qualifier & (IEQUALIFIER_RCOMMAND | IEQUALIFIER_LCOMMAND)) != 0;
    if (amiga && (c == 'c' || c == 'C'))
    {
        /* Amiga+C: the field to the clipboard (never a password) */
        if (!g->secret)
            aeth_clip_set(g->text, strlen(g->text));
        return 0;
    }
    if (amiga && (c == 'v' || c == 'V'))
    {
        /* Amiga+V: the clipboard's first line at the cursor */
        size_t len;
        char *t = aeth_clip_get(&len);
        if (t)
        {
            t[strcspn(t, "\r\n")] = 0;
            size_t l = strlen(t), have = strlen(g->text);
            if (g->kind != INTEGER_KIND && have + l <= (size_t)g->maxchars)
            {
                memmove(g->text + g->cursor + l, g->text + g->cursor, have - (size_t)g->cursor + 1);
                memcpy(g->text + g->cursor, t, l);
                g->cursor += (int)l;
            }
            free(t);
            ag_draw(gl, g);
        }
        return 0;
    }
    if (c == '\b')
    {
        int p = utf8_prev(g->text, g->cursor);
        memmove(g->text + p, g->text + g->cursor, strlen(g->text + g->cursor) + 1);
        g->cursor = p;
    }
    else if (c == 0x7f)
    {
        int nx = utf8_nextpos(g->text, g->cursor);
        memmove(g->text + g->cursor, g->text + nx, strlen(g->text + nx) + 1);
    }
    else if (c == 0x18 || ((m->Qualifier & (IEQUALIFIER_RCOMMAND | IEQUALIFIER_LCOMMAND)) && (c == 'x' || c == 'X')))
    {
        /* Ctrl+X / Amiga+X: clear, as on the Amiga */
        g->text[0] = 0;
        g->cursor = g->scroll = 0;
    }
    else if (c >= 0x20 || c >= 0x80)
    {
        size_t l = strlen(t), have = strlen(g->text);
        if (g->kind == INTEGER_KIND && !((c >= '0' && c <= '9') || (c == '-' && g->cursor == 0)))
            return 0;
        if (have + l > (size_t)g->maxchars)
            return 0;
        memmove(g->text + g->cursor + l, g->text + g->cursor, have - (size_t)g->cursor + 1);
        memcpy(g->text + g->cursor, t, l);
        g->cursor += (int)l;
    }
    else
        return 0;
    ag_draw(gl, g);
    return 0;
}

int ag_handle(struct AGadList *gl, const struct AIntuiMessage *m, struct AGadEvent *ev)
{
    memset(ev, 0, sizeof(*ev));
    if (m->Class == IDCMP_MOUSEBUTTONS || m->Class == IDCMP_MOUSEMOVE)
    {
        mouse_x = m->MouseX;
        mouse_y = m->MouseY;
    }
    if (m->Class == IDCMP_MOUSEBUTTONS && m->Code == SELECTDOWN)
    {
        struct AGadget *g = gad_at(gl, m->MouseX, m->MouseY);
        if (gl->active && gl->active != g)
        {
            struct AGadget *old = gl->active;
            finish_string(old);
            gl->active = NULL;
            ag_draw(gl, old);
        }
        if (!g)
            return 0;
        switch (g->kind)
        {
        case BUTTON_KIND:
        case CHECKBOX_KIND:
        case CYCLE_KIND:
            gl->pressed = g;
            ag_draw(gl, g);
            return 0;
        case MX_KIND:
        {
            int i = (m->MouseY - g->y) / g->h;
            if (i >= 0 && i < g->nlabels && i != g->value)
            {
                g->value = i;
                ag_draw(gl, g);
                return report(ev, g, 0);
            }
            return 0;
        }
        case STRING_KIND:
        case INTEGER_KIND:
        {
            gl->active = g;
            /* the cursor where the click was */
            char shown[4200];
            shown_text(g, shown, sizeof(shown));
            int x = m->MouseX - (g->x + 4), pos = g->scroll;
            while (shown[pos] && aeth_text_length(gl->font, shown + g->scroll, utf8_nextpos(shown, pos) - g->scroll) <= x)
                pos = utf8_nextpos(shown, pos);
            /* back from the shown index to the real one */
            if (g->secret)
            {
                int chars = pos / 3, k = 0;
                for (int i = 0; i < chars && g->text[k]; i++)
                    k = utf8_nextpos(g->text, k);
                pos = k;
            }
            g->cursor = pos;
            ag_draw(gl, g);
            return 0;
        }
        case SLIDER_KIND:
        {
            int kx, kw;
            knob_geom(g, &kx, &kw);
            gl->pressed = g;
            gl->drag_kind = 1;
            if (m->MouseX >= kx && m->MouseX < kx + kw)
                gl->drag_off = m->MouseX - kx;
            else
            {
                /* a click beside the knob: one step that way */
                long step = (g->max - g->min) / 10;
                if (step < 1) step = 1;
                g->value += m->MouseX < kx ? -step : step;
                if (g->value < g->min) g->value = g->min;
                if (g->value > g->max) g->value = g->max;
                gl->pressed = NULL;
                gl->drag_kind = 0;
                ag_draw(gl, g);
                return report(ev, g, 0);
            }
            ag_draw(gl, g);
            return 0;
        }
        case LISTVIEW_KIND:
        {
            int lw = g->w - SCROLL_W;
            if (m->MouseX < g->x + lw)
            {
                int i = g->top + (m->MouseY - g->y - 2) / row_h(gl);
                if (i < 0 || i >= g->nlabels)
                    return 0;
                int dbl = i == last_item && aeth_double_click(last_s, last_m, m->Seconds, m->Micros);
                last_item = dbl ? -1 : i;
                last_s = m->Seconds;
                last_m = m->Micros;
                g->value = i;
                ag_draw(gl, g);
                return report(ev, g, dbl);
            }
            int area_y1 = g->y + g->h - 2 * SCROLL_W;
            if (m->MouseY >= area_y1)
            {
                list_scroll(gl, g, m->MouseY < area_y1 + SCROLL_W ? -1 : 1);
                ag_draw(gl, g);
                return 0;
            }
            int ky, kh;
            list_knob(gl, g, &ky, &kh);
            if (m->MouseY >= ky && m->MouseY < ky + kh)
            {
                gl->pressed = g;
                gl->drag_kind = 2;
                gl->drag_off = m->MouseY - ky;
            }
            else
            {
                list_scroll(gl, g, m->MouseY < ky ? -list_rows(gl, g) : list_rows(gl, g));
                ag_draw(gl, g);
            }
            return 0;
        }
        }
        return 0;
    }
    if (m->Class == IDCMP_MOUSEMOVE && gl->pressed)
    {
        struct AGadget *g = gl->pressed;
        if (gl->drag_kind == 1)
        {
            long before = g->value;
            slider_to(g, m->MouseX, gl->drag_off);
            ag_draw(gl, g);
            if (g->value != before)
                return report(ev, g, 0);
        }
        else if (gl->drag_kind == 2)
        {
            int area = g->h - 4 - 2 * SCROLL_W, ky, kh;
            list_knob(gl, g, &ky, &kh);
            int rows = list_rows(gl, g), maxtop = g->nlabels - rows;
            int pos = m->MouseY - gl->drag_off - (g->y + 2);
            if (maxtop > 0 && area > kh)
            {
                g->top = (pos * maxtop + (area - kh) / 2) / (area - kh);
                list_scroll(gl, g, 0);
                ag_draw(gl, g);
            }
        }
        return 0;
    }
    if (m->Class == IDCMP_MOUSEBUTTONS && m->Code == SELECTUP && gl->pressed)
    {
        struct AGadget *g = gl->pressed;
        int kind = gl->drag_kind;
        gl->pressed = NULL;
        gl->drag_kind = 0;
        int in = inside(g, m->MouseX, m->MouseY);
        if (kind)
        {
            ag_draw(gl, g);
            return kind == 1 ? report(ev, g, 0) : 0;
        }
        if (in && g->kind == CHECKBOX_KIND)
            g->value = !g->value;
        else if (in && g->kind == CYCLE_KIND && g->nlabels)
        {
            int back = (m->Qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
            g->value = (g->value + (back ? g->nlabels - 1 : 1)) % g->nlabels;
        }
        ag_draw(gl, g);
        return in ? report(ev, g, 0) : 0;
    }
    if ((m->Class == IDCMP_VANILLAKEY || m->Class == IDCMP_RAWKEY) && gl->active)
        return string_key(gl, m, ev);
    if (m->Class == IDCMP_RAWKEY && (m->Code == NM_WHEEL_UP || m->Code == NM_WHEEL_DOWN))
    {
        /* the wheel scrolls the list under the pointer */
        for (int i = 0; i < gl->n; i++)
        {
            struct AGadget *g = gl->gads[i];
            if (g->kind == LISTVIEW_KIND && inside(g, mouse_x, mouse_y))
            {
                list_scroll(gl, g, m->Code == NM_WHEEL_UP ? -3 : 3);
                ag_draw(gl, g);
            }
        }
    }
    return 0;
}
