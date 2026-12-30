/*
 * AetherOS aether-display — window menus, drawn as on AmigaOS 3.x: the titles replace the screen
 * title while the menu button is held; a box per menu with check marks, Amiga-key shortcuts and
 * sub menus; disabled entries ghosted.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 * The program sends its strip as text, one entry per line, fields separated by tabs:
 *   T <title> <flags>                     a menu
 *   I <label> <key> <flags> <mutex>       an item of the last menu ("" label = separator bar)
 *   S <label> <key> <flags> <mutex>       a sub item of the last item
 */
#define _GNU_SOURCE
#include "menu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define PAD      8              /* left and right inside a box */
#define CHECK_W  14             /* room for the check mark */
#define BAR_ITEM 6              /* height of a separator */
#define GHOST    PEN_GHOST

static struct AFont *layout_font;   /* of the last layout: sub boxes are placed with it */

static char *field(char **p)
{
    char *s = *p;
    if (!s)
        return "";
    char *t = strchr(s, '\t');
    if (t)
    {
        *t = 0;
        *p = t + 1;
    }
    else
        *p = NULL;
    return s;
}

struct menustrip *menu_parse(const char *text, size_t len)
{
    struct menustrip *s = calloc(1, sizeof(*s));
    char *copy = malloc(len + 1);
    memcpy(copy, text, len);
    copy[len] = 0;
    char *save = NULL;
    for (char *line = strtok_r(copy, "\n", &save); line; line = strtok_r(NULL, "\n", &save))
    {
        char *p = line + 1;
        if (*p == '\t')
            p++;
        if (line[0] == 'T' && s->nmenus < MENU_MAX)
        {
            struct menu *m = &s->menus[s->nmenus++];
            snprintf(m->title, sizeof(m->title), "%s", field(&p));
            m->flags = (uint16_t)atoi(field(&p));
        }
        else if ((line[0] == 'I' || line[0] == 'S') && s->nmenus)
        {
            struct menu *m = &s->menus[s->nmenus - 1];
            struct mitem it = { 0 };
            snprintf(it.label, sizeof(it.label), "%s", field(&p));
            snprintf(it.key, sizeof(it.key), "%s", field(&p));
            it.flags = (uint16_t)atoi(field(&p));
            it.mutex = (uint32_t)strtoul(field(&p), NULL, 10);
            if (line[0] == 'I' && m->nitems < ITEM_MAX)
                m->items[m->nitems++] = it;
            else if (line[0] == 'S' && m->nitems)
            {
                struct mitem *parent = &m->items[m->nitems - 1];
                if (parent->nsubs < SUB_MAX)
                {
                    if (!parent->subs)
                        parent->subs = calloc(SUB_MAX, sizeof(struct mitem));
                    parent->subs[parent->nsubs++] = it;
                }
            }
        }
    }
    free(copy);
    return s;
}

void menu_free(struct menustrip *s)
{
    if (!s)
        return;
    for (int m = 0; m < s->nmenus; m++)
        for (int i = 0; i < s->menus[m].nitems; i++)
            free(s->menus[m].items[i].subs);
    free(s);
}

/* ------------------------------------------------------------------ layout */

static int key_w(struct AFont *f, const char *key)
{
    /* the Amiga glyph (a box with an A) and the key */
    return key[0] ? f->height + 4 + aeth_text_length(f, key, -1) : 0;
}

static void layout_items(struct mitem *items, int n, struct AFont *f, int *bw, int *bh)
{
    int w = 0, y = 2, ih = f->height + 2, kw = 0, subs = 0;
    for (int i = 0; i < n; i++)
    {
        int lw = aeth_text_length(f, items[i].label, -1);
        if (lw > w) w = lw;
        int k = key_w(f, items[i].key);
        if (k > kw) kw = k;
        if (items[i].nsubs) subs = 1;
        items[i].y = y;
        items[i].h = items[i].label[0] ? ih : BAR_ITEM;
        y += items[i].h;
    }
    *bw = PAD + CHECK_W + w + (kw ? 16 + kw : 0) + (subs ? 16 : 0) + PAD;
    *bh = y + 2;
}

