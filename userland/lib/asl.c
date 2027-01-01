/*
 * AetherOS libaether — asl.library requesters (file, font, screen mode) and the colour requester,
 * with the getfile / getfont / getscreenmode / getcolor gadgets of ReAction that open them
 * (see include/aether/reaction.h). The requesters are windows of widgets and wait for an answer,
 * as on AmigaOS 3.2.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/reaction.h>
#include <aether/dos.h>

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

uint32_t aw_hsv(double h, double s, double v);
void aw_rgb_hsv(uint32_t rgb, double *h, double *s, double *v);

enum { RQ_OK = 1000, RQ_VOLUMES, RQ_PARENT, RQ_CANCEL, RQ_LIST, RQ_DRAWER, RQ_FILE, RQ_PATTERN, RQ_SIZES, RQ_SIZE,
       RQ_WHEEL, RQ_BRIGHT, RQ_RED, RQ_GREEN, RQ_BLUE, RQ_HEX };

/* ------------------------------------------------------------------ paths */

static void join(char *out, size_t size, const char *dir, const char *name)
{
    size_t l = strlen(dir);
    if (!l || dir[l - 1] == ':' || dir[l - 1] == '/')
        snprintf(out, size, "%s%s", dir, name);
    else
        snprintf(out, size, "%s/%s", dir, name);
}

/* "Work:a/b" -> "Work:a" -> "Work:"; 0 when there is nothing above (show the volumes) */
static int parent_of(char *dir)
{
    char *sl = strrchr(dir, '/'), *co = strchr(dir, ':');
    if (sl)
    {
        *sl = 0;
        return 1;
    }
    if (co && co[1])
    {
        co[1] = 0;
        return 1;
    }
    return 0;
}

static int is_dir(const char *apath)
{
    char host[4096];
    struct stat st;
    return aeth_resolve(apath, 0, host, sizeof(host)) == 0 && stat(host, &st) == 0 && S_ISDIR(st.st_mode);
}

static void human_size(char *out, size_t size, long long b)
{
    snprintf(out, size, "%lld", b);
}

/* ------------------------------------------------------------------ the file requester */

typedef struct
{
    AWWindow *win;
    AWidget *list, *pattern, *drawer, *file;
    char dir[4096];
    int volumes, flags;
} FileReq;

struct ent { char name[256]; int drawer; long long size; };

static int ent_cmp(const void *a, const void *b)
{
    const struct ent *x = a, *y = b;
    if (x->drawer != y->drawer)
        return y->drawer - x->drawer;           /* drawers first */
    return strcasecmp(x->name, y->name);
}

struct devlist { struct ent *e; int n, cap; };

static int dev_cb(char kind, const char *name, const char *host, void *user)
{
    (void)host;
    struct devlist *d = user;
    for (int i = 0; i < d->n; i++)
        if (!strcasecmp(d->e[i].name, name))
            return 0;                           /* a multi-assign, once */
    if (d->n == d->cap)
    {
        d->cap = d->cap ? d->cap * 2 : 16;
        d->e = realloc(d->e, (size_t)d->cap * sizeof(struct ent));
    }
    snprintf(d->e[d->n].name, sizeof(d->e[d->n].name), "%s", name);
    d->e[d->n].drawer = kind == 'V' ? 2 : 1;    /* volumes before assigns */
    d->n++;
    return 0;
}

