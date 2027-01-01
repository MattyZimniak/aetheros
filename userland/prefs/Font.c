/*
 * AetherOS SYS:Prefs/Font — the system font (Shell, text: fixed width) and the screen font (titles,
 * menus, gadgets): ENV:Sys/font.prefs. Fonts are the files in FONTS: (TrueType, OpenType, PSF).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 * The sample under each list is a widget class of its own: a subclass outside libaether.
 */
#include "prefsui.h"
#include <aether/dos.h>

#include <dirent.h>
#include <strings.h>

#define MAXF 128

static char *names[MAXF];
static int nnames;
static AWidget *sys, *syssize, *scr, *scrsize;

/* ---- the sample: a line of text in the chosen font */

typedef struct { AWidget base; AWidget *list, *size; } Sample;

static void sample_measure(AWidget *w, int *mw, int *mh) { *mw = 320; *mh = 34; }

static void sample_draw(AWidget *w, struct ARastPort *rp)
{
    Sample *s = (Sample *)w;
    rp->apen = PEN_RECESS;
    aeth_rect_fill(rp, w->x, w->y, w->x + w->w - 1, w->y + w->h - 1);
    aeth_bevel(rp, w->x, w->y, w->w, w->h, 1);
    long i = aw_get(s->list);
    if (i < 0 || i >= nnames)
        return;
    char spec[600];
    snprintf(spec, sizeof(spec), "FONTS:%s/%ld", names[i], aw_get(s->size));
    struct AFont *f = aeth_open_font(spec);
    if (!f)
        return;
    struct AFont *save = rp->font;
    int x0 = rp->cx0, y0 = rp->cy0, x1 = rp->cx1, y1 = rp->cy1;
    aeth_set_clip(rp, w->x + 2, w->y + 2, w->x + w->w - 2, w->y + w->h - 2);
    rp->font = f;
    rp->apen = PEN_TEXT;
    rp->jam2 = 0;
    aeth_move(rp, w->x + 6, w->y + (w->h - f->height) / 2 + f->baseline);
    aeth_text(rp, "Zażółć gęślą jaźń 0123 AetherOS", -1);
    rp->font = save;
    rp->cx0 = x0; rp->cy0 = y0; rp->cx1 = x1; rp->cy1 = y1;
    aeth_close_font(f);
}

static const AWClass sample_class = { "sample", NULL, sizeof(Sample), sample_measure, NULL, sample_draw,
                                      NULL, NULL, NULL, NULL, NULL, NULL, NULL };

static void redraw_sample(AWidget *src, long v, void *user)
{
    aw_redraw((AWidget *)user);
}

/* ---- the fonts */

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

static void to_widgets(struct prefsui *ui, struct aeth_prefs *p)
{
    char name[300];
    long px = 16;
    split(aeth_prefs_get(p, "system", "topaz_unicode_ks13_regular.ttf/16"), name, sizeof(name), &px);
    aw_set(sys, index_of(name));
    aw_set(syssize, px);
    px = 16;
    split(aeth_prefs_get(p, "screen", "topaz_unicode_ks13_regular.ttf/16"), name, sizeof(name), &px);
    aw_set(scr, index_of(name));
    aw_set(scrsize, px);
}

static void from_widgets(struct prefsui *ui, struct aeth_prefs *p)
{
    char v[400];
    if (!nnames)
        return;
    snprintf(v, sizeof(v), "%s/%ld", names[aw_get(sys)], aw_get(syssize));
    aeth_prefs_set(p, "system", v);
    snprintf(v, sizeof(v), "%s/%ld", names[aw_get(scr)], aw_get(scrsize));
    aeth_prefs_set(p, "screen", v);
    if (!p->comment)
        p->comment = strdup("; AetherOS: czcionka systemowa (Shell, tekst) i ekranowa (tytuły, menu)");
}

static void defaults(struct aeth_prefs *p)
{
    aeth_prefs_set(p, "system", "topaz_unicode_ks13_regular.ttf/16");
    aeth_prefs_set(p, "screen", "topaz_unicode_ks13_regular.ttf/16");
}

static AWidget *font_group(const char *title, AWidget **list, AWidget **size)
{
    *list = aw_list((const char **)names, nnames, 4);
    *size = aw_integer(6, 48, 13);
    AWidget *sample = aw_stretch(aw_new(&sample_class), 1, 0);
    ((Sample *)sample)->list = *list;
    ((Sample *)sample)->size = *size;
    aw_connect(*list, redraw_sample, sample);
    aw_connect(*size, redraw_sample, sample);
    return aw_group_title(aw_vgroup(0, aw_hgroup(0, *list, aw_labeled("Rozmiar", *size), NULL), sample, NULL), title);
}

int main(void)
{
    struct prefsui ui = { 0 };
    ui.name = "font.prefs";
    ui.to_widgets = to_widgets;
    ui.from_widgets = from_widgets;
    ui.defaults = defaults;
    list_fonts();
    AWidget *content = aw_vgroup(0,
        font_group("Czcionka systemowa (Shell, tekst)", &sys, &syssize),
        font_group("Czcionka ekranu (tytuły, menu, gadżety)", &scr, &scrsize),
        aw_label("Nowe czcionki zadziałają po ponownym uruchomieniu systemu."),
        NULL);
    if (prefs_open(&ui, "Font", content) < 0)
        return 20;
    return prefs_run(&ui);
}
