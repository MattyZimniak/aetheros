/*
 * AetherOS SYS:Prefs/Font — the system font (Shell, text: fixed width) and the screen font (titles,
 * menus, gadgets): ENV:Sys/font.prefs. Fonts are the files in FONTS: (TrueType, OpenType, PSF).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "prefsui.h"
#include <aether/dos.h>

#include <dirent.h>
#include <strings.h>

#define MAXF 128

static char *names[MAXF];
static int nnames;
static struct AGadget *g_sys, *g_syssize, *g_scr, *g_scrsize;
static struct prefsui *U;

enum { G_SYS = 1, G_SYSSIZE, G_SCR, G_SCRSIZE };

static int cmp(const void *a, const void *b)
{
    return strcasecmp(*(char *const *)a, *(char *const *)b);
}

static void list_fonts(void)
{
    char host[AETHER_PATH_MAX];
    if (aeth_resolve("FONTS:", ARF_EXISTING, host, sizeof(host)) < 0)
        return;
    DIR *d = opendir(host);
    struct dirent *e;
    while (d && (e = readdir(d)) && nnames < MAXF)
    {
        const char *x = strrchr(e->d_name, '.');
        if (x && (!strcasecmp(x, ".ttf") || !strcasecmp(x, ".otf") || !strcasecmp(x, ".psf")))
            names[nnames++] = strdup(e->d_name);
    }
    if (d)
        closedir(d);
    qsort(names, (size_t)nnames, sizeof(char *), cmp);
}

static void split(const char *spec, char *name, size_t size, long *px)
{
    snprintf(name, size, "%s", spec);
    char *slash = strrchr(name, '/');
    if (slash && slash[1] >= '0' && slash[1] <= '9')
    {
        *px = atol(slash + 1);
        *slash = 0;
    }
    /* FONTS:x.ttf -> x.ttf */
    char *colon = strrchr(name, ':');
    if (colon)
        memmove(name, colon + 1, strlen(colon + 1) + 1);
}

static int index_of(const char *name)
{
    for (int i = 0; i < nnames; i++)
        if (!strcasecmp(names[i], name))
            return i;
    return 0;
}

/* a line of sample text in each font, under its list */
static void sample(struct AGadget *list, struct AGadget *size, int y)
{
    struct ARastPort *rp = &U->win->rp;
    rp->apen = PEN_BACKGROUND;
    aeth_rect_fill(rp, 16, y, U->win->Width - 17, y + 30);
    if (!nnames)
        return;
    char spec[600];
    snprintf(spec, sizeof(spec), "FONTS:%s/%ld", names[list->value], size->value);
    struct AFont *f = aeth_open_font(spec);
    if (!f)
        return;
    struct AFont *save = rp->font;
    rp->font = f;
    rp->apen = PEN_TEXT;
    rp->jam2 = 0;
    aeth_set_clip(rp, 16, y, U->win->Width - 17, y + 31);
    aeth_move(rp, 18, y + 2 + f->baseline);
    aeth_text(rp, "Zażółć gęślą jaźń 0123 AetherOS", -1);
    aeth_set_clip(rp, 0, 0, U->win->Width, U->win->Height);
    rp->font = save;
    aeth_close_font(f);
    aeth_refresh_window(U->win, 16, y, U->win->Width - 32, 31);
}

static int SY1, SY2;

static void samples(void)
{
    sample(g_sys, g_syssize, SY1);
    sample(g_scr, g_scrsize, SY2);
}

static void to_gadgets(struct prefsui *ui, struct aeth_prefs *p)
{
    char name[300];
    long px = 14;
    split(aeth_prefs_get(p, "system", "DejaVuSansMono.ttf/14"), name, sizeof(name), &px);
    g_sys->value = index_of(name);
    ag_set_value(ui->gl, g_syssize, px);
    px = 13;
    split(aeth_prefs_get(p, "screen", "DejaVuSans.ttf/13"), name, sizeof(name), &px);
    g_scr->value = index_of(name);
    ag_set_value(ui->gl, g_scrsize, px);
    /* the selection in view */
    g_sys->top = g_sys->value > 2 ? g_sys->value - 2 : 0;
    g_scr->top = g_scr->value > 2 ? g_scr->value - 2 : 0;
    samples();
}

static void from_gadgets(struct prefsui *ui, struct aeth_prefs *p)
{
    char v[400];
    if (!nnames)
        return;
    snprintf(v, sizeof(v), "%s/%ld", names[g_sys->value], g_syssize->value);
    aeth_prefs_set(p, "system", v);
    snprintf(v, sizeof(v), "%s/%ld", names[g_scr->value], g_scrsize->value);
    aeth_prefs_set(p, "screen", v);
    if (!p->comment)
        p->comment = strdup("; AetherOS: czcionka systemowa (Shell, tekst) i ekranowa (tytuły, menu)");
}

static void defaults(struct aeth_prefs *p)
{
    aeth_prefs_set(p, "system", "DejaVuSansMono.ttf/14");
    aeth_prefs_set(p, "screen", "DejaVuSans.ttf/13");
}

static void gadget(struct prefsui *ui, struct AGadEvent *ev)
{
    samples();
}

int main(void)
{
    struct prefsui ui = { 0 };
    U = &ui;
    ui.name = "font.prefs";
    ui.to_gadgets = to_gadgets;
    ui.from_gadgets = from_gadgets;
    ui.defaults = defaults;
    ui.gadget = gadget;
    list_fonts();
    if (prefs_open(&ui, "Font", 560, 400) < 0)
        return 20;
    struct AGadList *gl = ui.gl;
    int rowh = gl->font->height + 2, lh = 4 * rowh + 4;

    prefs_group(&ui, 8, 12, 544, lh + 62, "Czcionka systemowa (Shell, tekst)");
    g_sys = ag_add(gl, LISTVIEW_KIND, 16, 24, 380, lh, "", G_SYS);
    ag_set_labels(g_sys, (const char **)names, nnames);
    g_syssize = ag_add(gl, INTEGER_KIND, 470, 24, 60, 0, "Rozmiar", G_SYSSIZE);
    ag_set_range(g_syssize, 6, 48);
    SY1 = 24 + lh + 4;

    int y2 = 24 + lh + 70;
    prefs_group(&ui, 8, y2 - 12, 544, lh + 62, "Czcionka ekranu (tytuły, menu, gadżety)");
    g_scr = ag_add(gl, LISTVIEW_KIND, 16, y2, 380, lh, "", G_SCR);
    ag_set_labels(g_scr, (const char **)names, nnames);
    g_scrsize = ag_add(gl, INTEGER_KIND, 470, y2, 60, 0, "Rozmiar", G_SCRSIZE);
    ag_set_range(g_scrsize, 6, 48);
    SY2 = y2 + lh + 4;

    /* fonts change with the next start of the screen */
    struct ARastPort *rp = &ui.win->rp;
    rp->font = gl->font;
    rp->apen = 0x555555;
    aeth_move(rp, 12, ui.win->Height - ui.h - 16 - gl->font->height + gl->font->baseline);
    aeth_text(rp, "Nowe czcionki zadziałają po ponownym uruchomieniu systemu.", -1);
    return prefs_run(&ui);
}