static void fr_fill(FileReq *r)
{
    aw_lb_clear(r->list);
    if (r->volumes)
    {
        struct devlist d = { 0 };
        aeth_devices(dev_cb, &d);
        qsort(d.e, (size_t)d.n, sizeof(struct ent), ent_cmp);
        for (int i = 0; i < d.n; i++)
        {
            char n[260];
            snprintf(n, sizeof(n), "%s:", d.e[i].name);
            const char *cells[2] = { n, d.e[i].drawer == 2 ? "Wolumin" : "Przydział" };
            aw_lb_add(r->list, cells, 0, AW_LB_EMPH);
        }
        free(d.e);
        aw_set_text(r->drawer, "");
        aw_redraw(r->list);
        return;
    }
    aw_set_text(r->drawer, r->dir);
    char host[4096];
    if (aeth_resolve(r->dir, 0, host, sizeof(host)) != 0)
        return;
    DIR *d = opendir(host);
    if (!d)
        return;
    const char *pat = r->pattern ? aw_get_text(r->pattern) : "";
    struct ent *e = NULL;
    int n = 0, cap = 0;
    struct dirent *de;
    while ((de = readdir(d)))
    {
        const char *nm = de->d_name;
        size_t l = strlen(nm);
        if (nm[0] == '.' || (l > 5 && !strcmp(nm + l - 5, ".info")))
            continue;
        char p[4608];
        struct stat st;
        snprintf(p, sizeof(p), "%s/%s", host, nm);
        if (stat(p, &st) != 0)
            continue;
        int dr = S_ISDIR(st.st_mode);
        if (!dr && (r->flags & AW_ASL_DRAWERS))
            continue;
        if (!dr && pat && pat[0] && !aeth_match(pat, nm))
            continue;
        if (n == cap)
        {
            cap = cap ? cap * 2 : 64;
            e = realloc(e, (size_t)cap * sizeof(struct ent));
        }
        snprintf(e[n].name, sizeof(e[n].name), "%s", nm);
        e[n].drawer = dr;
        e[n].size = st.st_size;
        n++;
    }
    closedir(d);
    qsort(e, (size_t)n, sizeof(struct ent), ent_cmp);
    for (int i = 0; i < n; i++)
    {
        char sz[32];
        human_size(sz, sizeof(sz), e[i].size);
        const char *cells[2] = { e[i].name, e[i].drawer ? "Szuflada" : sz };
        aw_lb_add(r->list, cells, 0, e[i].drawer ? AW_LB_EMPH : 0);
    }
    free(e);
    aw_redraw(r->list);
}

static void fr_go(FileReq *r, const char *dir)
{
    snprintf(r->dir, sizeof(r->dir), "%s", dir);
    r->volumes = 0;
    fr_fill(r);
}

static char *fr_result(FileReq *r)
{
    const char *f = r->file ? aw_get_text(r->file) : "";
    char out[4608];
    if (r->volumes && !f[0])
        return NULL;
    if (!f[0] || (r->flags & AW_ASL_DRAWERS))
        snprintf(out, sizeof(out), "%s", r->dir);
    else if (strchr(f, ':'))
        snprintf(out, sizeof(out), "%s", f);    /* a whole path typed in */
    else
        join(out, sizeof(out), r->dir, f);
    return strdup(out);
}

