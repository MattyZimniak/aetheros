/*
 * AetherOS aether-display — window menus (the screen's menu bar while the right button is held).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#ifndef AETHER_DISPLAY_MENU_H
#define AETHER_DISPLAY_MENU_H

#include <aether/graphics.h>
#include <stddef.h>
#include <stdint.h>

#define MENU_MAX   16
#define ITEM_MAX   40
#define SUB_MAX    24

struct mitem
{
    char     label[64];         /* empty = a separator bar */
    char     key[8];            /* the Amiga-key shortcut, UTF-8 */
    uint16_t flags;             /* MF_* */
    uint32_t mutex;             /* CHECKIT items this one clears */
    int      nsubs;
    struct mitem *subs;
    /* layout */
    int      y, h;
};

struct menu
{
    char     title[64];
    uint16_t flags;
    int      nitems;
    struct mitem items[ITEM_MAX];
    /* layout */
    int      tx, tw;            /* the title in the bar */
    int      bx, by, bw, bh;    /* the box */
};

struct menustrip
{
    int         nmenus;
    struct menu menus[MENU_MAX];
};

enum { MF_DISABLED = 1, MF_CHECKIT = 2, MF_CHECKED = 4, MF_TOGGLE = 8 };

#define MENUNULL 0xFFFF
#define FULLMENU(m, i, s) ((uint32_t)((m) & 0x1F) | (((uint32_t)(i) & 0x3F) << 5) | (((uint32_t)(s) & 0x1F) << 11))

/* the strip from its text form (see lib/intuition.c, aeth_set_menu) */
struct menustrip *menu_parse(const char *text, size_t len);
void menu_free(struct menustrip *s);

/* the state while the menu button is held */
struct menustate
{
    int menu, item, sub;        /* highlighted: -1 = none */
};

/* lay out titles and boxes for this font and screen */
void menu_layout(struct menustrip *s, struct AFont *font, int bar_h, int screen_w, int screen_h);
/* the bar with the titles (replaces the screen title) */
void menu_draw_bar(struct menustrip *s, struct ARastPort *rp, struct AFont *font, int bar_h, int screen_w, const struct menustate *st);
/* the open menu (and sub menu); returns the rectangle drawn in *x,*y,*w,*h (union) */
void menu_draw_box(struct menustrip *s, struct ARastPort *rp, struct AFont *font, const struct menustate *st,
                   int *x, int *y, int *w, int *h);
/* what is under the pointer: updates st, returns 1 when it changed */
int menu_hit(struct menustrip *s, int bar_h, int px, int py, struct menustate *st);
/* the item for a code */
struct mitem *menu_item(struct menustrip *s, uint32_t code);
/* the code for an Amiga-key shortcut, MENUNULL if none */
uint32_t menu_shortcut(struct menustrip *s, const char *text);
/* select: toggles check marks (mutual exclusion too); returns the code or MENUNULL */
uint32_t menu_select(struct menustrip *s, const struct menustate *st);
/* change an item's flags (DM_MENU_FLAGS) */
void menu_set_flags(struct menustrip *s, uint32_t code, uint16_t flags);

#endif