void menu_layout(struct menustrip *s, struct AFont *f, int bar_h, int screen_w, int screen_h)
{
    int x = 4;
    layout_font = f;
    for (int m = 0; m < s->nmenus; m++)
    {
        struct menu *mn = &s->menus[m];
        mn->tx = x;
        mn->tw = aeth_text_length(f, mn->title, -1) + 16;
        x += mn->tw;
        layout_items(mn->items, mn->nitems, f, &mn->bw, &mn->bh);
        mn->bx = mn->tx;
        mn->by = bar_h - 1;
        if (mn->bx + mn->bw > screen_w)
            mn->bx = screen_w - mn->bw;
        if (mn->bx < 0)
            mn->bx = 0;
    }
    (void)screen_h;
}

/* the sub box of an item: right of the menu box, overlapping it a little */
static void sub_box(struct menu *mn, struct mitem *it, struct AFont *f, int *x, int *y, int *w, int *h)
{
    layout_items(it->subs, it->nsubs, f, w, h);
    *x = mn->bx + mn->bw - 12;
    *y = mn->by + it->y;
}

/* ------------------------------------------------------------------ drawing */

void menu_draw_bar(struct menustrip *s, struct ARastPort *rp, struct AFont *f, int bar_h, int screen_w,
                   const struct menustate *st)
{
    rp->apen = PEN_LIGHT;
    aeth_rect_fill(rp, 0, 0, screen_w - 1, bar_h - 2);
    rp->apen = PEN_SHINE;
    aeth_rect_fill(rp, 0, 0, screen_w - 1, 0);
    rp->apen = PEN_SHADOW;
    aeth_move(rp, 0, bar_h - 1);
    aeth_draw(rp, screen_w - 1, bar_h - 1);
    rp->jam2 = 0;
    for (int m = 0; m < s->nmenus; m++)
    {
        struct menu *mn = &s->menus[m];
        int hi = st->menu == m;
        if (hi)
        {
            rp->apen = PEN_FILL;
            aeth_rect_fill(rp, mn->tx, 0, mn->tx + mn->tw - 1, bar_h - 2);
        }
        rp->apen = (mn->flags & MF_DISABLED) ? GHOST : hi ? PEN_FILLTEXT : PEN_TEXT;
        aeth_move(rp, mn->tx + 8, (bar_h - f->height) / 2 + f->baseline);
        aeth_text(rp, mn->title, -1);
    }
}

static void draw_amiga_key(struct ARastPort *rp, struct AFont *f, int x, int y)
{
    /* the right Amiga key: a framed, filled box with an A */
    int s = f->height - 2;
    rp->apen = PEN_TEXT;
    aeth_move(rp, x, y); aeth_draw(rp, x + s, y); aeth_draw(rp, x + s, y + s);
    aeth_draw(rp, x, y + s); aeth_draw(rp, x, y);
    int a = x + s / 2;
    aeth_move(rp, x + 3, y + s - 2); aeth_draw(rp, a, y + 3); aeth_draw(rp, x + s - 3, y + s - 2);
    aeth_move(rp, x + s / 3 + 1, y + s * 2 / 3); aeth_draw(rp, x + s - s / 3 - 1, y + s * 2 / 3);
}