char *aw_request_file(const char *title, const char *initial, int flags)
{
    FileReq r = { .flags = flags };
    r.list = aw_id(aw_listbrowser(2, NULL, 12), RQ_LIST);
    aw_lb_column(r.list, 0, 3, 0);
    aw_lb_column(r.list, 1, 1, AW_LB_RIGHT);
    aw_min_size(r.list, 340, 0);
    if (flags & AW_ASL_PATTERN)
    {
        r.pattern = aw_id(aw_string("#?", 128), RQ_PATTERN);
        aw_labeled("Wzorzec", r.pattern);
    }
    r.drawer = aw_labeled("Szuflada", aw_id(aw_string("", 1024), RQ_DRAWER));
    if (!(flags & AW_ASL_DRAWERS))
        r.file = aw_labeled("Plik", aw_id(aw_string("", 255), RQ_FILE));
    AWidget *root = aw_vgroup(0, r.list, NULL);
    if (r.pattern)
        aw_add(root, r.pattern);
    aw_add(root, r.drawer);
    if (r.file)
        aw_add(root, r.file);
    aw_add(root, aw_hgroup(AW_EQUAL, aw_button((flags & AW_ASL_SAVE) ? "Zapisz" : "OK", RQ_OK), aw_button("Woluminy", RQ_VOLUMES),
                           aw_button("Nadrzędna", RQ_PARENT), aw_button("Anuluj", RQ_CANCEL), NULL));
    /* where to begin: the drawer of the initial path (its file in the file field) */
    if (initial && initial[0])
    {
        if (is_dir(initial))
            snprintf(r.dir, sizeof(r.dir), "%s", initial);
        else
        {
            snprintf(r.dir, sizeof(r.dir), "%s", initial);
            const char *base = initial;
            for (const char *p = initial; *p; p++)
                if (*p == '/' || *p == ':')
                    base = p + 1;
            if (r.file)
                aw_set_text(r.file, base);
            r.dir[base - initial] = 0;
            size_t l = strlen(r.dir);
            if (l && r.dir[l - 1] == '/')
                r.dir[l - 1] = 0;
        }
    }
    else
    {
        char cwd[4096];
        if (getcwd(cwd, sizeof(cwd)) && aeth_to_amiga(cwd, r.dir, sizeof(r.dir)) != 0)
            r.dir[0] = 0;
    }
    r.volumes = !r.dir[0];
    r.win = aw_window_open(title && title[0] ? title : ((flags & AW_ASL_DRAWERS) ? "Wybierz szufladę" : "Wybierz plik"),
                           root, AW_CLOSE | AW_SIZE);
    if (!r.win)
        return NULL;
    fr_fill(&r);
    char *res = NULL;
    AWEvent ev;
    for (int done = 0; !done && aw_window_wait(r.win, &ev);)
    {
        if (ev.kind == AWV_CLOSE)
            break;
        if (ev.kind != AWV_CHANGED)
            continue;
        switch (ev.id)
        {
        case RQ_LIST:
        {
            int row = (int)ev.value;
            const char *name = aw_lb_cell(r.list, row, 0);
            if (aw_lb_flags(r.list, row) & AW_LB_EMPH)
            {
                char nd[4608];
                if (r.volumes)
                    snprintf(nd, sizeof(nd), "%s", name);
                else
                    join(nd, sizeof(nd), r.dir, name);
                fr_go(&r, nd);
            }
            else if (r.file)
            {
                aw_set_text(r.file, name);
                if (ev.dbl)
                    res = fr_result(&r), done = 1;
            }
            break;
        }
        case RQ_DRAWER:
            fr_go(&r, aw_get_text(r.drawer));
            break;
        case RQ_PATTERN:
            fr_fill(&r);
            break;
        case RQ_FILE:
            if (ev.value == 1)
                res = fr_result(&r), done = 1;
            break;
        case RQ_OK:
            res = fr_result(&r);
            done = 1;
            break;
        case RQ_VOLUMES:
            r.volumes = 1;
            fr_fill(&r);
            break;
        case RQ_PARENT:
            if (r.volumes)
                break;
            if (parent_of(r.dir))
                fr_fill(&r);
            else
            {
                r.volumes = 1;
                fr_fill(&r);
            }
            break;
        case RQ_CANCEL:
            done = 1;
            break;
        }
    }
    aw_window_close(r.win);
    return res;
}

/* ------------------------------------------------------------------ the font requester */

typedef struct { AWidget base; char spec[512]; struct AFont *f; } Preview;

static void preview_measure(AWidget *w, int *mw, int *mh) { (void)w; *mw = 300; *mh = 56; }

static void preview_draw(AWidget *w, struct ARastPort *rp)
{
    Preview *p = (Preview *)w;
    rp->apen = PEN_RECESS;
    aeth_rect_fill(rp, w->x, w->y, w->x + w->w - 1, w->y + w->h - 1);
    aeth_bevel(rp, w->x, w->y, w->w, w->h, 1);
    if (!p->f)
        return;
    struct AFont *old = rp->font;
    int cx1 = rp->cx1, cy1 = rp->cy1, cx0 = rp->cx0, cy0 = rp->cy0;
    aeth_set_clip(rp, w->x + 2, w->y + 2, w->x + w->w - 2, w->y + w->h - 2);
    rp->font = p->f;
    rp->apen = PEN_TEXT;
    aeth_move(rp, w->x + 8, w->y + (w->h - p->f->height) / 2 + p->f->baseline);
    aeth_text(rp, "AaBbCc Zażółć gęślą jaźń 0123", -1);
    rp->font = old;
    rp->cx0 = cx0; rp->cy0 = cy0; rp->cx1 = cx1; rp->cy1 = cy1;
}

static void preview_destroy(AWidget *w)
{
    Preview *p = (Preview *)w;
    if (p->f)
        aeth_close_font(p->f);
}

static const AWClass preview_class = { "fontpreview", NULL, sizeof(Preview), preview_measure, NULL, preview_draw,
                                       NULL, NULL, NULL, NULL, preview_destroy, NULL, NULL };

static void preview_set(AWidget *w, const char *spec)
{
    Preview *p = (Preview *)w;
    if (p->f)
        aeth_close_font(p->f);
    snprintf(p->spec, sizeof(p->spec), "%s", spec);
    p->f = aeth_open_font(spec);
    aw_redraw(w);
}

static const char *font_sizes[] = { "8", "10", "11", "12", "13", "14", "16", "18", "20", "24", "28", "32", "36", "48" };

static int font_file(const char *n)
{
    size_t l = strlen(n);
    return l > 4 && (!strcasecmp(n + l - 4, ".ttf") || !strcasecmp(n + l - 4, ".otf") || !strcasecmp(n + l - 4, ".psf"));
}

static int name_cmp(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }

char *aw_request_font(const char *title, const char *initial)
{
    AWidget *list = aw_id(aw_listbrowser(1, NULL, 10), RQ_LIST);
    aw_min_size(list, 280, 0);
    AWidget *sizes = aw_id(aw_listbrowser(1, NULL, 10), RQ_SIZES);
    aw_min_size(sizes, 60, 0);
    AWidget *size = aw_id(aw_integer(4, 200, 16), RQ_SIZE);
    AWidget *prev = aw_new(&preview_class);
    prev->hstretch = 1;
    AWidget *root = aw_vgroup(0,
        aw_hgroup(0, list, aw_vgroup(0, sizes, size, NULL), NULL),
        prev,
        aw_hgroup(AW_EQUAL, aw_button("OK", RQ_OK), aw_space(), aw_button("Anuluj", RQ_CANCEL), NULL),
        NULL);
    /* the fonts in FONTS: */
    char host[4096], **names = NULL;
    int n = 0;
    if (aeth_resolve("FONTS:", 0, host, sizeof(host)) == 0)
    {
        DIR *d = opendir(host);
        struct dirent *de;
        while (d && (de = readdir(d)))
            if (font_file(de->d_name))
            {
                names = realloc(names, (size_t)(n + 1) * sizeof(char *));
                names[n++] = strdup(de->d_name);
            }
        if (d)
            closedir(d);
    }
    qsort(names, (size_t)n, sizeof(char *), name_cmp);
    int cur = -1, cursize = 16;
    char want[512] = "";
    if (initial && !strncasecmp(initial, "FONTS:", 6))
    {
        snprintf(want, sizeof(want), "%s", initial + 6);
        char *sl = strrchr(want, '/');
        if (sl)
        {
            cursize = atoi(sl + 1) > 0 ? atoi(sl + 1) : 16;
            *sl = 0;
        }
    }
    for (int i = 0; i < n; i++)
    {
        char shown[256];
        snprintf(shown, sizeof(shown), "%s", names[i]);
        char *dot = strrchr(shown, '.');
        if (dot) *dot = 0;
        const char *c[1] = { shown };
        aw_lb_add(list, c, 0, 0);
        if (!strcasecmp(names[i], want))
            cur = i;
    }
    for (size_t i = 0; i < sizeof(font_sizes) / sizeof(*font_sizes); i++)
    {
        const char *c[1] = { font_sizes[i] };
        aw_lb_add(sizes, c, 0, 0);
        if (atoi(font_sizes[i]) == cursize)
            aw_set(sizes, (long)i);
    }
    aw_set(size, cursize);
    AWWindow *win = aw_window_open(title && title[0] ? title : "Wybierz czcionkę", root, AW_CLOSE | AW_SIZE);
    char *res = NULL;
    if (!win)
        goto out;
    char spec[600];
#define UPDATE() do { if (cur >= 0) { snprintf(spec, sizeof(spec), "FONTS:%s/%ld", names[cur], aw_get(size)); preview_set(prev, spec); } } while (0)
    if (cur >= 0)
        aw_set(list, cur);
    UPDATE();
    AWEvent ev;
    for (int done = 0; !done && aw_window_wait(win, &ev);)
    {
        if (ev.kind == AWV_CLOSE)
            break;
        if (ev.kind != AWV_CHANGED)
            continue;
        switch (ev.id)
        {
        case RQ_LIST:
            cur = (int)ev.value;
            UPDATE();
            if (ev.dbl)
                res = strdup(spec), done = 1;
            break;
        case RQ_SIZES:
            aw_set(size, atoi(aw_lb_cell(sizes, (int)ev.value, 0)));
            UPDATE();
            break;
        case RQ_SIZE:
            UPDATE();
            break;
        case RQ_OK:
            if (cur >= 0)
                res = strdup(spec);
            done = 1;
            break;
        case RQ_CANCEL:
            done = 1;
            break;
        }
    }
#undef UPDATE
    aw_window_close(win);
out:
    for (int i = 0; i < n; i++)
        free(names[i]);
    free(names);
    return res;
}