static void draw_items(struct ARastPort *rp, struct AFont *f, struct mitem *items, int n, int bx, int by, int bw,
                       int bh, int hi, int menu_disabled)
{
    /* the box: graphite with a dark frame and a shadow line */
    rp->apen = PEN_BACKGROUND;
    aeth_rect_fill(rp, bx, by, bx + bw - 1, by + bh - 1);
    rp->apen = PEN_SHADOW;
    aeth_move(rp, bx, by); aeth_draw(rp, bx + bw - 1, by); aeth_draw(rp, bx + bw - 1, by + bh - 1);
    aeth_draw(rp, bx, by + bh - 1); aeth_draw(rp, bx, by);
    rp->jam2 = 0;
    for (int i = 0; i < n; i++)
    {
        struct mitem *it = &items[i];
        int y = by + it->y;
        if (!it->label[0])
        {
            /* separator: a dotted line, as 3.x draws it */
            rp->apen = GHOST;
            for (int x = bx + 4; x < bx + bw - 4; x += 2)
                aeth_write_pixel(rp, x, y + BAR_ITEM / 2);
            continue;
        }
        int dis = (it->flags & MF_DISABLED) || menu_disabled;
        int sel = i == hi && !dis;
        if (sel)
        {
            rp->apen = PEN_FILL;
            aeth_rect_fill(rp, bx + 2, y, bx + bw - 3, y + it->h - 1);
        }
        uint32_t fg = dis ? GHOST : sel ? PEN_FILLTEXT : PEN_TEXT;
        int base = y + 1 + f->baseline;
        if (it->flags & MF_CHECKED)
        {
            /* the check mark */
            rp->apen = fg;
            int cx = bx + PAD - 2, cy = y + it->h / 2;
            aeth_move(rp, cx, cy); aeth_draw(rp, cx + 3, cy + 3); aeth_draw(rp, cx + 9, cy - 4);
            aeth_move(rp, cx, cy + 1); aeth_draw(rp, cx + 3, cy + 4); aeth_draw(rp, cx + 9, cy - 3);
        }
        rp->apen = fg;
        aeth_move(rp, bx + PAD + CHECK_W, base);
        aeth_text(rp, it->label, -1);
        if (it->key[0])
        {
            int kw = aeth_text_length(f, it->key, -1);
            int kx = bx + bw - PAD - kw;
            draw_amiga_key(rp, f, kx - f->height - 2, y + 2);
            rp->apen = fg;
            aeth_move(rp, kx, base);
            aeth_text(rp, it->key, -1);
        }
        if (it->nsubs)
        {
            rp->apen = fg;
            aeth_move(rp, bx + bw - PAD - aeth_text_length(f, "»", -1), base);
            aeth_text(rp, "»", -1);
        }
    }
}

void menu_draw_box(struct menustrip *s, struct ARastPort *rp, struct AFont *f, const struct menustate *st,
                   int *x, int *y, int *w, int *h)
{
    *w = *h = 0;
    if (st->menu < 0 || st->menu >= s->nmenus)
        return;
    struct menu *mn = &s->menus[st->menu];
    if (!mn->nitems)
        return;
    int dis = mn->flags & MF_DISABLED;
    draw_items(rp, f, mn->items, mn->nitems, mn->bx, mn->by, mn->bw, mn->bh, st->item, dis);
    int x0 = mn->bx, y0 = mn->by, x1 = mn->bx + mn->bw, y1 = mn->by + mn->bh;
    if (st->item >= 0 && mn->items[st->item].nsubs && !dis && !(mn->items[st->item].flags & MF_DISABLED))
    {
        struct mitem *it = &mn->items[st->item];
        int sx, sy, sw, sh;
        sub_box(mn, it, f, &sx, &sy, &sw, &sh);
        draw_items(rp, f, it->subs, it->nsubs, sx, sy, sw, sh, st->sub, 0);
        if (sx < x0) x0 = sx;
        if (sy < y0) y0 = sy;
        if (sx + sw > x1) x1 = sx + sw;
        if (sy + sh > y1) y1 = sy + sh;
    }
    *x = x0;
    *y = y0;
    *w = x1 - x0;
    *h = y1 - y0;
}

/* ------------------------------------------------------------------ hit testing */

static int item_at(struct mitem *items, int n, int by, int py)
{
    for (int i = 0; i < n; i++)
        if (py >= by + items[i].y && py < by + items[i].y + items[i].h)
            return items[i].label[0] ? i : -1;
    return -1;
}