/* ------------------------------------------------------------------ the screen mode requester */

char *aw_request_screenmode(const char *title, const char *initial)
{
    AWidget *list = aw_id(aw_listbrowser(2, NULL, 10), RQ_LIST);
    aw_lb_column(list, 0, 2, 0);
    aw_lb_column(list, 1, 1, AW_LB_RIGHT);
    aw_min_size(list, 300, 0);
    AWidget *info = aw_text("");
    AWidget *root = aw_vgroup(0, list, aw_labeled("Tryb", info),
        aw_hgroup(AW_EQUAL, aw_button("OK", RQ_OK), aw_space(), aw_button("Anuluj", RQ_CANCEL), NULL), NULL);
    /* the modes of the monitor (aether-display writes them), else the current size */
    char path[600], modes[64][32];
    int n = 0, cur = -1;
    snprintf(path, sizeof(path), "%s/screenmodes", aeth_rundir());
    FILE *f = fopen(path, "r");
    char ln[256];
    while (f && n < 64 && fgets(ln, sizeof(ln), f))
    {
        int w, h;
        unsigned hz;
        if (sscanf(ln, "%d %d %u", &w, &h, &hz) != 3)
            continue;
        snprintf(modes[n], sizeof(modes[n]), "%dx%d@%u", w, h, hz);
        if ((initial && !strcmp(initial, modes[n])) || (!initial && strchr(ln, '*')))
            cur = n;
        n++;
    }
    if (f)
        fclose(f);
    if (!n)
    {
        int w, h;
        aeth_screen_size(&w, &h);
        snprintf(modes[n++], sizeof(modes[0]), "%dx%d@60", w, h);
        cur = 0;
    }
    for (int i = 0; i < n; i++)
    {
        int w = 0, h = 0;
        unsigned hz = 0;
        sscanf(modes[i], "%dx%d@%u", &w, &h, &hz);
        char a[64], b[32];
        snprintf(a, sizeof(a), "%d × %d", w, h);
        snprintf(b, sizeof(b), "%u Hz", hz);
        const char *c[2] = { a, b };
        aw_lb_add(list, c, 0, 0);
    }
    AWWindow *win = aw_window_open(title && title[0] ? title : "Wybierz tryb ekranu", root, AW_CLOSE | AW_SIZE);
    if (!win)
        return NULL;
    if (cur >= 0)
    {
        aw_set(list, cur);
        aw_set_text(info, modes[cur]);
    }
    char *res = NULL;
    AWEvent ev;
    for (int done = 0; !done && aw_window_wait(win, &ev);)
    {
        if (ev.kind == AWV_CLOSE)
            break;
        if (ev.kind != AWV_CHANGED)
            continue;
        if (ev.id == RQ_LIST)
        {
            cur = (int)ev.value;
            aw_set_text(info, modes[cur]);
            if (ev.dbl)
                res = strdup(modes[cur]), done = 1;
        }
        else if (ev.id == RQ_OK)
        {
            if (cur >= 0)
                res = strdup(modes[cur]);
            done = 1;
        }
        else if (ev.id == RQ_CANCEL)
            done = 1;
    }
    aw_window_close(win);
    return res;
}

/* ------------------------------------------------------------------ the colour requester */

typedef struct { AWidget base; uint32_t rgb; } Swatch;

static void swatch_measure(AWidget *w, int *mw, int *mh) { (void)w; *mw = 40; *mh = aw_font()->height + 6; }

static void swatch_draw(AWidget *w, struct ARastPort *rp)
{
    rp->apen = ((Swatch *)w)->rgb;
    aeth_rect_fill(rp, w->x + 2, w->y + 2, w->x + w->w - 3, w->y + w->h - 3);
    aeth_bevel(rp, w->x, w->y, w->w, w->h, 1);
}

static void swatch_set(AWidget *w, long v) { ((Swatch *)w)->rgb = (uint32_t)v & 0xFFFFFF; }
static long swatch_get(AWidget *w) { return ((Swatch *)w)->rgb; }

static const AWClass swatch_class = { "swatch", NULL, sizeof(Swatch), swatch_measure, NULL, swatch_draw,
                                      NULL, swatch_set, swatch_get, NULL, NULL, NULL, NULL };

int aw_request_colour(const char *title, uint32_t initial, uint32_t *out)
{
    double h, s, v;
    aw_rgb_hsv(initial, &h, &s, &v);
    AWidget *wheel = aw_id(aw_colorwheel(initial), RQ_WHEEL);
    aw_min_size(wheel, 160, 160);
    AWidget *bright = aw_id(aw_gradientslider(0, aw_hsv(h, s, 1), 0x000000, 255, 255 - (long)(v * 255 + .5)), RQ_BRIGHT);
    AWidget *red = aw_id(aw_slider(0, 255, (initial >> 16) & 255), RQ_RED);
    AWidget *green = aw_id(aw_slider(0, 255, (initial >> 8) & 255), RQ_GREEN);
    AWidget *blue = aw_id(aw_slider(0, 255, initial & 255), RQ_BLUE);
    AWidget *hex = aw_id(aw_string("", 7), RQ_HEX);
    AWidget *sw = aw_new(&swatch_class);
    sw->hstretch = 1;
    swatch_set(sw, (long)initial);
    AWidget *root = aw_vgroup(0,
        aw_hgroup(0, wheel, bright, NULL),
        aw_labeled("Czerwony", red), aw_labeled("Zielony", green), aw_labeled("Niebieski", blue),
        aw_labeled("Kolor", aw_hgroup(0, aw_min_size(hex, 90, 0), sw, NULL)),
        aw_hgroup(AW_EQUAL, aw_button("OK", RQ_OK), aw_space(), aw_button("Anuluj", RQ_CANCEL), NULL),
        NULL);
    AWWindow *win = aw_window_open(title && title[0] ? title : "Wybierz kolor", root, AW_CLOSE);
    if (!win)
        return 0;
    uint32_t rgb = initial & 0xFFFFFF;
    char hx[16];
    snprintf(hx, sizeof(hx), "%06X", rgb);
    aw_set_text(hex, hx);
    int ok = 0;
    AWEvent ev;
    for (int done = 0; !done && aw_window_wait(win, &ev);)
    {
        if (ev.kind == AWV_CLOSE)
            break;
        if (ev.kind != AWV_CHANGED)
            continue;
        int from_rgb = 0;
        switch (ev.id)
        {
        case RQ_WHEEL:
        case RQ_BRIGHT:
        {
            double hh, ss, vv;
            aw_rgb_hsv((uint32_t)aw_get(wheel), &hh, &ss, &vv);
            rgb = aw_hsv(hh, ss, (255 - aw_get(bright)) / 255.0);
            aw_gradientslider_colours(bright, aw_hsv(hh, ss, 1), 0x000000);
            break;
        }
        case RQ_RED: case RQ_GREEN: case RQ_BLUE:
            rgb = ((uint32_t)aw_get(red) << 16) | ((uint32_t)aw_get(green) << 8) | (uint32_t)aw_get(blue);
            from_rgb = 1;
            break;
        case RQ_HEX:
            rgb = (uint32_t)strtoul(aw_get_text(hex), NULL, 16) & 0xFFFFFF;
            from_rgb = 1;
            break;
        case RQ_OK:
            ok = done = 1;
            continue;
        case RQ_CANCEL:
            done = 1;
            continue;
        }
        /* everything follows the colour */
        if (from_rgb)
        {
            double hh, ss, vv;
            aw_rgb_hsv(rgb, &hh, &ss, &vv);
            aw_set(wheel, (long)aw_hsv(hh, ss, 1));
            aw_set(bright, 255 - (long)(vv * 255 + .5));
            aw_gradientslider_colours(bright, aw_hsv(hh, ss, 1), 0x000000);
        }
        if (ev.id != RQ_RED) aw_set(red, (rgb >> 16) & 255);
        if (ev.id != RQ_GREEN) aw_set(green, (rgb >> 8) & 255);
        if (ev.id != RQ_BLUE) aw_set(blue, rgb & 255);
        if (ev.id != RQ_HEX)
        {
            snprintf(hx, sizeof(hx), "%06X", rgb);
            aw_set_text(hex, hx);
        }
        aw_set(sw, (long)rgb);
    }
    aw_window_close(win);
    if (ok && out)
        *out = rgb;
    return ok;
}