int menu_hit(struct menustrip *s, int bar_h, int px, int py, struct menustate *st)
{
    struct menustate old = *st;
    if (py < bar_h)
    {
        /* on the bar: the title under the pointer opens; between titles the open one stays */
        for (int m = 0; m < s->nmenus; m++)
            if (px >= s->menus[m].tx && px < s->menus[m].tx + s->menus[m].tw)
            {
                if (st->menu != m)
                {
                    st->menu = m;
                    st->item = st->sub = -1;
                }
                st->item = st->sub = -1;
            }
        return memcmp(&old, st, sizeof(old)) != 0;
    }
    if (st->menu < 0)
        return 0;
    struct menu *mn = &s->menus[st->menu];
    /* in the open sub box first: it lies over the menu box */
    if (st->item >= 0 && mn->items[st->item].nsubs && layout_font)
    {
        struct mitem *it = &mn->items[st->item];
        int sx, sy, sw, sh;
        sub_box(mn, it, layout_font, &sx, &sy, &sw, &sh);
        if (px >= sx && px < sx + sw && py >= sy && py < sy + sh)
        {
            st->sub = item_at(it->subs, it->nsubs, sy, py);
            return memcmp(&old, st, sizeof(old)) != 0;
        }
    }
    if (px >= mn->bx && px < mn->bx + mn->bw && py >= mn->by && py < mn->by + mn->bh)
    {
        int i = item_at(mn->items, mn->nitems, mn->by, py);
        if (i != st->item)
            st->sub = -1;
        st->item = i;
    }
    else
    {
        /* outside: nothing highlighted, but an open sub menu stays while its item is chosen */
        if (!(st->item >= 0 && mn->items[st->item].nsubs))
            st->item = -1;
        st->sub = -1;
    }
    return memcmp(&old, st, sizeof(old)) != 0;
}

struct mitem *menu_item(struct menustrip *s, uint32_t code)
{
    if (code == MENUNULL)
        return NULL;
    int m = (int)(code & 0x1F), i = (int)((code >> 5) & 0x3F), sb = (int)((code >> 11) & 0x1F);
    if (m >= s->nmenus || i >= s->menus[m].nitems)
        return NULL;
    struct mitem *it = &s->menus[m].items[i];
    if (sb != 0x1F)
        return sb < it->nsubs ? &it->subs[sb] : NULL;
    return it;
}

static void check(struct mitem *items, int n, int idx)
{
    struct mitem *it = &items[idx];
    if (!(it->flags & MF_CHECKIT))
        return;
    if ((it->flags & MF_TOGGLE) && (it->flags & MF_CHECKED))
        it->flags &= ~MF_CHECKED;
    else
        it->flags |= MF_CHECKED;
    /* mutual exclusion: the bits name the other items of the same box */
    if (it->flags & MF_CHECKED)
        for (int k = 0; k < n && k < 32; k++)
            if (k != idx && (it->mutex & (1u << k)))
                items[k].flags &= ~MF_CHECKED;
}

uint32_t menu_select(struct menustrip *s, const struct menustate *st)
{
    if (st->menu < 0 || st->item < 0)
        return MENUNULL;
    struct menu *mn = &s->menus[st->menu];
    struct mitem *it = &mn->items[st->item];
    if ((mn->flags & MF_DISABLED) || (it->flags & MF_DISABLED) || !it->label[0])
        return MENUNULL;
    if (it->nsubs)
    {
        if (st->sub < 0 || (it->subs[st->sub].flags & MF_DISABLED))
            return MENUNULL;
        check(it->subs, it->nsubs, st->sub);
        return FULLMENU(st->menu, st->item, st->sub);
    }
    check(mn->items, mn->nitems, st->item);
    return FULLMENU(st->menu, st->item, 0x1F);
}

uint32_t menu_shortcut(struct menustrip *s, const char *text)
{
    for (int m = 0; m < s->nmenus; m++)
    {
        struct menu *mn = &s->menus[m];
        if (mn->flags & MF_DISABLED)
            continue;
        for (int i = 0; i < mn->nitems; i++)
        {
            struct mitem *it = &mn->items[i];
            struct menustate st = { m, i, -1 };
            if (it->key[0] && !strcasecmp(it->key, text) && !(it->flags & MF_DISABLED))
                return menu_select(s, &st);
            for (int k = 0; k < it->nsubs; k++)
                if (it->subs[k].key[0] && !strcasecmp(it->subs[k].key, text) && !(it->subs[k].flags & MF_DISABLED))
                {
                    st.sub = k;
                    return menu_select(s, &st);
                }
        }
    }
    return MENUNULL;
}

void menu_set_flags(struct menustrip *s, uint32_t code, uint16_t flags)
{
    if ((code & 0x7E0) == 0x7E0)
    {
        /* item number 63 (NOITEM): the menu itself */
        if ((code & 0x1F) < (uint32_t)s->nmenus)
            s->menus[code & 0x1F].flags = flags;
        return;
    }
    struct mitem *it = menu_item(s, code);
    if (it)
        it->flags = flags;
}