/* ------------------------------------------------------------------ get*.gadget */

enum { GET_FILE, GET_FONT, GET_MODE, GET_COLOUR };

typedef struct { AWidget base; int kind, flags, pressed; char *title, *value; uint32_t rgb; } Get;

static int get_bw(AWidget *w) { return w->h + 6; }

static void get_measure(AWidget *w, int *mw, int *mh)
{
    Get *g = (Get *)w;
    *mh = aw_font()->height + 6;
    *mw = (g->kind == GET_COLOUR ? 48 : 180) + *mh + 6;
}

static void get_draw(AWidget *w, struct ARastPort *rp)
{
    Get *g = (Get *)w;
    int bw = get_bw(w), tw = w->w - bw;
    rp->apen = PEN_RECESS;
    aeth_rect_fill(rp, w->x, w->y, w->x + tw - 1, w->y + w->h - 1);
    aeth_bevel(rp, w->x, w->y, tw, w->h, 1);
    if (g->kind == GET_COLOUR)
    {
        rp->apen = g->rgb;
        aeth_rect_fill(rp, w->x + 3, w->y + 3, w->x + tw - 4, w->y + w->h - 4);
    }
    else
    {
        struct AFont *f = aw_font();
        int cx1 = rp->cx1;
        if (rp->cx1 > w->x + tw - 3) rp->cx1 = w->x + tw - 3;
        rp->apen = w->disabled ? PEN_GHOST : PEN_TEXT;
        aeth_move(rp, w->x + 6, w->y + (w->h - f->height) / 2 + f->baseline);
        aeth_text(rp, g->value ? g->value : "", -1);
        rp->cx1 = cx1;
    }
    /* the button: the ASL pop-up glyphs of 3.2 */
    int bx = w->x + tw;
    rp->apen = g->pressed ? PEN_PRESSED : PEN_BUTTON;
    aeth_rect_fill(rp, bx, w->y, bx + bw - 1, w->y + w->h - 1);
    aeth_bevel(rp, bx, w->y, bw, w->h, g->pressed);
    uint32_t c = w->disabled ? PEN_GHOST : g->pressed ? PEN_HIGHLIGHT : PEN_TEXT;
    int cx = bx + bw / 2, cy = w->y + w->h / 2, s = w->h / 2 - 3;
    rp->apen = c;
    switch (g->kind)
    {
    case GET_FILE:
        if (g->flags & AW_ASL_DRAWERS)
        {
            aeth_move(rp, cx - s, cy - s / 2); aeth_draw(rp, cx - s / 3, cy - s / 2); aeth_draw(rp, cx, cy - s / 4);
            aeth_draw(rp, cx + s, cy - s / 4); aeth_draw(rp, cx + s, cy + s); aeth_draw(rp, cx - s, cy + s);
            aeth_draw(rp, cx - s, cy - s / 2);
        }
        else
        {
            aeth_move(rp, cx - s / 2, cy - s); aeth_draw(rp, cx + s / 4, cy - s); aeth_draw(rp, cx + s / 2, cy - s / 2);
            aeth_draw(rp, cx + s / 2, cy + s); aeth_draw(rp, cx - s / 2, cy + s); aeth_draw(rp, cx - s / 2, cy - s);
        }
        break;
    case GET_FONT:
    {
        struct AFont *f = aw_font();
        int tl = aeth_text_length(f, "Aa", -1);
        aeth_move(rp, cx - tl / 2, w->y + (w->h - f->height) / 2 + f->baseline);
        aeth_text(rp, "Aa", -1);
        break;
    }
    case GET_MODE:
        aeth_move(rp, cx - s, cy - s); aeth_draw(rp, cx + s, cy - s); aeth_draw(rp, cx + s, cy + s / 2);
        aeth_draw(rp, cx - s, cy + s / 2); aeth_draw(rp, cx - s, cy - s);
        aeth_move(rp, cx - s / 2, cy + s); aeth_draw(rp, cx + s / 2, cy + s);
        break;
    case GET_COLOUR:
        for (int k = 0; k < 3; k++)
        {
            static const uint32_t cc[3] = { 0xD94141, 0x6E9E6E, 0x3B6EA5 };
            rp->apen = w->disabled ? PEN_GHOST : cc[k];
            aeth_rect_fill(rp, cx - s + k * (2 * s / 3 + 1), cy - s / 2, cx - s + k * (2 * s / 3 + 1) + 2 * s / 3 - 1, cy + s / 2);
        }
        break;
    }
}

static void get_open(Get *g)
{
    char *r = NULL;
    switch (g->kind)
    {
    case GET_FILE: r = aw_request_file(g->title, g->value, g->flags); break;
    case GET_FONT: r = aw_request_font(g->title, g->value); break;
    case GET_MODE: r = aw_request_screenmode(g->title, g->value); break;
    case GET_COLOUR:
    {
        uint32_t c;
        if (aw_request_colour(g->title, g->rgb, &c))
        {
            g->rgb = c;
            aw_redraw(&g->base);
            aw_changed(&g->base, (long)c);
        }
        return;
    }
    }
    if (r)
    {
        free(g->value);
        g->value = r;
        aw_redraw(&g->base);
        aw_changed(&g->base, 1);
    }
}

static int get_input(AWidget *w, const AWInput *in)
{
    Get *g = (Get *)w;
    int bx = w->x + w->w - get_bw(w), on = in->x >= bx && in->x < w->x + w->w && in->y >= w->y && in->y < w->y + w->h;
    int was = g->pressed;
    if (in->type == AWE_DOWN)
        g->pressed = on || g->kind == GET_COLOUR;
    else if (in->type == AWE_MOVE)
        g->pressed = was && (on || g->kind == GET_COLOUR);
    else if (in->type == AWE_UP)
    {
        int go = g->pressed && (on || (g->kind == GET_COLOUR && in->x >= w->x && in->x < w->x + w->w &&
                                                 in->y >= w->y && in->y < w->y + w->h));
        g->pressed = 0;
        aw_redraw(w);
        if (go)
            get_open(g);
        return 1;
    }
    if (g->pressed != was)
        aw_redraw(w);
    return 1;
}

static void get_text(AWidget *w, const char *t)
{
    Get *g = (Get *)w;
    free(g->value);
    g->value = strdup(t ? t : "");
}

static const char *get_gettext(AWidget *w) { Get *g = (Get *)w; return g->value ? g->value : ""; }
static void get_set(AWidget *w, long v) { ((Get *)w)->rgb = (uint32_t)v & 0xFFFFFF; }
static long get_get(AWidget *w) { return ((Get *)w)->rgb; }

static void get_destroy(AWidget *w)
{
    Get *g = (Get *)w;
    free(g->title);
    free(g->value);
}

static const AWClass getfile_class = { "getfile", NULL, sizeof(Get), get_measure, NULL, get_draw, get_input,
                                       NULL, NULL, NULL, get_destroy, get_text, get_gettext };
static const AWClass getfont_class = { "getfont", &getfile_class, sizeof(Get), NULL, NULL, NULL, NULL,
                                       NULL, NULL, NULL, NULL, NULL, NULL };
static const AWClass getmode_class = { "getscreenmode", &getfile_class, sizeof(Get), NULL, NULL, NULL, NULL,
                                       NULL, NULL, NULL, NULL, NULL, NULL };
static const AWClass getcolor_class = { "getcolor", &getfile_class, sizeof(Get), NULL, NULL, NULL, NULL,
                                        get_set, get_get, NULL, NULL, NULL, NULL };

static AWidget *new_get(const AWClass *cls, int kind, const char *title, const char *value, int flags)
{
    Get *g = (Get *)aw_new(cls);
    g->kind = kind;
    g->flags = flags;
    g->title = strdup(title ? title : "");
    g->value = strdup(value ? value : "");
    g->base.hstretch = kind != GET_COLOUR;
    return &g->base;
}

AWidget *aw_getfile(const char *title, const char *path, int flags) { return new_get(&getfile_class, GET_FILE, title, path, flags); }
AWidget *aw_getfont(const char *title, const char *spec) { return new_get(&getfont_class, GET_FONT, title, spec, 0); }
AWidget *aw_getscreenmode(const char *title, const char *mode) { return new_get(&getmode_class, GET_MODE, title, mode, 0); }

AWidget *aw_getcolor(const char *title, uint32_t rgb)
{
    AWidget *w = new_get(&getcolor_class, GET_COLOUR, title, "", 0);
    ((Get *)w)->rgb = rgb & 0xFFFFFF;
    return w;
}
