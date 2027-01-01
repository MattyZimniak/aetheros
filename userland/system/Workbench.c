/*
 * AetherOS SYS:System/Workbench — the Workbench: volume icons on the screen's backdrop, drawer
 * windows with icons (or a list by name), opening, starting programs, the Workbench menus.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 * Started by C:LoadWB from the Startup-Sequence. Drawers follow changes on disk by themselves
 * (inotify). Icons and default tools come from the file types (DEVS:DataTypes/filetypes, as
 * DataTypes and DefIcons): text, image, music, archive ...; NAME.info (a PNG) is planned for later.
 */
#define _GNU_SOURCE
#include <aether/dos.h>
#include <aether/filetype.h>
#include <aether/iconimage.h>
#include <aether/amigaicon.h>
#include <aether/appimage.h>
#include <aether/gadtools.h>
#include <aether/intuition.h>

#include <dirent.h>
#include <ftw.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { I_DISK, I_RAM, I_DRAWER, I_TOOL, I_PROJECT };

#define ICON_W   48
#define ICON_H   36
#define CELL_W   100
#define MAXWIN   32

struct icon
{
    char   name[256];
    char   host[AETHER_PATH_MAX];
    int    kind;
    int    x, y;               /* the cell's top left, in the window's content */
    int    selected;
    off_t  size;
    time_t mtime;
    mode_t mode;
    struct aeth_filetype ft;   /* what the file is: its icon and default tool */
    const struct aeth_iconimg *pic;   /* a picture from NAME.info (GlowIcons, classic, PNG) or an AppImage, else drawn */
    int32_t snap_x, snap_y;           /* the snapshot position from NAME.info, NO_ICON_POSITION when none */
    char deftool[256];                /* a project's default tool from NAME.info */
    int trash;                        /* a Trashcan drawer (its icon's type WBGARBAGE) */
    int leftout;                      /* on the Workbench by Leave Out: its line in the volume's .backdrop */
    char bdline[300];
    char vroot[AETHER_PATH_MAX];      /* ... and that volume's root */
};

struct wbwin
{
    struct AWindow *w;
    int    backdrop;
    char   host[AETHER_PATH_MAX];   /* the directory shown */
    char   apath[AETHER_PATH_MAX];  /* its Amiga name: Work:Projekty */
    struct icon *icons;
    int    n;
    int    scroll, content_h;
    int    scroll_x, content_w;     /* horizontal: icons placed beyond the window's width */
    int    show_all, by_name;
    int    wd;                      /* inotify */
    int    cleaned;                 /* Clean Up: snapshot positions ignored until the next Snapshot */
    int    cw, ih;                  /* the grid: cell width, the tallest picture */
    int    sort;                    /* the list view by: 0 name, 1 date, 2 size, 3 type */
};

static struct wbwin *wins[MAXWIN];
static struct AFont *font;
static int ino = -1;
static int sw, sh;
static uint32_t last_s, last_m;
static struct icon *last_icon;

/* ------------------------------------------------------------------ pictures
 * True-colour icons, two images each (normal, selected): NAME.info as DualPNG, else an AppImage's
 * own picture. Kept by path, size and time, so a refresh decodes nothing again. */

struct piccache
{
    char path[AETHER_PATH_MAX];
    time_t mtime, info_mtime;
    off_t size;
    int ok;
    struct aeth_iconimg img;
    int32_t sx, sy;
    char tool[256];
    int type;                         /* the icon's do_Type (WBGARBAGE: a Trashcan) */
};
static struct piccache *pics;
static int npics;

static struct piccache *picture_for(const char *path, const char *info, const struct stat *st, int appimage)
{
    struct stat ist;
    int has_info = stat(info, &ist) == 0 && ist.st_size > 8;
    if (!has_info && !appimage)
        return NULL;
    time_t im = has_info ? ist.st_mtime : 0;
    for (int i = 0; i < npics; i++)
        if (!strcmp(pics[i].path, path))
        {
            if (pics[i].mtime == st->st_mtime && pics[i].size == st->st_size && pics[i].info_mtime == im)
                return &pics[i];
            aeth_icon_free(&pics[i].img);
            pics[i] = pics[--npics];
            break;
        }
    if (npics % 64 == 0)
    {
        struct piccache *n = realloc(pics, (size_t)(npics + 64) * sizeof(*pics));
        if (!n)
            return NULL;
        pics = n;
    }
    struct piccache *c = &pics[npics++];
    memset(c, 0, sizeof(*c));
    snprintf(c->path, sizeof(c->path), "%s", path);
    c->mtime = st->st_mtime;
    c->size = st->st_size;
    c->info_mtime = im;
    c->sx = c->sy = NO_ICON_POSITION;
    if (has_info)
    {
        /* the Amiga's own icon: pictures, position, default tool */
        struct aeth_diskobject dob;
        if (aeth_diskobject_read(info, &dob) == 0)
        {
            c->ok = aeth_icon_from_diskobject(&dob, 0, 0, &c->img) == 0;
            c->sx = dob.x;
            c->sy = dob.y;
            c->type = dob.type;
            if (dob.default_tool)
                snprintf(c->tool, sizeof(c->tool), "%s", dob.default_tool);
            aeth_diskobject_free(&dob);
        }
        else
            c->ok = aeth_icon_from_info(info, 0, 0, &c->img) == 0;   /* PNG icons */
    }
    if (!c->ok && appimage)
        c->ok = aeth_icon_from_appimage(path, 46, 46, &c->img) == 0;
    return c;
}

static int sys_path(const char *apath, char *host, size_t len);

/* DefIcons: the icon of a file or volume without one of its own, ENV:Sys/def_NAME.info */
struct defpic { char name[32]; time_t mtime; int ok; struct aeth_iconimg img; };
static struct defpic defpics[24];

static const struct aeth_iconimg *default_picture(const char *name)
{
    char apath[64], host[AETHER_PATH_MAX];
    snprintf(apath, sizeof(apath), "ENV:Sys/def_%s.info", name);
    struct stat st;
    int have = sys_path(apath, host, sizeof(host)) == 0 && stat(host, &st) == 0;
    for (int i = 0; i < 24; i++)
    {
        struct defpic *d = &defpics[i];
        if (d->name[0] && strcmp(d->name, name))
            continue;
        if (d->name[0] && have && d->mtime == st.st_mtime)
            return d->ok ? &d->img : NULL;
        /* new, or changed in ENV:Sys */
        aeth_icon_free(&d->img);
        snprintf(d->name, sizeof(d->name), "%s", name);
        d->mtime = have ? st.st_mtime : 0;
        d->ok = 0;
        struct aeth_diskobject dob;
        if (have && aeth_diskobject_read(host, &dob) == 0)
        {
            d->ok = aeth_icon_from_diskobject(&dob, 0, 0, &d->img) == 0;
            aeth_diskobject_free(&dob);
        }
        return d->ok ? &d->img : NULL;
    }
    return NULL;
}

/* which default icon: by kind, projects by their file type's group */
static const struct aeth_iconimg *default_for(const struct icon *ic)
{
    switch (ic->kind)
    {
    case I_DISK: return default_picture("disk");
    case I_RAM: return default_picture("ram");
    case I_DRAWER: return default_picture(ic->trash ? "trashcan" : "drawer");
    case I_TOOL: return default_picture("tool");
    default: break;
    }
    const char *n = ic->ft.group == FTG_TEXT || ic->ft.group == FTG_DOCUMENT || ic->ft.group == FTG_SCRIPT ? "text" :
                    ic->ft.group == FTG_IMAGE ? "picture" :
                    ic->ft.group == FTG_SOUND || ic->ft.group == FTG_MUSIC ? "music" :
                    ic->ft.group == FTG_ARCHIVE || ic->ft.group == FTG_DISK ? "archive" : "project";
    const struct aeth_iconimg *p = default_picture(n);
    return p ? p : default_picture("project");
}

/* ------------------------------------------------------------------ menus */

enum
{
    M_EXEC = 1, M_REDRAW, M_UPDATEALL, M_ABOUT, M_QUIT,
    M_NEWDRAWER, M_PARENT, M_CLOSE, M_UPDATE, M_SELALL, M_CLEANUP, M_SHOW_ICONS, M_SHOW_ALL, M_VIEW_ICON, M_VIEW_NAME,
    M_OPEN, M_EDIT, M_COPY, M_RENAME, M_INFO, M_DELETE,
    M_SHELL, M_PREFS,
    M_SNAPSHOT, M_UNSNAPSHOT, M_SNAP_WINDOW, M_SNAP_ALL,
    M_BACKDROP, M_LASTMSG, M_RESIZEFIT, M_VIEW_DATE, M_VIEW_SIZE, M_VIEW_TYPE,
    M_LEAVEOUT, M_PUTAWAY, M_FORMAT, M_EMPTYTRASH, M_RESETWB,
};
#define UD(x) ((void *)(intptr_t)(x))

static const struct ANewMenu wbmenu[] = {
    /* the menus of Workbench 3.2, in its order */
    { NM_TITLE, "Workbench", NULL, 0, 0, NULL },
    { NM_ITEM, "Tło", "B", CHECKIT | MENUTOGGLE | CHECKED, 0, UD(M_BACKDROP) },
    { NM_ITEM, "Wykonaj polecenie…", "E", 0, 0, UD(M_EXEC) },
    { NM_ITEM, "Odśwież wszystko", NULL, 0, 0, UD(M_REDRAW) },
    { NM_ITEM, "Uaktualnij wszystko", NULL, 0, 0, UD(M_UPDATEALL) },
    { NM_ITEM, "Ostatni komunikat", NULL, 0, 0, UD(M_LASTMSG) },
    { NM_ITEM, "O systemie…", "?", 0, 0, UD(M_ABOUT) },
    { NM_ITEM, "Zakończ…", "Q", 0, 0, UD(M_QUIT) },
    { NM_TITLE, "Okno", NULL, 0, 0, NULL },
    { NM_ITEM, "Nowa szuflada…", "N", 0, 0, UD(M_NEWDRAWER) },
    { NM_ITEM, "Otwórz nadrzędną", NULL, 0, 0, UD(M_PARENT) },
    { NM_ITEM, "Zamknij", "K", 0, 0, UD(M_CLOSE) },
    { NM_ITEM, "Uaktualnij", NULL, 0, 0, UD(M_UPDATE) },
    { NM_ITEM, "Zaznacz zawartość", "A", 0, 0, UD(M_SELALL) },
    { NM_ITEM, "Uporządkuj", ".", 0, 0, UD(M_CLEANUP) },
    { NM_ITEM, "Dopasuj rozmiar", NULL, 0, 0, UD(M_RESIZEFIT) },
    { NM_ITEM, "Zapamiętaj położenie", NULL, 0, 0, NULL },
    { NM_SUB, "Okno", NULL, 0, 0, UD(M_SNAP_WINDOW) },
    { NM_SUB, "Wszystko", NULL, 0, 0, UD(M_SNAP_ALL) },
    { NM_ITEM, "Pokaż", NULL, 0, 0, NULL },
    { NM_SUB, "Tylko ikony", NULL, CHECKIT, 2, UD(M_SHOW_ICONS) },
    { NM_SUB, "Wszystkie pliki", NULL, CHECKIT | CHECKED, 1, UD(M_SHOW_ALL) },
    { NM_ITEM, "Widok według", NULL, 0, 0, NULL },
    { NM_SUB, "Ikon", NULL, CHECKIT | CHECKED, 0x1E, UD(M_VIEW_ICON) },
    { NM_SUB, "Nazwy", NULL, CHECKIT, 0x1D, UD(M_VIEW_NAME) },
    { NM_SUB, "Daty", NULL, CHECKIT, 0x1B, UD(M_VIEW_DATE) },
    { NM_SUB, "Rozmiaru", NULL, CHECKIT, 0x17, UD(M_VIEW_SIZE) },
    { NM_SUB, "Typu", NULL, CHECKIT, 0x0F, UD(M_VIEW_TYPE) },
    { NM_TITLE, "Ikony", NULL, 0, 0, NULL },
    { NM_ITEM, "Otwórz", "O", 0, 0, UD(M_OPEN) },
    { NM_ITEM, "Kopiuj", "C", 0, 0, UD(M_COPY) },
    { NM_ITEM, "Zmień nazwę…", "R", 0, 0, UD(M_RENAME) },
    { NM_ITEM, "Informacje…", "I", 0, 0, UD(M_INFO) },
    { NM_ITEM, "Zapamiętaj położenie", "S", 0, 0, UD(M_SNAPSHOT) },
    { NM_ITEM, "Zapomnij położenie", "U", 0, 0, UD(M_UNSNAPSHOT) },
    { NM_ITEM, "Zostaw na pulpicie", "L", 0, 0, UD(M_LEAVEOUT) },
    { NM_ITEM, "Odłóż", "P", 0, 0, UD(M_PUTAWAY) },
    { NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
    { NM_ITEM, "Usuń…", "D", 0, 0, UD(M_DELETE) },
    { NM_ITEM, "Formatuj dysk…", NULL, NM_ITEMDISABLED, 0, UD(M_FORMAT) },
    { NM_ITEM, "Opróżnij kosz", NULL, 0, 0, UD(M_EMPTYTRASH) },
    { NM_TITLE, "Narzędzia", NULL, 0, 0, NULL },
    { NM_ITEM, "Resetuj Workbench", NULL, 0, 0, UD(M_RESETWB) },
    { NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
    { NM_ITEM, "Nowy Shell", NULL, 0, 0, UD(M_SHELL) },
    { NM_ITEM, "Ustawienia (Prefs)", NULL, 0, 0, UD(M_PREFS) },
    { NM_END, NULL, NULL, 0, 0, NULL },
};

/* ------------------------------------------------------------------ icon images */

static void box(struct ARastPort *rp, int x0, int y0, int x1, int y1, uint32_t fillc)
{
    rp->apen = fillc;
    aeth_rect_fill(rp, x0, y0, x1, y1);
    rp->apen = PEN_SHADOW;
    aeth_move(rp, x0, y0); aeth_draw(rp, x1, y0); aeth_draw(rp, x1, y1); aeth_draw(rp, x0, y1); aeth_draw(rp, x0, y0);
}

static void draw_image(struct ARastPort *rp, int kind, int x, int y);

static void line(struct ARastPort *rp, int x0, int y0, int x1, int y1, uint32_t c)
{
    rp->apen = c;
    aeth_move(rp, x0, y0);
    aeth_draw(rp, x1, y1);
}

/* a project icon by its file type's group */
static void draw_project(struct ARastPort *rp, int group, int x, int y)
{
    switch (group)
    {
    case FTG_IMAGE:
        /* a framed picture: sky, sun, hills */
        box(rp, x + 6, y + 6, x + 41, y + 31, 0x88AADD);
        rp->apen = 0xFFDD55;
        aeth_rect_fill(rp, x + 30, y + 10, x + 35, y + 14);
        rp->apen = 0x449944;
        for (int k = 0; k < 14; k++)
        {
            aeth_move(rp, x + 7 + k, y + 30 - k);
            aeth_draw(rp, x + 7 + k, y + 30);
            aeth_move(rp, x + 34 - k, y + 30 - k / 2);
            aeth_draw(rp, x + 34 - k, y + 30);
        }
        break;
    case FTG_SOUND:
    case FTG_MUSIC:
    {
        /* a sheet with a note */
        box(rp, x + 10, y + 3, x + 37, y + 33, PEN_PAPER);
        uint32_t c = group == FTG_MUSIC ? PEN_FILL : PEN_SHADOW;
        rp->apen = c;
        aeth_rect_fill(rp, x + 16, y + 22, x + 21, y + 27);
        aeth_rect_fill(rp, x + 26, y + 19, x + 31, y + 24);
        aeth_rect_fill(rp, x + 20, y + 9, x + 21, y + 24);
        aeth_rect_fill(rp, x + 30, y + 6, x + 31, y + 21);
        aeth_rect_fill(rp, x + 20, y + 7, x + 31, y + 9);
        break;
    }
    case FTG_VIDEO:
        /* a film strip */
        box(rp, x + 6, y + 8, x + 41, y + 29, 0x222222);
        for (int k = 0; k < 6; k++)
        {
            rp->apen = PEN_PAPER;
            aeth_rect_fill(rp, x + 8 + k * 6, y + 10, x + 10 + k * 6, y + 11);
            aeth_rect_fill(rp, x + 8 + k * 6, y + 26, x + 10 + k * 6, y + 27);
        }
        box(rp, x + 10, y + 14, x + 37, y + 23, 0x88AADD);
        break;
    case FTG_ARCHIVE:
        /* a box with a strap */
        box(rp, x + 6, y + 12, x + 41, y + 32, 0xC89A5A);
        box(rp, x + 4, y + 7, x + 43, y + 13, 0xB08040);
        box(rp, x + 21, y + 7, x + 26, y + 32, 0x664422);
        break;
    case FTG_DISK:
        /* a floppy disk */
        box(rp, x + 8, y + 4, x + 39, y + 33, 0x333333);
        box(rp, x + 14, y + 4, x + 32, y + 14, 0xCCCCCC);
        rp->apen = 0x333333;
        aeth_rect_fill(rp, x + 26, y + 6, x + 29, y + 12);
        box(rp, x + 12, y + 19, x + 35, y + 33, PEN_PAPER);
        break;
    case FTG_FONT:
        box(rp, x + 10, y + 3, x + 37, y + 33, PEN_PAPER);
        line(rp, x + 14, y + 28, x + 20, y + 10, PEN_SHADOW);
        line(rp, x + 20, y + 10, x + 26, y + 28, PEN_SHADOW);
        line(rp, x + 16, y + 22, x + 24, y + 22, PEN_SHADOW);
        rp->apen = PEN_FILL;
        aeth_rect_fill(rp, x + 28, y + 20, x + 33, y + 28);
        break;
    case FTG_SCRIPT:
        /* a sheet with a prompt */
        box(rp, x + 10, y + 3, x + 37, y + 33, 0xFFFFDD);
        line(rp, x + 14, y + 10, x + 18, y + 13, PEN_SHADOW);
        line(rp, x + 18, y + 13, x + 14, y + 16, PEN_SHADOW);
        for (int k = 0; k < 3; k++)
            line(rp, x + 14, y + 21 + k * 4, x + 33 - k * 5, y + 21 + k * 4, 0x888888);
        break;
    case FTG_DOCUMENT:
        draw_image(rp, I_PROJECT, x, y);
        rp->apen = 0xCC3333;
        aeth_rect_fill(rp, x + 13, y + 4, x + 29, y + 9);
        break;
    case FTG_OTHER:
        /* binary: a blank sheet */
        box(rp, x + 12, y + 3, x + 36, y + 33, PEN_PAPER);
        line(rp, x + 16, y + 9, x + 32, y + 9, 0xAAAAAA);
        break;
    default:
        draw_image(rp, I_PROJECT, x, y);
        break;
    }
}

static void draw_image(struct ARastPort *rp, int kind, int x, int y)
{
    switch (kind)
    {
    case I_DISK:
        /* a hard disk: a grey case, a dark front strip, a blue light */
        box(rp, x + 4, y + 10, x + 43, y + 30, PEN_BACKGROUND);
        aeth_bevel(rp, x + 5, y + 11, 38, 19, 0);
        box(rp, x + 4, y + 24, x + 43, y + 30, 0x666666);
        rp->apen = PEN_FILL;
        aeth_rect_fill(rp, x + 34, y + 26, x + 39, y + 28);
        rp->apen = PEN_PAPER;
        aeth_move(rp, x + 8, y + 27); aeth_draw(rp, x + 28, y + 27);
        break;
    case I_RAM:
        /* a memory chip with pins */
        box(rp, x + 8, y + 10, x + 39, y + 27, 0x222222);
        rp->apen = PEN_SHADOW;
        for (int k = 0; k < 7; k++)
        {
            aeth_rect_fill(rp, x + 10 + k * 4, y + 6, x + 11 + k * 4, y + 9);
            aeth_rect_fill(rp, x + 10 + k * 4, y + 28, x + 11 + k * 4, y + 31);
        }
        rp->apen = PEN_FILL;
        aeth_rect_fill(rp, x + 12, y + 14, x + 16, y + 18);
        break;
    case I_DRAWER:
        /* the 3.x drawer: a cabinet with a blue drawer front and a white handle */
        box(rp, x + 4, y + 6, x + 43, y + 32, PEN_BACKGROUND);
        aeth_bevel(rp, x + 5, y + 7, 38, 25, 0);
        box(rp, x + 9, y + 12, x + 38, y + 27, PEN_FILL);
        box(rp, x + 19, y + 17, x + 28, y + 20, PEN_PAPER);
        break;
    case I_TOOL:
        /* a program: a little window with a blue title bar */
        box(rp, x + 6, y + 6, x + 41, y + 31, PEN_PAPER);
        box(rp, x + 6, y + 6, x + 41, y + 12, PEN_FILL);
        box(rp, x + 6, y + 6, x + 11, y + 12, PEN_PAPER);
        rp->apen = PEN_SHADOW;
        aeth_move(rp, x + 11, y + 18); aeth_draw(rp, x + 16, y + 21); aeth_draw(rp, x + 11, y + 24);
        aeth_move(rp, x + 19, y + 25); aeth_draw(rp, x + 30, y + 25);
        break;
    default:
        /* a project: a sheet with a folded corner and lines */
        rp->apen = PEN_PAPER;
        aeth_rect_fill(rp, x + 12, y + 3, x + 30, y + 33);
        aeth_rect_fill(rp, x + 30, y + 10, x + 36, y + 33);
        rp->apen = PEN_SHADOW;
        aeth_move(rp, x + 12, y + 3); aeth_draw(rp, x + 30, y + 3); aeth_draw(rp, x + 36, y + 9);
        aeth_draw(rp, x + 36, y + 33); aeth_draw(rp, x + 12, y + 33); aeth_draw(rp, x + 12, y + 3);
        aeth_move(rp, x + 30, y + 3); aeth_draw(rp, x + 30, y + 9); aeth_draw(rp, x + 36, y + 9);
        rp->apen = 0x888888;
        for (int k = 0; k < 5; k++)
        {
            aeth_move(rp, x + 15, y + 14 + k * 4);
            aeth_draw(rp, x + 33, y + 14 + k * 4);
        }
        break;
    }
}

static void complement(struct ARastPort *rp, int x0, int y0, int x1, int y1)
{
    for (int y = y0; y <= y1; y++)
    {
        if (y < rp->cy0 || y >= rp->cy1)
            continue;
        for (int x = x0; x <= x1; x++)
            if (x >= rp->cx0 && x < rp->cx1)
                rp->pixels[(size_t)y * rp->stride + x] ^= 0xFFFFFF;
    }
}

/* ------------------------------------------------------------------ contents */

static int sort_by;                     /* for cmp_icons: the window's View By */
static int cmp_icons(const void *a, const void *b)
{
    const struct icon *x = a, *y = b;
    int dx = x->kind == I_DRAWER, dy = y->kind == I_DRAWER;
    if (dx != dy)
        return dy - dx;
    if (sort_by == 1 && x->mtime != y->mtime)
        return x->mtime > y->mtime ? -1 : 1;           /* newest first */
    if (sort_by == 2 && x->size != y->size)
        return x->size > y->size ? -1 : 1;             /* biggest first */
    if (sort_by == 3)
    {
        int t = strcasecmp(x->ft.desc, y->ft.desc);
        if (t)
            return t;
    }
    return strcasecmp(x->name, y->name);
}

/* icons keep their own size, as on the Amiga; drawn ones are ICON_W×ICON_H */
static int icon_w(const struct icon *ic) { return ic->pic ? ic->pic->w : ICON_W; }
static int icon_h(const struct icon *ic) { return ic->pic ? ic->pic->h : ICON_H; }

static int cell_w(const struct wbwin *ww) { return ww && ww->cw ? ww->cw : CELL_W; }
static int cell_h(const struct wbwin *ww)
{
    return (ww && ww->ih ? ww->ih : ICON_H) + font->height + 10;
}

static int row_h(void)
{
    return font->height + 2;
}

static void layout(struct wbwin *ww)
{
    int W = ww->w->Width;
    ww->cw = CELL_W;
    ww->ih = ICON_H;
    for (int i = 0; i < ww->n; i++)
    {
        if (icon_w(&ww->icons[i]) + 8 > ww->cw)
            ww->cw = icon_w(&ww->icons[i]) + 8;
        if (icon_h(&ww->icons[i]) > ww->ih)
            ww->ih = icon_h(&ww->icons[i]);
    }
    if (ww->by_name)
    {
        for (int i = 0; i < ww->n; i++)
        {
            ww->icons[i].x = 0;
            ww->icons[i].y = 4 + i * row_h();
        }
        ww->content_h = 8 + ww->n * row_h();
        return;
    }
    if (ww->backdrop)
    {
        /* volumes in a column at the left, from the top, as Workbench places them */
        int col = 0, row = 0, rows = (ww->w->Height - 8) / cell_h(ww);
        if (rows < 1) rows = 1;
        for (int i = 0; i < ww->n; i++)
        {
            ww->icons[i].x = 8 + col * ww->cw;
            ww->icons[i].y = 8 + row * cell_h(ww);
            if (++row >= rows) { row = 0; col++; }
        }
        ww->content_h = ww->w->Height;
        return;
    }
    /* snapshot icons where they were left; the others in the free cells, row by row */
    int cols = (W - 8) / ww->cw;
    if (cols < 1) cols = 1;
    int bottom = 0, cell = 0;
    for (int i = 0; i < ww->n; i++)
    {
        struct icon *ic = &ww->icons[i];
        if (ic->snap_x == NO_ICON_POSITION || ic->snap_y == NO_ICON_POSITION || ww->cleaned)
            continue;
        ic->x = ic->snap_x;
        ic->y = ic->snap_y;
        if (ic->y + cell_h(ww) > bottom)
            bottom = ic->y + cell_h(ww);
    }
    for (int i = 0; i < ww->n; i++)
    {
        struct icon *ic = &ww->icons[i];
        if (!(ic->snap_x == NO_ICON_POSITION || ic->snap_y == NO_ICON_POSITION || ww->cleaned))
            continue;
        for (;; cell++)
        {
            int x = 8 + (cell % cols) * ww->cw, y = 6 + (cell / cols) * cell_h(ww), free_ = 1;
            for (int k = 0; k < ww->n && free_; k++)
            {
                struct icon *o = &ww->icons[k];
                if (o->snap_x == NO_ICON_POSITION || o->snap_y == NO_ICON_POSITION || ww->cleaned)
                    continue;
                free_ = !(o->x < x + ww->cw && x < o->x + ww->cw && o->y < y + cell_h(ww) && y < o->y + cell_h(ww));
            }
            if (free_)
            {
                ic->x = x;
                ic->y = y;
                cell++;
                break;
            }
        }
        if (ic->y + cell_h(ww) > bottom)
            bottom = ic->y + cell_h(ww);
    }
    ww->content_h = bottom + 6;
    int right = 0;
    for (int i = 0; i < ww->n; i++)
        if (ww->icons[i].x + ww->cw > right)
            right = ww->icons[i].x + ww->cw;
    ww->content_w = right + 8;
}

static int add_icon(struct wbwin *ww, const char *name, const char *host, int kind)
{
    ww->icons = realloc(ww->icons, (size_t)(ww->n + 1) * sizeof(struct icon));
    struct icon *ic = &ww->icons[ww->n++];
    memset(ic, 0, sizeof(*ic));
    snprintf(ic->name, sizeof(ic->name), "%s", name);
    snprintf(ic->host, sizeof(ic->host), "%s", host);
    ic->kind = kind;
    ic->snap_x = ic->snap_y = NO_ICON_POSITION;
    struct stat st;
    if (stat(host, &st) == 0)
    {
        ic->size = st.st_size;
        ic->mtime = st.st_mtime;
        ic->mode = st.st_mode;
    }
    return 0;
}

static int add_volume(char kind, const char *name, const char *host, void *user)
{
    if (kind != 'V')
        return 0;
    struct wbwin *ww = user;
    add_icon(ww, name, host, !strcasecmp(name, "Ram Disk") || !strcasecmp(name, "RAM") ? I_RAM : I_DISK);
    /* the volume's own Disk.info, else the default one */
    struct icon *ic = &ww->icons[ww->n - 1];
    char info[AETHER_PATH_MAX + 16];
    snprintf(info, sizeof(info), "%s/Disk.info", host);
    struct stat st;
    struct piccache *pc = stat(host, &st) == 0 ? picture_for(host, info, &st, 0) : NULL;
    ic->pic = pc && pc->ok ? &pc->img : default_for(ic);
    if (pc)
    {
        ic->snap_x = pc->sx;
        ic->snap_y = pc->sy;
    }
    return 0;
}

/* volumes: System first, Ram Disk last, the rest by name */
static int vol_rank(const struct icon *i)
{
    return !strcasecmp(i->name, "System") ? 0 : i->kind == I_RAM ? 2 : 1;
}

static int cmp_volumes(const void *a, const void *b)
{
    const struct icon *x = a, *y = b;
    int d = vol_rank(x) - vol_rank(y);
    return d ? d : strcasecmp(x->name, y->name);
}

static int hidden(const char *n)
{
    return !strcmp(n, ".") || !strcmp(n, "..") || !strcmp(n, "lost+found") || !strcmp(n, ".backdrop") ||
           (strlen(n) > 5 && !strcasecmp(n + strlen(n) - 5, ".info"));
}

/* ---- Leave Out: the volume's .backdrop, one line per icon left out on the Workbench (":Dir/Name") */
static int sys_path(const char *apath, char *host, size_t len);

/* the volume root and the .backdrop line of a file shown in a window */
static int leftout_line(const struct wbwin *ww, const struct icon *ic, char *root, size_t rlen, char *line, size_t llen)
{
    const char *colon = strchr(ww->apath, ':');
    if (!colon)
        return -1;
    char vol[300];
    snprintf(vol, sizeof(vol), "%.*s:", (int)(colon - ww->apath), ww->apath);
    if (sys_path(vol, root, rlen) < 0)
        return -1;
    const char *rest = colon + 1;
    snprintf(line, llen, ":%s%s%s", rest, *rest ? "/" : "", ic->name);
    return 0;
}

static int backdrop_has(const char *root, const char *line)
{
    char p[AETHER_PATH_MAX + 16], l[320];
    snprintf(p, sizeof(p), "%s/.backdrop", root);
    FILE *f = fopen(p, "r");
    int found = 0;
    while (f && !found && fgets(l, sizeof(l), f))
    {
        l[strcspn(l, "\r\n")] = 0;
        found = !strcasecmp(l, line);
    }
    if (f)
        fclose(f);
    return found;
}

/* add (put = 0) or remove (put = 1) a line */
static int backdrop_edit(const char *root, const char *line, int put)
{
    char p[AETHER_PATH_MAX + 16], tmp[AETHER_PATH_MAX + 32], l[320];
    snprintf(p, sizeof(p), "%s/.backdrop", root);
    snprintf(tmp, sizeof(tmp), "%s/.backdrop.new", root);
    FILE *in = fopen(p, "r"), *out = fopen(tmp, "w");
    if (!out)
    {
        if (in)
            fclose(in);
        return -1;
    }
    while (in && fgets(l, sizeof(l), in))
    {
        l[strcspn(l, "\r\n")] = 0;
        if (l[0] && strcasecmp(l, line))
            fprintf(out, "%s\n", l);
    }
    if (!put)
        fprintf(out, "%s\n", line);
    if (in)
        fclose(in);
    int rc = fclose(out) == 0 && rename(tmp, p) == 0 ? 0 : -1;
    if (rc)
        unlink(tmp);
    return rc;
}

static const struct aeth_iconimg *default_for(const struct icon *ic);
static struct piccache *picture_for(const char *path, const char *info, const struct stat *st, int appimage);

/* on the Workbench: the icons left out on each volume */
static void add_leftouts(struct wbwin *ww)
{
    int nvol = ww->n;
    for (int v = 0; v < nvol; v++)
    {
        char root[AETHER_PATH_MAX], p[AETHER_PATH_MAX + 16], l[320];
        snprintf(root, sizeof(root), "%s", ww->icons[v].host);
        snprintf(p, sizeof(p), "%s/.backdrop", root);
        FILE *f = fopen(p, "r");
        while (f && fgets(l, sizeof(l), f))
        {
            l[strcspn(l, "\r\n")] = 0;
            if (l[0] != ':' || strstr(l, ".."))
                continue;
            char host[AETHER_PATH_MAX];
            snprintf(host, sizeof(host), "%s/%s", root, l + 1);
            struct stat st;
            if (stat(host, &st) < 0)
                continue;
            struct aeth_filetype ft;
            aeth_filetype(host, &ft);
            int appimage = !strcmp(ft.name, "appimage");
            int kind = S_ISDIR(st.st_mode) ? I_DRAWER : appimage || ((st.st_mode & 0111) && ft.group == FTG_PROGRAM) ? I_TOOL : I_PROJECT;
            const char *base = strrchr(l, '/') ? strrchr(l, '/') + 1 : l + 1;
            if (add_icon(ww, base, host, kind) < 0)
                continue;
            struct icon *ic = &ww->icons[ww->n - 1];
            ic->ft = ft;
            ic->leftout = 1;
            snprintf(ic->bdline, sizeof(ic->bdline), "%s", l);
            snprintf(ic->vroot, sizeof(ic->vroot), "%s", root);
            char info[AETHER_PATH_MAX + 8];
            snprintf(info, sizeof(info), "%s.info", host);
            struct piccache *pc = picture_for(host, info, &st, appimage);
            if (pc)
            {
                ic->pic = pc->ok ? &pc->img : NULL;
                ic->trash = pc->type == WBGARBAGE;
                ic->snap_x = pc->sx;
                ic->snap_y = pc->sy;
                snprintf(ic->deftool, sizeof(ic->deftool), "%s", pc->tool);
            }
            if (!ic->pic)
                ic->pic = default_for(ic);
        }
        if (f)
            fclose(f);
    }
}

static void scan(struct wbwin *ww)
{
    /* keep the selection over a rescan */
    char **sel = NULL;
    int nsel = 0;
    for (int i = 0; i < ww->n; i++)
        if (ww->icons[i].selected)
        {
            sel = realloc(sel, (size_t)(nsel + 1) * sizeof(char *));
            sel[nsel++] = strdup(ww->icons[i].name);
        }
    free(ww->icons);
    ww->icons = NULL;
    ww->n = 0;
    if (ww->backdrop)
    {
        aeth_devices(add_volume, ww);
        qsort(ww->icons, (size_t)ww->n, sizeof(struct icon), cmp_volumes);
        add_leftouts(ww);
    }
    else
    {
        char vroot[AETHER_PATH_MAX], vol[300];
        const char *colon = strchr(ww->apath, ':'), *vrest = colon ? colon + 1 : "";
        int vroot_ok = 0;
        if (colon)
        {
            snprintf(vol, sizeof(vol), "%.*s:", (int)(colon - ww->apath), ww->apath);
            vroot_ok = sys_path(vol, vroot, sizeof(vroot)) == 0;
        }
        DIR *d = opendir(ww->host);
        struct dirent *e;
        while (d && (e = readdir(d)))
        {
            if (hidden(e->d_name) || (!ww->show_all && e->d_name[0] == '.'))
                continue;
            if (vroot_ok)
            {
                /* left out on the Workbench: not shown here */
                char l[320];
                snprintf(l, sizeof(l), ":%s%s%s", vrest, *vrest ? "/" : "", e->d_name);
                if (backdrop_has(vroot, l))
                    continue;
            }
            char p[AETHER_PATH_MAX];
            snprintf(p, sizeof(p), "%s/%s", ww->host, e->d_name);
            struct stat st;
            if (stat(p, &st) < 0)
                continue;
            struct aeth_filetype ft;
            aeth_filetype(p, &ft);
            /* programs that run here: Linux programs with the execute bit; Amiga hunks are projects
             * (for the 68k emulator later) */
            int appimage = !strcmp(ft.name, "appimage");
            int kind = S_ISDIR(st.st_mode) ? I_DRAWER :
                       appimage ? I_TOOL :
                       ((st.st_mode & 0111) && (ft.group == FTG_PROGRAM || ft.group == FTG_SCRIPT) && strcmp(ft.name, "hunk")) ? I_TOOL :
                       I_PROJECT;
            char info[AETHER_PATH_MAX + 8];
            snprintf(info, sizeof(info), "%s.info", p);
            /* only icons: those with NAME.info, drawers, and AppImages (they bring their own picture) */
            if (!ww->show_all && kind != I_DRAWER && !appimage && access(info, F_OK))
                continue;
            add_icon(ww, e->d_name, p, kind);
            ww->icons[ww->n - 1].ft = ft;
            struct icon *ni = &ww->icons[ww->n - 1];
            struct piccache *pc = picture_for(p, info, &st, appimage);
            ni->snap_x = ni->snap_y = NO_ICON_POSITION;
            if (pc)
            {
                ni->pic = pc->ok ? &pc->img : NULL;
                ni->snap_x = pc->sx;
                ni->snap_y = pc->sy;
                snprintf(ni->deftool, sizeof(ni->deftool), "%s", pc->tool);
                ni->trash = pc->type == WBGARBAGE && kind == I_DRAWER;
            }
            if (!ni->pic)
                ni->pic = default_for(ni);
        }
        if (d)
            closedir(d);
        sort_by = ww->by_name ? ww->sort : 0;
        qsort(ww->icons, (size_t)ww->n, sizeof(struct icon), cmp_icons);
    }
    for (int i = 0; i < ww->n; i++)
        for (int k = 0; k < nsel; k++)
            if (!strcmp(ww->icons[i].name, sel[k]))
                ww->icons[i].selected = 1;
    for (int k = 0; k < nsel; k++)
        free(sel[k]);
    free(sel);
    last_icon = NULL;
    layout(ww);
}

static int root_windowed;          /* Backdrop off: the Workbench in a window */

/* the lasso: a rectangle dragged over empty space selects the icons it touches (content coordinates) */
static struct { int active; struct wbwin *ww; int x0, y0, x1, y1; } lasso;

/* ------------------------------------------------------------------ drawing */

static void fit_label(const char *name, int maxw, char *out, size_t size)
{
    snprintf(out, size, "%s", name);
    if (aeth_text_length(font, out, -1) <= maxw)
        return;
    /* shorten with an ellipsis, by whole characters */
    size_t l = strlen(out);
    while (l > 0)
    {
        do l--; while (l > 0 && ((unsigned char)out[l] & 0xC0) == 0x80);
        out[l] = 0;
        char t[300];
        snprintf(t, sizeof(t), "%s…", out);
        if (aeth_text_length(font, t, -1) <= maxw)
        {
            snprintf(out, size, "%s", t);
            return;
        }
    }
}

static void draw_icon(struct wbwin *ww, struct icon *ic)
{
    struct ARastPort *rp = &ww->w->rp;
    int y = ic->y - ww->scroll;
    if (ww->by_name)
    {
        char date[16], tm[16], prot[10], size[32];
        aeth_date(ic->mtime, NULL, date, tm);
        aeth_protection(ic->mode, prot);
        if (ic->kind == I_DRAWER)
            snprintf(size, sizeof(size), "Szuflada");
        else
            snprintf(size, sizeof(size), "%lld", (long long)ic->size);
        rp->apen = ic->selected ? PEN_FILL : PEN_BACKGROUND;
        aeth_rect_fill(rp, 2, y, ww->w->Width - 3, y + row_h() - 1);
        rp->apen = ic->selected ? PEN_FILLTEXT : PEN_TEXT;
        rp->jam2 = 0;
        /* columns from the right: date and time, protection, size; the name gets the rest */
        int W = ww->w->Width, base = y + 1 + font->baseline;
        char when[40];
        snprintf(when, sizeof(when), "%s %s", date, tm);
        int date_x = W - 10 - aeth_text_length(font, "29-Dec-26 16:27:17", -1);
        int prot_x = date_x - 12 - aeth_text_length(font, "----rwed", -1);
        int size_r = prot_x - 14;
        int name_w = size_r - aeth_text_length(font, "Szuflada", -1) - 22;
        int full = name_w >= 80;
        if (!full)
            name_w = W - 16;
        char label[300];
        fit_label(ic->name, name_w, label, sizeof(label));
        aeth_move(rp, 8, base);
        aeth_text(rp, label, -1);
        if (full)
        {
            aeth_move(rp, size_r - aeth_text_length(font, size, -1), base);
            aeth_text(rp, size, -1);
            aeth_move(rp, prot_x, base);
            aeth_text(rp, prot, -1);
            aeth_move(rp, date_x, base);
            aeth_text(rp, when, -1);
        }
        return;
    }
    int iw = icon_w(ic), ih = icon_h(ic), cw = cell_w(ww);
    /* pictures sit on the row's bottom line, labels in one line under them */
    int ix = ic->x + (cw - iw) / 2;
    y += ww->ih > ih ? ww->ih - ih : 0;
    if (ic->pic)
        aeth_icon_draw(rp, ic->pic, ic->selected, ix, y);   /* the second image when selected */
    else
    {
        if (ic->kind == I_PROJECT)
            draw_project(rp, ic->ft.group, ix, y);
        else
            draw_image(rp, ic->kind, ix, y);
        if (ic->selected)
            complement(rp, ix, y, ix + iw - 1, y + ih - 1);
    }
    char label[300];
    fit_label(ic->name, cw - 6, label, sizeof(label));
    int tw = aeth_text_length(font, label, -1);
    int tx = ic->x + (cw - tw) / 2, ty = y + ih + 3;
    /* labels on the backdrop: white with a black shadow would be MagicWB; 3.x draws them plain */
    if (ic->selected)
    {
        rp->apen = PEN_LIGHT;                /* the label on the lamp's red */
        aeth_rect_fill(rp, tx - 2, ty, tx + tw + 1, ty + font->height);
    }
    rp->apen = ic->selected ? PEN_FILLTEXT : PEN_TEXT;
    rp->jam2 = 0;
    aeth_move(rp, tx, ty + font->baseline);
    aeth_text(rp, label, -1);
}

static void redraw(struct wbwin *ww)
{
    struct ARastPort *rp = &ww->w->rp;
    rp->font = font;
    aeth_set_clip(rp, 0, 0, ww->w->Width, ww->w->Height);
    int maxs = ww->content_h - ww->w->Height;
    if (ww->scroll > maxs) ww->scroll = maxs > 0 ? maxs : 0;
    if (ww->scroll < 0) ww->scroll = 0;
    int maxx = ww->content_w - ww->w->Width;
    if (ww->by_name || ww->scroll_x > maxx) ww->scroll_x = maxx > 0 && !ww->by_name ? maxx : 0;
    if (ww->scroll_x < 0) ww->scroll_x = 0;
    /* the desk warm black, drawers graphite */
    if (ww->backdrop)
    {
        rp->apen = PEN_DESKTOP;
        aeth_rect_fill(rp, 0, 0, ww->w->Width - 1, ww->w->Height - 1);
    }
    else
    {
        rp->apen = PEN_BACKGROUND;
        aeth_rect_fill(rp, 0, 0, ww->w->Width - 1, ww->w->Height - 1);
    }
    for (int i = 0; i < ww->n; i++)
    {
        struct icon *ic = &ww->icons[i];
        int y = ic->y - ww->scroll, x = ic->x - ww->scroll_x;
        if (y + cell_h(ww) >= 0 && y < ww->w->Height && x + ww->cw >= 0 && x < ww->w->Width)
        {
            ic->x = x;                      /* drawn where the scrolled window shows it */
            draw_icon(ww, ic);
            ic->x = x + ww->scroll_x;
        }
    }
    if (lasso.active && lasso.ww == ww)
    {
        /* dashed, in the safelight */
        int x0 = (lasso.x0 < lasso.x1 ? lasso.x0 : lasso.x1) - ww->scroll_x, x1 = (lasso.x0 < lasso.x1 ? lasso.x1 : lasso.x0) - ww->scroll_x;
        int y0 = (lasso.y0 < lasso.y1 ? lasso.y0 : lasso.y1) - ww->scroll, y1 = (lasso.y0 < lasso.y1 ? lasso.y1 : lasso.y0) - ww->scroll;
        rp->apen = PEN_FILL;
        for (int x = x0; x <= x1; x++)
            if (((x - x0) / 3) % 2 == 0)
            {
                aeth_write_pixel(rp, x, y0);
                aeth_write_pixel(rp, x, y1);
            }
        for (int y = y0; y <= y1; y++)
            if (((y - y0) / 3) % 2 == 0)
            {
                aeth_write_pixel(rp, x0, y);
                aeth_write_pixel(rp, x1, y);
            }
    }
    /* the border scrollers: how much there is and which part shows */
    if (!ww->backdrop || root_windowed)
    {
        aeth_set_scroller(ww->w, 0, ww->content_h, ww->w->Height, ww->scroll);
        aeth_set_scroller(ww->w, 1, ww->by_name ? ww->w->Width : ww->content_w, ww->w->Width, ww->scroll_x);
    }
    aeth_refresh_window(ww->w, 0, 0, 0, 0);
}

/* the screen title: free memory, as Workbench shows it */
/* a number with its digits grouped by threes, as locale.library prints it (Polish: spaces) */
static void grouped(unsigned long long v, char *out, size_t len)
{
    char d[32];
    snprintf(d, sizeof(d), "%llu", v);
    size_t n = strlen(d), o = 0;
    for (size_t i = 0; i < n && o + 2 < len; i++)
    {
        if (i && (n - i) % 3 == 0)
            out[o++] = ' ';
        out[o++] = d[i];
    }
    out[o] = 0;
}

/* the Workbench screen's title, as 3.2 writes it: the release and the free memory in bytes */
static void screen_title(void)
{
    static char release[64];
    if (!release[0])
    {
        char host[AETHER_PATH_MAX];
        FILE *v = sys_path("S:Version", host, sizeof(host)) == 0 ? fopen(host, "r") : NULL;
        char line[64] = "";
        if (v && fgets(line, sizeof(line), v))
            line[strcspn(line, "\r\n")] = 0;
        if (v)
            fclose(v);
        const char *ver = strrchr(line, ' ');
        snprintf(release, sizeof(release), "AetherOS Workbench Release %s", ver ? ver + 1 : "0.1");
    }
    char t[300], mem[40];
    unsigned long long kb = 0;
    FILE *f = fopen("/proc/meminfo", "r");
    char line[256];
    while (f && fgets(line, sizeof(line), f))
        if (!strncmp(line, "MemAvailable:", 13))
            kb = strtoull(line + 13, NULL, 10);
    if (f)
        fclose(f);
    grouped(kb * 1024, mem, sizeof(mem));
    /* the processor, short ("i5-8350U"), and its cores */
    static char cpu[64];
    static int cores;
    if (!cpu[0])
    {
        f = fopen("/proc/cpuinfo", "r");
        while (f && fgets(line, sizeof(line), f))
        {
            if (!strncmp(line, "processor", 9))
                cores++;
            else if (!cpu[0] && !strncmp(line, "model name", 10))
            {
                char *v = strchr(line, ':');
                v = v ? v + 2 : line;
                v[strcspn(v, "\n")] = 0;
                /* drop the maker's words: "Intel(R) Core(TM) i5-8350U CPU @ 1.70GHz" → "i5-8350U" */
                char *at = strstr(v, " @");
                if (at) *at = 0;
                static const char *noise[] = { "Intel(R) ", "Core(TM) ", "AMD ", " CPU", " Processor", "(R)", "(TM)" };
                for (size_t k = 0; k < sizeof(noise) / sizeof(noise[0]); k++)
                {
                    char *n;
                    while ((n = strstr(v, noise[k])))
                        memmove(n, n + strlen(noise[k]), strlen(n + strlen(noise[k])) + 1);
                }
                snprintf(cpu, sizeof(cpu), "%s", v);
            }
        }
        if (f)
            fclose(f);
        if (!cpu[0])
            snprintf(cpu, sizeof(cpu), "x86-64");
    }
    /* active programs: the processes of users (not the kernel's threads) */
    int progs = 0;
    DIR *pd = opendir("/proc");
    struct dirent *pe;
    while (pd && (pe = readdir(pd)))
    {
        if (pe->d_name[0] < '1' || pe->d_name[0] > '9')
            continue;
        char cl[64];
        snprintf(cl, sizeof(cl), "/proc/%s/cmdline", pe->d_name);
        FILE *c = fopen(cl, "r");
        if (c)
        {
            progs += fgetc(c) != EOF;
            fclose(c);
        }
    }
    if (pd)
        closedir(pd);
    /* the date as AmigaDOS writes it, with the day's name: "Wtorek 29-Gru-26 19:13:05" */
    static const char *days[] = { "Niedziela", "Poniedziałek", "Wtorek", "Środa", "Czwartek", "Piątek", "Sobota" };
    static const char *mons[] = { "Sty", "Lut", "Mar", "Kwi", "Maj", "Cze", "Lip", "Sie", "Wrz", "Paź", "Lis", "Gru" };
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    snprintf(t, sizeof(t), "%s   %s wolnej pamięci   CPU %s ×%d   %d aktywnych programów   %s %02d-%s-%02d %02d:%02d:%02d",
             release, mem, cpu, cores, progs, days[tm.tm_wday], tm.tm_mday, mons[tm.tm_mon], tm.tm_year % 100,
             tm.tm_hour, tm.tm_min, tm.tm_sec);
    /* only when it changed: the display redraws the bar for each */
    static char last[300];
    if (!strcmp(t, last))
        return;
    snprintf(last, sizeof(last), "%s", t);
    for (int i = 0; i < MAXWIN; i++)
        if (wins[i])
            aeth_set_screen_title(wins[i]->w, t);
}

/* a volume's window shows how full it is: "Work  9% pełny, 983,2 MB wolne, 101,2 MB zajęte" */
static void size_text(unsigned long long b, char *out, size_t len)
{
    const char *u[] = { "B", "KB", "MB", "GB", "TB" };
    double v = (double)b;
    int i = 0;
    while (v >= 1024 && i < 4)
    {
        v /= 1024;
        i++;
    }
    snprintf(out, len, "%.1f %s", v, u[i]);
    char *dot = strchr(out, '.');
    if (dot)
        *dot = ',';
}

static void window_title(struct wbwin *ww)
{
    if (ww->backdrop)
        return;
    size_t l = strlen(ww->apath);
    char t[300];
    struct statvfs v;
    if (l && ww->apath[l - 1] == ':' && statvfs(ww->host, &v) == 0 && v.f_blocks)
    {
        unsigned long long total = (unsigned long long)v.f_blocks * v.f_frsize;
        unsigned long long avail = (unsigned long long)v.f_bavail * v.f_frsize;
        unsigned long long used = total - (unsigned long long)v.f_bfree * v.f_frsize;
        char fr[32], us[32];
        size_text(avail, fr, sizeof(fr));
        size_text(used, us, sizeof(us));
        snprintf(t, sizeof(t), "%.*s  %llu%% pełny, %s wolne, %s zajęte", (int)(l - 1), ww->apath,
                 total ? used * 100 / total : 0, fr, us);
    }
    else
        snprintf(t, sizeof(t), "%s", ww->apath);
    aeth_set_window_title(ww->w, t);
}

/* ------------------------------------------------------------------ windows */

static struct wbwin *find(struct AWindow *w)
{
    for (int i = 0; i < MAXWIN; i++)
        if (wins[i] && wins[i]->w == w)
            return wins[i];
    return NULL;
}

static struct wbwin *find_host(const char *host)
{
    for (int i = 0; i < MAXWIN; i++)
        if (wins[i] && !wins[i]->backdrop && !strcmp(wins[i]->host, host))
            return wins[i];
    return NULL;
}

/* the icon that keeps a drawer's window: DRAWER.info beside it, or Disk.info in a volume's root */
static void drawer_info(const char *host, const char *apath, char *out, size_t len)
{
    size_t l = strlen(apath);
    if (l && apath[l - 1] == ':')
        snprintf(out, len, "%s/Disk.info", host);
    else
        snprintf(out, len, "%s.info", host);
}

static struct wbwin *open_drawer(const char *host, const char *apath)
{
    struct wbwin *ww = find_host(host);
    if (ww)
        return ww;            /* already open (bringing it to the front comes with WindowToFront) */
    int slot;
    for (slot = 0; slot < MAXWIN && wins[slot]; slot++)
        ;
    if (slot == MAXWIN)
        return NULL;
    ww = calloc(1, sizeof(*ww));
    snprintf(ww->host, sizeof(ww->host), "%s", host);
    snprintf(ww->apath, sizeof(ww->apath), "%s", apath);
    ww->show_all = 1;
    ww->wd = -1;
    /* the window as its icon remembers it: place, size, Show and View (DrawerData) */
    /* without a remembered place: right of the volume column, cascading */
    int open_n = 0;
    for (int i = 0; i < MAXWIN; i++)
        open_n += wins[i] && !wins[i]->backdrop;
    int wx = CELL_W + 28 + (open_n % 8) * 24, wy = font->height + 4 + 12 + (open_n % 8) * 24;
    int wwid = 5 * CELL_W + 16, whei = 2 * cell_h(ww) + 24;
    struct aeth_diskobject dob;
    char info[AETHER_PATH_MAX + 16];
    drawer_info(host, apath, info, sizeof(info));
    if (aeth_diskobject_read(info, &dob) == 0)
    {
        if (dob.has_drawer && dob.dw_width > 40 && dob.dw_height > 20)
        {
            wx = dob.dw_left;
            wy = dob.dw_top;
            wwid = dob.dw_width;
            whei = dob.dw_height;
        }
        if (dob.dd_flags & 1)
            ww->show_all = 0;
        if (dob.dd_flags & 2)
            ww->show_all = 1;
        ww->by_name = dob.dd_viewmodes >= 2;
        aeth_diskobject_free(&dob);
    }
    ww->w = aeth_open_window(wx, wy, wwid, whei, apath, WFLG_STANDARD | WFLG_VSCROLL | WFLG_HSCROLL,
                             IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_MENUPICK | IDCMP_RAWKEY | IDCMP_VANILLAKEY | IDCMP_NEWSIZE |
                             IDCMP_CLOSEWINDOW | IDCMP_IDCMPUPDATE);
    if (!ww->w)
    {
        free(ww);
        return NULL;
    }
    aeth_set_menu(ww->w, wbmenu);
    wins[slot] = ww;
    if (ino >= 0)
        ww->wd = inotify_add_watch(ino, host, IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_ATTRIB | IN_CLOSE_WRITE);
    scan(ww);
    window_title(ww);
    redraw(ww);
    screen_title();
    return ww;
}

static void close_drawer(struct wbwin *ww)
{
    if (ww->backdrop)
        return;
    for (int i = 0; i < MAXWIN; i++)
        if (wins[i] == ww)
            wins[i] = NULL;
    if (ww->wd >= 0 && ino >= 0)
        inotify_rm_watch(ino, ww->wd);
    aeth_close_window(ww->w);
    free(ww->icons);
    free(ww);
    last_icon = NULL;
}

/* ------------------------------------------------------------------ actions */

static pid_t spawn(const char *dir, char *const argv[])
{
    pid_t pid = fork();
    if (pid != 0)
        return pid;
    setsid();
    signal(SIGCHLD, SIG_DFL);          /* ours is ignored; the program gets the usual one */
    int fd = open("/dev/null", O_RDWR);
    if (fd >= 0)
    {
        dup2(fd, 0);
        dup2(fd, 1);
        if (fd > 2)
            close(fd);
    }
    if (dir && chdir(dir)) { }
    execv(argv[0], argv);
    _exit(127);
}

static int sys_path(const char *apath, char *host, size_t size)
{
    return aeth_resolve(apath, ARF_EXISTING, host, size);
}

static void new_shell(const char *dir, const char *command)
{
    char console[AETHER_PATH_MAX];
    if (sys_path("SYS:System/Console", console, sizeof(console)) < 0)
        return;
    char win[160];
    static int n;
    snprintf(win, sizeof(win), "WINDOW=CON:%d/%d/640/300/%s", 40 + (n % 6) * 24, 60 + (n % 6) * 24,
             command ? "Polecenie" : "AetherOS Shell");
    n++;
    if (command)
    {
        char *argv[] = { console, win, "WAIT", "C:Shell", "-c", (char *)command, NULL };
        spawn(dir, argv);
    }
    else
    {
        char *argv[] = { console, win, "C:Shell", NULL };
        spawn(dir, argv);
    }
}

static void amiga_child(const struct wbwin *ww, const char *name, char *out, size_t size)
{
    size_t l = strlen(ww->apath);
    if (l && (ww->apath[l - 1] == ':' || ww->apath[l - 1] == '/'))
        snprintf(out, size, "%s%s", ww->apath, name);
    else
        snprintf(out, size, "%s/%s", ww->apath, name);
}

/* a default tool as Workbench finds it: an Amiga path, else by name in C:, SYS:Utilities, SYS:Tools */
static int find_tool(const char *name, char *out, size_t len)
{
    if (strchr(name, ':') || strchr(name, '/'))
        return sys_path(name, out, len);
    static const char *dirs[] = { "C:", "SYS:Utilities/", "SYS:Tools/", "SYS:System/", "SYS:Prefs/" };
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++)
    {
        char p[300];
        snprintf(p, sizeof(p), "%s%s", dirs[i], name);
        if (sys_path(p, out, len) == 0 && access(out, X_OK) == 0)
            return 0;
    }
    return -1;
}

static void open_icon(struct wbwin *ww, struct icon *ic)
{
    char apath[AETHER_PATH_MAX + 300];
    if (ww->backdrop)
        snprintf(apath, sizeof(apath), "%s:", ic->name);
    else
        amiga_child(ww, ic->name, apath, sizeof(apath));
    switch (ic->kind)
    {
    case I_DISK:
    case I_RAM:
    case I_DRAWER:
        open_drawer(ic->host, apath);
        break;
    case I_TOOL:
    {
        /* Shell commands in C: belong in a Shell: an output window shows what they print */
        char cdir[AETHER_PATH_MAX];
        if (sys_path("C:", cdir, sizeof(cdir)) == 0 && !strcmp(cdir, ww->host))
        {
            new_shell(ww->host, ic->name);
            break;
        }
        /* a program with a tool of its own type (AppImage: C:RunLinux, in the Linux base) */
        char tool[AETHER_PATH_MAX];
        if (ic->ft.tool[0] && sys_path(ic->ft.tool, tool, sizeof(tool)) == 0)
        {
            char *targv[] = { tool, ic->host, NULL };
            spawn(ww->host, targv);
            break;
        }
        char *argv[] = { ic->host, NULL };
        spawn(ww->host, argv);
        break;
    }
    default:
    {
        /* the project's own default tool (NAME.info), else the one of the file's type */
        char tool[AETHER_PATH_MAX];
        if (ic->deftool[0] && find_tool(ic->deftool, tool, sizeof(tool)) == 0)
        {
            char *argv[] = { tool, apath, NULL };
            spawn(ww->host, argv);
            break;
        }
        if (ic->ft.tool[0] && sys_path(ic->ft.tool, tool, sizeof(tool)) == 0)
        {
            char *argv[] = { tool, apath, NULL };
            spawn(ww->host, argv);
            break;
        }
        char msg[700];
        if (ic->ft.group == FTG_TEXT || ic->ft.group == FTG_SCRIPT)
        {
            char mv[AETHER_PATH_MAX];
            if (sys_path("SYS:Utilities/MultiView", mv, sizeof(mv)) == 0)
            {
                char *argv[] = { mv, apath, NULL };
                spawn(ww->host, argv);
                break;
            }
        }
        snprintf(msg, sizeof(msg), "„%s” to: %s.\nTen typ pliku nie ma narzędzia domyślnego\n(DEVS:DataTypes/filetypes, tool=).",
                 ic->name, ic->ft.desc[0] ? ic->ft.desc : "plik");
        ag_easy_request("Workbench", msg, "OK");
        break;
    }
    }
}

static struct icon *first_selected(struct wbwin **where)
{
    for (int i = 0; i < MAXWIN; i++)
        if (wins[i])
            for (int k = 0; k < wins[i]->n; k++)
                if (wins[i]->icons[k].selected)
                {
                    *where = wins[i];
                    return &wins[i]->icons[k];
                }
    return NULL;
}

static void deselect_all(void)
{
    for (int i = 0; i < MAXWIN; i++)
        if (wins[i])
        {
            int any = 0;
            for (int k = 0; k < wins[i]->n; k++)
                if (wins[i]->icons[k].selected)
                {
                    wins[i]->icons[k].selected = 0;
                    any = 1;
                }
            if (any)
                redraw(wins[i]);
        }
}

static void run_c(const char *dir, char *const argv[])
{
    pid_t pid = spawn(dir, argv);
    int st;
    if (pid > 0)
        waitpid(pid, &st, 0);
}

/* a drawn default icon as a classic image in d (selected by complement, as 3.x does) */
static void drawn_icon(struct aeth_diskobject *d, int kind, int group)
{
    static uint32_t px[ICON_W * ICON_H];
    const uint32_t key = 0x010203;
    struct ARastPort rp;
    for (int i = 0; i < ICON_W * ICON_H; i++)
        px[i] = key;
    aeth_init_rastport(&rp, px, ICON_W, ICON_H, ICON_W);
    if (kind == I_PROJECT)
        draw_project(&rp, group, 0, 0);
    else
        draw_image(&rp, kind, 0, 0);
    d->classic[0].w = ICON_W;
    d->classic[0].h = ICON_H;
    d->classic[0].argb = malloc(sizeof(px));
    if (d->classic[0].argb)
        for (int i = 0; i < ICON_W * ICON_H; i++)
            d->classic[0].argb[i] = px[i] == key || px[i] == PEN_BACKGROUND ? 0 : 0xFF000000u | px[i];
}

/* Snapshot / Unsnapshot: the position goes into NAME.info, as icon.library's PutDiskObject.
 * An icon without a .info (an AppImage's, a drawn default one) gets one, as Workbench does. */
static int snapshot_icon(struct wbwin *ww, struct icon *ic, int forget)
{
    if (ww->backdrop || ww->by_name)
        return 0;
    char info[AETHER_PATH_MAX + 8];
    snprintf(info, sizeof(info), "%s.info", ic->host);
    struct aeth_diskobject d;
    if (aeth_diskobject_read(info, &d))
    {
        if (access(info, F_OK) == 0)
            return -1;                       /* a PNG icon or something else: left alone */
        if (forget)
            return 0;
        memset(&d, 0, sizeof(d));
        d.type = ic->kind == I_DRAWER ? WBDRAWER : ic->kind == I_TOOL ? WBTOOL : WBPROJECT;
        if (ic->pic)
        {
            /* the picture it shows now, kept as a GlowIcon */
            d.glow[0].w = d.glow[1].w = ic->pic->w;
            d.glow[0].h = d.glow[1].h = ic->pic->h;
            d.glow[0].argb = aeth_icon_to_glow(ic->pic->img[0], ic->pic->w, ic->pic->h, PEN_BACKGROUND);
            d.glow[1].argb = aeth_icon_to_glow(ic->pic->img[1], ic->pic->w, ic->pic->h, PEN_BACKGROUND);
        }
        else
            drawn_icon(&d, ic->kind, ic->ft.group);
    }
    d.x = forget ? NO_ICON_POSITION : ic->x;
    d.y = forget ? NO_ICON_POSITION : ic->y + 0;
    int rc = aeth_diskobject_write(info, &d);
    aeth_diskobject_free(&d);
    if (rc == 0)
    {
        ic->snap_x = d.x;
        ic->snap_y = d.y;
    }
    return rc;
}

static void info(struct wbwin *ww, struct icon *ic)
{
    char date[16], tm[16], prot[10], msg[1200];
    aeth_date(ic->mtime, NULL, date, tm);
    aeth_protection(ic->mode, prot);
    if (ic->kind == I_DISK || ic->kind == I_RAM)
    {
        struct statvfs v;
        long long total = 0, freeb = 0;
        if (statvfs(ic->host, &v) == 0)
        {
            total = (long long)v.f_blocks * v.f_frsize / (1024 * 1024);
            freeb = (long long)v.f_bavail * v.f_frsize / (1024 * 1024);
        }
        snprintf(msg, sizeof(msg), "Wolumin:  %s\nRozmiar:  %lld MB\nWolne:    %lld MB\nZajęte:   %lld%%",
                 ic->name, total, freeb, total ? (total - freeb) * 100 / total : 0);
    }
    else
        snprintf(msg, sizeof(msg), "Nazwa:    %s\nTyp:      %s\nRozmiar:  %lld bajtów\nZmieniony: %s %s\nOchrona:  %s%s%s",
                 ic->name, ic->kind == I_DRAWER ? "Szuflada" : ic->ft.desc[0] ? ic->ft.desc : "Plik",
                 (long long)ic->size, date, tm, prot, ic->ft.tool[0] ? "\nNarzędzie: " : "", ic->ft.tool);
    if (!strcmp(ic->ft.name, "appimage"))
    {
        /* what the AppImage says it is (its .desktop file) */
        char name[128], comment[256];
        if (aeth_appimage_desktop(ic->host, name, sizeof(name), comment, sizeof(comment)) == 0 && name[0])
        {
            size_t l = strlen(msg);
            snprintf(msg + l, sizeof(msg) - l, "\nProgram:  %s%s%s", name, comment[0] ? "\nOpis:     " : "", comment);
        }
    }
    ag_easy_request("Informacje", msg, "OK");
    (void)ww;
}

static void about(void)
{
    char ver[200] = "AetherOS";
    FILE *f;
    char host[AETHER_PATH_MAX];
    if (sys_path("S:Version", host, sizeof(host)) == 0 && (f = fopen(host, "r")))
    {
        if (fgets(ver, sizeof(ver), f))
            ver[strcspn(ver, "\n")] = 0;
        fclose(f);
    }
    char msg[600];
    long cpus = sysconf(_SC_NPROCESSORS_ONLN);
    snprintf(msg, sizeof(msg), "%s\nWorkbench na Kickstarcie Linux\nProcesory: %ld\n\nLicencja: LCL 1.5 (LICENSE)", ver, cpus);
    ag_easy_request("O systemie", msg, "OK");
}

/* a file or a drawer with all it holds, removed; with its icon (NAME.info), as Workbench's Delete */
static int rm_one(const char *p, const struct stat *st, int flag, struct FTW *f)
{
    (void)st; (void)f;
    return flag == FTW_DP ? rmdir(p) : unlink(p);
}
static int remove_tree(const char *host, int with_icon)
{
    int rc = nftw(host, rm_one, 16, FTW_DEPTH | FTW_PHYS);
    if (with_icon)
    {
        char info[AETHER_PATH_MAX + 8];
        snprintf(info, sizeof(info), "%s.info", host);
        unlink(info);
    }
    return rc;
}

/* Last Message: what Workbench last had to say */
static char last_msg[300];
static void last_message(const char *text)
{
    snprintf(last_msg, sizeof(last_msg), "%s", text);
    ag_easy_request("Workbench", text, "OK");
}

/* Backdrop: the Workbench on the whole screen behind everything, or in a window of its own */
static void toggle_backdrop(void)
{
    struct wbwin *bd = wins[0];
    int bar = font->height + 4;
    uint32_t idcmp = IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_MENUPICK | IDCMP_RAWKEY | IDCMP_VANILLAKEY | IDCMP_NEWSIZE |
                     IDCMP_IDCMPUPDATE;
    struct AWindow *nw = root_windowed
        ? aeth_open_window(0, bar, sw, sh - bar, "", WFLG_BACKDROP | WFLG_BORDERLESS | WFLG_ACTIVATE, idcmp)
        : aeth_open_window(40, bar + 20, sw * 2 / 3, (sh - bar) * 2 / 3, "Workbench",
                           (WFLG_STANDARD & ~WFLG_CLOSEGADGET) | WFLG_VSCROLL | WFLG_HSCROLL | WFLG_ACTIVATE, idcmp);
    if (!nw)
        return;
    aeth_close_window(bd->w);
    bd->w = nw;
    root_windowed = !root_windowed;
    aeth_set_menu(nw, wbmenu);
    /* the check mark follows: on when it is the backdrop */
    aeth_menu_flags(nw, FULLMENUNUM(0, 0, NOSUB), CHECKIT | MENUTOGGLE | (root_windowed ? 0 : CHECKED));
    layout(bd);
    redraw(bd);
    screen_title();
}

static int menu(struct wbwin *ww, uint32_t code, uint16_t flags)
{
    struct wbwin *sw_ = NULL;
    struct icon *ic;
    char buf[AETHER_PATH_MAX];
    intptr_t what;
    while (code != MENUNULL)
    {
        what = (intptr_t)aeth_menu_userdata(ww->w, code);
        switch (what)
        {
        case M_EXEC:
            buf[0] = 0;
            if (ag_string_request("Wykonaj polecenie", "Polecenie do wykonania:", buf, sizeof(buf), 0) && buf[0])
                new_shell(ww->backdrop ? NULL : ww->host, buf);
            break;
        case M_REDRAW:
            for (int i = 0; i < MAXWIN; i++)
                if (wins[i])
                    redraw(wins[i]);
            break;
        case M_UPDATEALL:
            for (int i = 0; i < MAXWIN; i++)
                if (wins[i])
                {
                    scan(wins[i]);
                    redraw(wins[i]);
                }
            break;
        case M_ABOUT:
            about();
            break;
        case M_QUIT:
            if (ag_easy_request("Workbench", "Zakończyć Workbench?\nZostanie okno Shella.", "Zakończ|Anuluj") == 1)
                return 1;
            break;
        case M_NEWDRAWER:
            if (ww->backdrop)
                break;
            snprintf(buf, sizeof(buf), "Nowa szuflada");
            if (ag_string_request("Nowa szuflada", "Nazwa nowej szuflady:", buf, sizeof(buf), 0) && buf[0] &&
                !strchr(buf, '/') && !strchr(buf, ':'))
            {
                char p[AETHER_PATH_MAX * 2];
                snprintf(p, sizeof(p), "%s/%s", ww->host, buf);
                if (mkdir(p, 0755) < 0)
                {
                    char msg[600];
                    snprintf(msg, sizeof(msg), "Nie można utworzyć „%s”:\n%s", buf, strerror(errno));
                    ag_easy_request("Workbench", msg, "OK");
                }
            }
            break;
        case M_PARENT:
        {
            if (ww->backdrop)
                break;
            char *slash = strrchr(ww->apath, '/');
            char parent[AETHER_PATH_MAX], host[AETHER_PATH_MAX];
            if (slash)
                snprintf(parent, sizeof(parent), "%.*s", (int)(slash - ww->apath), ww->apath);
            else
            {
                char *colon = strchr(ww->apath, ':');
                if (!colon || colon[1] == 0)
                    break;          /* a volume's root has no parent */
                snprintf(parent, sizeof(parent), "%.*s", (int)(colon - ww->apath + 1), ww->apath);
            }
            if (sys_path(parent, host, sizeof(host)) == 0)
                open_drawer(host, parent);
            break;
        }
        case M_CLOSE:
            close_drawer(ww);
            return 0;
        case M_UPDATE:
            scan(ww);
            redraw(ww);
            break;
        case M_SELALL:
            for (int k = 0; k < ww->n; k++)
                ww->icons[k].selected = 1;
            redraw(ww);
            break;
        case M_CLEANUP:
            ww->cleaned = 1;
            layout(ww);
            ww->scroll = 0;
            redraw(ww);
            break;
        case M_SHOW_ICONS:
        case M_SHOW_ALL:
            ww->show_all = what == M_SHOW_ALL;
            scan(ww);
            redraw(ww);
            break;
        case M_VIEW_ICON:
        case M_VIEW_NAME:
        case M_VIEW_DATE:
        case M_VIEW_SIZE:
        case M_VIEW_TYPE:
            /* icons, or a list by name, date, size or type */
            ww->by_name = what != M_VIEW_ICON;
            ww->sort = what == M_VIEW_DATE ? 1 : what == M_VIEW_SIZE ? 2 : what == M_VIEW_TYPE ? 3 : 0;
            ww->scroll = ww->scroll_x = 0;
            scan(ww);
            redraw(ww);
            break;
        case M_RESIZEFIT:
            /* the window just big enough for its icons (within the screen) */
            if (!ww->backdrop && ww->n)
            {
                int cw = ww->content_w, ch = ww->content_h;
                if (ww->by_name)
                {
                    cw = ww->w->Width;
                    ch = ww->n * (font->height + 2) + 8;
                }
                if (cw > sw - 60) cw = sw - 60;
                if (ch > sh - 80) ch = sh - 80;
                if (cw < 160) cw = 160;
                if (ch < 60) ch = 60;
                aeth_size_window(ww->w, cw, ch);
            }
            break;
        case M_LEAVEOUT:
        {
            /* the selected icons onto the Workbench (the volume's .backdrop) */
            struct wbwin *t = NULL;
            first_selected(&t);
            if (!t || t->backdrop)
                break;
            for (int k = 0; k < t->n; k++)
            {
                char root[AETHER_PATH_MAX], line[320];
                if (t->icons[k].selected && leftout_line(t, &t->icons[k], root, sizeof(root), line, sizeof(line)) == 0)
                    backdrop_edit(root, line, 0);
            }
            scan(t);
            redraw(t);
            scan(wins[0]);
            redraw(wins[0]);
            break;
        }
        case M_PUTAWAY:
        {
            /* back into their drawers */
            struct wbwin *bd = wins[0];
            int any = 0;
            for (int k = 0; k < bd->n; k++)
                if (bd->icons[k].selected && bd->icons[k].leftout)
                {
                    backdrop_edit(bd->icons[k].vroot, bd->icons[k].bdline, 1);
                    any = 1;
                }
            if (any)
            {
                for (int i = 0; i < MAXWIN; i++)
                    if (wins[i])
                    {
                        scan(wins[i]);
                        redraw(wins[i]);
                    }
            }
            break;
        }
        case M_EMPTYTRASH:
            /* the selected Trashcan: its contents deleted, after asking */
            if ((ic = first_selected(&sw_)) && ic->trash)
            {
                if (ag_easy_request("Opróżnij kosz", "Usunąć całą zawartość kosza?\nTego nie można cofnąć.", "Opróżnij|Anuluj") == 1)
                {
                    DIR *d = opendir(ic->host);
                    struct dirent *e;
                    int failed = 0;
                    while (d && (e = readdir(d)))
                    {
                        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
                            continue;
                        char p[AETHER_PATH_MAX];
                        snprintf(p, sizeof(p), "%s/%s", ic->host, e->d_name);
                        failed += remove_tree(p, 0) != 0;
                    }
                    if (d)
                        closedir(d);
                    if (failed)
                        last_message("Nie wszystko z kosza dało się usunąć.");
                }
            }
            else
                last_message("Opróżnij kosz: najpierw zaznacz kosz.");
            break;
        case M_BACKDROP:
            toggle_backdrop();
            return 0;               /* the window was opened again: its menu codes are new */
        case M_LASTMSG:
            ag_easy_request("Workbench", last_msg[0] ? last_msg : "Brak komunikatów.", "OK");
            break;
        case M_RESETWB:
            /* all drawer windows closed, the Workbench read again */
            for (int i = 1; i < MAXWIN; i++)
                if (wins[i])
                    close_drawer(wins[i]);
            scan(wins[0]);
            redraw(wins[0]);
            screen_title();
            break;
        case M_FORMAT:
            break;
        case M_OPEN:
            if ((ic = first_selected(&sw_)))
                open_icon(sw_, ic);
            break;
        case M_EDIT:
            if ((ic = first_selected(&sw_)) && ic->kind != I_DRAWER && !sw_->backdrop)
            {
                char ed[AETHER_PATH_MAX], ap[AETHER_PATH_MAX + 300];
                amiga_child(sw_, ic->name, ap, sizeof(ap));
                if (sys_path("SYS:Tools/Ed", ed, sizeof(ed)) == 0)
                {
                    char *argv[] = { ed, ap, NULL };
                    spawn(sw_->host, argv);
                }
            }
            break;
        case M_COPY:
            if ((ic = first_selected(&sw_)) && !sw_->backdrop)
            {
                char to[AETHER_PATH_MAX + 300], copy[AETHER_PATH_MAX];
                snprintf(to, sizeof(to), "%s/Kopia %s", sw_->host, ic->name);
                if (sys_path("C:Copy", copy, sizeof(copy)) == 0)
                {
                    char *argv[] = { copy, ic->host, "TO", to, "ALL", "CLONE", "QUIET", NULL };
                    run_c(sw_->host, argv);
                }
            }
            break;
        case M_RENAME:
            if ((ic = first_selected(&sw_)) && !sw_->backdrop)
            {
                snprintf(buf, sizeof(buf), "%s", ic->name);
                if (ag_string_request("Zmień nazwę", "Nowa nazwa:", buf, sizeof(buf), 0) && buf[0] && strcmp(buf, ic->name) &&
                    !strchr(buf, '/') && !strchr(buf, ':'))
                {
                    char to[AETHER_PATH_MAX * 2];
                    snprintf(to, sizeof(to), "%s/%s", sw_->host, buf);
                    if (!access(to, F_OK) || rename(ic->host, to) < 0)
                    {
                        char msg[700];
                        snprintf(msg, sizeof(msg), "Nie można zmienić nazwy na „%s”:\n%s", buf,
                                 access(to, F_OK) == 0 ? "taki obiekt już istnieje" : strerror(errno));
                        ag_easy_request("Workbench", msg, "OK");
                    }
                }
            }
            break;
        case M_INFO:
            if ((ic = first_selected(&sw_)))
                info(sw_, ic);
            break;
        case M_SNAPSHOT:
        case M_UNSNAPSHOT:
        case M_SNAP_ALL:
        {
            /* the selected icons (all of the window for Snapshot ▸ All) */
            struct wbwin *t = what == M_SNAP_ALL ? ww : NULL;
            if (!t)
                first_selected(&t);
            if (!t)
                break;
            int failed = 0;
            for (int k = 0; k < t->n; k++)
                if (what == M_SNAP_ALL || t->icons[k].selected)
                    failed += snapshot_icon(t, &t->icons[k], what == M_UNSNAPSHOT) != 0;
            t->cleaned = 0;
            if (failed)
                ag_easy_request("Workbench", "Nie wszystkie położenia dało się zapisać\n(ikony PNG lub brak zapisu).", "OK");
            break;
        }
        case M_SNAP_WINDOW:
            /* the window's place and size go into its drawer's icon */
            if (!ww->backdrop)
            {
                char info[AETHER_PATH_MAX + 16];
                drawer_info(ww->host, ww->apath, info, sizeof(info));
                struct aeth_diskobject d;
                int have = aeth_diskobject_read(info, &d) == 0;
                if (!have && access(info, F_OK))
                {
                    /* no icon yet: Workbench makes the drawer's (or the disk's) one */
                    memset(&d, 0, sizeof(d));
                    size_t al = strlen(ww->apath);
                    int disk = al && ww->apath[al - 1] == ':';
                    d.type = disk ? WBDISK : WBDRAWER;
                    d.x = d.y = NO_ICON_POSITION;
                    drawn_icon(&d, disk ? I_DISK : I_DRAWER, 0);
                    have = d.classic[0].argb != NULL;
                }
                if (have)
                {
                    d.has_drawer = 1;
                    d.dw_left = ww->w->LeftEdge;
                    d.dw_top = ww->w->TopEdge;
                    d.dw_width = ww->w->Width;
                    d.dw_height = ww->w->Height;
                    d.dd_flags = ww->show_all ? 2 : 1;
                    d.dd_viewmodes = ww->by_name ? 2 : 1;
                    aeth_diskobject_write(info, &d);
                    aeth_diskobject_free(&d);
                }
            }
            break;
        case M_DELETE:
            if ((ic = first_selected(&sw_)) && !sw_->backdrop)
            {
                int count = 0;
                for (int k = 0; k < sw_->n; k++)
                    count += sw_->icons[k].selected;
                char msg[600];
                if (count == 1)
                    snprintf(msg, sizeof(msg), "Usunąć „%s”%s?\nTego nie można cofnąć.", ic->name,
                             ic->kind == I_DRAWER ? " z całą zawartością" : "");
                else
                    snprintf(msg, sizeof(msg), "Usunąć zaznaczone obiekty (%d)?\nTego nie można cofnąć.", count);
                if (ag_easy_request("Usuń", msg, "Usuń|Anuluj") == 1)
                {
                    int failed = 0;
                    for (int k = 0; k < sw_->n; k++)
                        if (sw_->icons[k].selected)
                            failed += remove_tree(sw_->icons[k].host, 1) != 0;
                    if (failed)
                        last_message("Nie wszystko dało się usunąć.");
                    scan(sw_);
                    redraw(sw_);
                }
            }
            break;
        case M_SHELL:
            new_shell(ww->backdrop ? NULL : ww->host, NULL);
            break;
        case M_PREFS:
        {
            char host[AETHER_PATH_MAX];
            if (sys_path("SYS:Prefs", host, sizeof(host)) == 0)
                open_drawer(host, "SYS:Prefs");
            break;
        }
        }
        /* one pick per message here (multiple selection with the left button comes later) */
        code = MENUNULL;
        (void)flags;
    }
    return 0;
}

static struct icon *icon_at(struct wbwin *ww, int x, int y);

/* ------------------------------------------------------------------ dragging */

static struct
{
    struct wbwin *from;
    char  name[256];
    int   sx, sy;              /* where the button went down, on the screen */
    int   offx, offy;          /* the pointer inside the icon's cell */
    int   pending, active;
} drag;

static struct icon *by_name(struct wbwin *ww, const char *name)
{
    for (int i = 0; ww && i < ww->n; i++)
        if (!strcmp(ww->icons[i].name, name))
            return &ww->icons[i];
    return NULL;
}

static int alive(struct wbwin *ww)
{
    for (int i = 0; i < MAXWIN; i++)
        if (wins[i] == ww)
            return 1;
    return 0;
}

/* the icon's picture for the display to draw at the pointer */
static void start_drag(struct wbwin *ww, struct icon *ic)
{
    /* the picture at its own size (the display takes up to 256×256) */
    static uint32_t px[256 * 256];
    int iw = icon_w(ic), ih = icon_h(ic);
    if (iw > 256) iw = 256;
    if (ih > 256) ih = 256;
    if (ic->pic)
    {
        for (int y = 0; y < ih; y++)
            memcpy(px + y * iw, ic->pic->img[1] + y * ic->pic->w, (size_t)iw * 4);   /* the selected image */
    }
    else
    {
        struct ARastPort rp;
        const uint32_t key = 0x010203;
        for (int i = 0; i < iw * ih; i++)
            px[i] = key;
        aeth_init_rastport(&rp, px, iw, ih, iw);
        if (ic->kind == I_PROJECT)
            draw_project(&rp, ic->ft.group, 0, 0);
        else
            draw_image(&rp, ic->kind, 0, 0);
        for (int i = 0; i < iw * ih; i++)
            px[i] = px[i] == key ? 0 : (0xFF000000u | px[i]);
    }
    int hx = drag.offx - (cell_w(ww) - iw) / 2, hy = drag.offy - (ww->ih > ih ? ww->ih - ih : 0);
    if (hx < 0) hx = 0;
    if (hy < 0) hy = 0;
    if (hx >= iw) hx = iw - 1;
    if (hy >= ih) hy = ih - 1;
    aeth_drag_image(px, iw, ih, hx, hy);
    drag.active = 1;
}

/* one file into a directory: moved on the same volume, copied to another (as Workbench does) */
static int move_or_copy(const char *src, const char *name, const char *dir)
{
    char dst[AETHER_PATH_MAX * 2];
    snprintf(dst, sizeof(dst), "%s/%s", dir, name);
    if (!strcmp(src, dst))
        return 0;
    size_t sl = strlen(src);
    if (!strncmp(dir, src, sl) && (dir[sl] == '/' || dir[sl] == 0))
    {
        ag_easy_request("Workbench", "Szuflady nie można włożyć do niej samej.", "OK");
        return -1;
    }
    if (!access(dst, F_OK))
    {
        char msg[600];
        snprintf(msg, sizeof(msg), "„%s” już jest w tym miejscu.\nNie przenoszę go.", name);
        ag_easy_request("Workbench", msg, "OK");
        return -1;
    }
    struct stat a, b;
    if (stat(src, &a) == 0 && stat(dir, &b) == 0 && a.st_dev == b.st_dev)
    {
        if (rename(src, dst) == 0)
            return 0;
    }
    char copy[AETHER_PATH_MAX];
    if (sys_path("C:Copy", copy, sizeof(copy)) < 0)
        return -1;
    char *argv[] = { copy, (char *)src, "TO", dst, "ALL", "CLONE", "QUIET", NULL };
    run_c(dir, argv);
    return 0;
}

static void drop(struct AIntuiMessage *m)
{
    aeth_drag_image(NULL, 0, 0, 0, 0);
    drag.active = drag.pending = 0;
    struct wbwin *from = drag.from;
    if (!alive(from))
        return;
    struct icon *src = by_name(from, drag.name);
    if (!src)
        return;
    int lx, ly, other;
    struct AWindow *w = aeth_window_at(m->ScreenX, m->ScreenY, &lx, &ly, &other);
    struct wbwin *to = w ? find(w) : NULL;
    if (!to)
        return;                         /* another program's window, or nowhere */
    struct icon *on = icon_at(to, lx, ly);
    if (on == src)
        on = NULL;
    /* onto a program: open the file with it */
    if (on && on->kind == I_TOOL && src->kind != I_DRAWER)
    {
        char ap[AETHER_PATH_MAX + 300];
        amiga_child(from, src->name, ap, sizeof(ap));
        char *argv[] = { on->host, ap, NULL };
        spawn(to->host, argv);
        return;
    }
    const char *dir = NULL;
    if (on && (on->kind == I_DRAWER || on->kind == I_DISK || on->kind == I_RAM))
        dir = on->host;
    else if (to != from && !to->backdrop)
        dir = to->host;
    if (!dir)
    {
        /* the same window: the icon goes where it was dropped */
        if (to == from && !to->by_name && !from->backdrop)
        {
            src->x = lx + to->scroll_x - drag.offx;
            src->y = ly + to->scroll - drag.offy;
            if (src->x < 0) src->x = 0;
            if (src->y < 0) src->y = 0;
            redraw(to);
        }
        return;
    }
    if (from->backdrop)
        return;                         /* volumes stay where they are */
    /* every selected icon of the window goes (the dragged one is selected) */
    char names[64][256], hosts[64][AETHER_PATH_MAX];
    int n = 0;
    for (int i = 0; i < from->n && n < 64; i++)
        if (from->icons[i].selected || &from->icons[i] == src)
        {
            snprintf(names[n], sizeof(names[0]), "%s", from->icons[i].name);
            snprintf(hosts[n], sizeof(hosts[0]), "%s", from->icons[i].host);
            n++;
        }
    for (int i = 0; i < n; i++)
        if (move_or_copy(hosts[i], names[i], dir) < 0)
            break;
}

/* ------------------------------------------------------------------ input */

static struct icon *icon_at(struct wbwin *ww, int x, int y)
{
    y += ww->scroll;
    if (!ww->by_name)
        x += ww->scroll_x;
    for (int i = 0; i < ww->n; i++)
    {
        struct icon *ic = &ww->icons[i];
        if (ww->by_name)
        {
            if (y >= ic->y && y < ic->y + row_h())
                return ic;
            continue;
        }
        int iw = icon_w(ic), ih = icon_h(ic), cw = cell_w(ww);
        int ix = ic->x + (cw - iw) / 2, iy = ic->y + (ww->ih > ih ? ww->ih - ih : 0);
        if ((x >= ix && x < ix + iw && y >= iy && y < iy + ih) ||
            (x >= ic->x && x < ic->x + cw && y >= iy + ih && y < iy + ih + font->height + 4))
            return ic;
    }
    return NULL;
}

static int handle(struct AIntuiMessage *m)
{
    struct wbwin *ww = find(m->IDCMPWindow);
    if (!ww)
        return 0;
    switch (m->Class)
    {
    case IDCMP_CLOSEWINDOW:
        close_drawer(ww);
        break;
    case IDCMP_NEWSIZE:
        layout(ww);
        redraw(ww);
        break;
    case IDCMP_MENUPICK:
        return menu(ww, m->Code, m->MenuFlags);
    case IDCMP_MOUSEBUTTONS:
        if (m->Code == SELECTUP)
        {
            if (drag.active)
                drop(m);
            drag.pending = 0;
            if (lasso.active && lasso.ww == ww)
            {
                /* the icons the rectangle touches (their picture or their name) */
                int x0 = lasso.x0 < lasso.x1 ? lasso.x0 : lasso.x1, x1 = lasso.x0 < lasso.x1 ? lasso.x1 : lasso.x0;
                int y0 = lasso.y0 < lasso.y1 ? lasso.y0 : lasso.y1, y1 = lasso.y0 < lasso.y1 ? lasso.y1 : lasso.y0;
                for (int k = 0; k < ww->n; k++)
                {
                    struct icon *t = &ww->icons[k];
                    int ix = t->x + (cell_w(ww) - icon_w(t)) / 2, iy = t->y;
                    if (ix <= x1 && ix + icon_w(t) >= x0 && iy <= y1 && iy + cell_h(ww) - 4 >= y0)
                        t->selected = 1;
                }
                lasso.active = 0;
                redraw(ww);
            }
            break;
        }
        if (m->Code == SELECTDOWN)
        {
            struct icon *ic = icon_at(ww, m->MouseX, m->MouseY);
            int shift = (m->Qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
            if (ic && ic == last_icon && aeth_double_click(last_s, last_m, m->Seconds, m->Micros))
            {
                last_icon = NULL;
                open_icon(ww, ic);
                break;
            }
            if (!shift && !(ic && ic->selected))
                deselect_all();
            if (ic)
            {
                ic->selected = shift ? !ic->selected : 1;
                redraw(ww);
                /* a drag may start here */
                drag.from = ww;
                snprintf(drag.name, sizeof(drag.name), "%s", ic->name);
                drag.sx = m->ScreenX;
                drag.sy = m->ScreenY;
                drag.offx = m->MouseX + (ww->by_name ? 0 : ww->scroll_x) - ic->x;
                drag.offy = m->MouseY + ww->scroll - ic->y;
                drag.pending = !ww->by_name;
            }
            else if (!ww->by_name)
            {
                /* empty space: a lasso starts */
                lasso.active = 1;
                lasso.ww = ww;
                lasso.x0 = lasso.x1 = m->MouseX + ww->scroll_x;
                lasso.y0 = lasso.y1 = m->MouseY + ww->scroll;
                redraw(ww);
            }
            last_icon = ic;
            last_s = m->Seconds;
            last_m = m->Micros;
        }
        break;
    case IDCMP_MOUSEMOVE:
        if (lasso.active && lasso.ww == ww)
        {
            lasso.x1 = m->MouseX + ww->scroll_x;
            lasso.y1 = m->MouseY + ww->scroll;
            redraw(ww);
            break;
        }
        if (drag.pending && !drag.active &&
            (abs(m->ScreenX - drag.sx) > 4 || abs(m->ScreenY - drag.sy) > 4))
        {
            struct icon *ic = alive(drag.from) ? by_name(drag.from, drag.name) : NULL;
            if (ic)
                start_drag(drag.from, ic);
            else
                drag.pending = 0;
        }
        break;
    case IDCMP_IDCMPUPDATE:
        /* a border scroller moved */
        if (m->Code == 0)
            ww->scroll = m->MouseX;
        else
            ww->scroll_x = m->MouseX;
        redraw(ww);
        break;
    case IDCMP_RAWKEY:
        if (m->Code == NM_WHEEL_UP || m->Code == NM_WHEEL_DOWN)
        {
            ww->scroll += (m->Code == NM_WHEEL_UP ? -1 : 1) * cell_h(ww) / 2;
            redraw(ww);
        }
        else if (m->Code == KEY_PAGEDOWN || m->Code == KEY_PAGEUP)
        {
            ww->scroll += (m->Code == KEY_PAGEUP ? -1 : 1) * (ww->w->Height - cell_h(ww));
            redraw(ww);
        }
        break;
    case IDCMP_VANILLAKEY:
        if (m->Text[0] == '\r')
        {
            struct wbwin *where;
            struct icon *ic = first_selected(&where);
            if (ic)
                open_icon(where, ic);
        }
        break;
    }
    return 0;
}

static void changes(void)
{
    char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
    ssize_t n = read(ino, buf, sizeof(buf));
    int touched[MAXWIN] = { 0 };
    for (char *p = buf; n > 0 && p < buf + n;)
    {
        struct inotify_event *e = (struct inotify_event *)p;
        for (int i = 0; i < MAXWIN; i++)
            if (wins[i] && wins[i]->wd == e->wd)
                touched[i] = 1;
        p += sizeof(*e) + e->len;
    }
    for (int i = 0; i < MAXWIN; i++)
        if (touched[i] && wins[i])
        {
            scan(wins[i]);
            redraw(wins[i]);
        }
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    signal(SIGCHLD, SIG_IGN);          /* started programs are not waited for */
    if (aeth_intuition_open() < 0)
    {
        fprintf(stderr, "Workbench: brak ekranu (aether-display)\n");
        return 20;
    }
    font = aeth_screen_font();
    aeth_screen_size(&sw, &sh);
    ino = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);

    /* the pid, for LoadWB and aether-init */
    char pidfile[AETHER_PATH_MAX];
    snprintf(pidfile, sizeof(pidfile), "%s/workbench.pid", aeth_rundir());
    FILE *pf = fopen(pidfile, "w");
    if (pf)
    {
        fprintf(pf, "%d\n", (int)getpid());
        fclose(pf);
    }

    /* the backdrop: the whole screen under the bar, the volumes on it */
    struct wbwin *bd = calloc(1, sizeof(*bd));
    bd->backdrop = 1;
    bd->show_all = 1;
    bd->wd = -1;
    snprintf(bd->apath, sizeof(bd->apath), "Workbench");
    int bar = font->height + 4;
    bd->w = aeth_open_window(0, bar, sw, sh - bar, "", WFLG_BACKDROP | WFLG_BORDERLESS | WFLG_ACTIVATE,
                             IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_MENUPICK | IDCMP_RAWKEY | IDCMP_VANILLAKEY | IDCMP_NEWSIZE);
    if (!bd->w)
        return 20;
    aeth_set_menu(bd->w, wbmenu);
    wins[0] = bd;
    /* volumes come and go (USB): the run directory's vol/ */
    char voldir[AETHER_PATH_MAX];
    snprintf(voldir, sizeof(voldir), "%s/vol", aeth_rundir());
    if (ino >= 0)
        bd->wd = inotify_add_watch(ino, voldir, IN_CREATE | IN_DELETE | IN_MOVED_TO | IN_MOVED_FROM);
    scan(bd);
    redraw(bd);
    screen_title();

    int quit = 0, ticks = 0;
    while (!quit)
    {
        struct pollfd p[2] = { { aeth_intuition_fd(), POLLIN, 0 }, { ino, POLLIN, 0 } };
        int r = poll(p, ino >= 0 ? 2 : 1, 1000);   /* the clock in the screen title ticks every second */
        if (r == 0)
            screen_title();
        (void)ticks;
        if (r > 0 && (p[1].revents & POLLIN))
            changes();
        if (r > 0 && (p[0].revents & (POLLHUP | POLLERR)))
            break;
        struct AIntuiMessage *m;
        while (!quit && (m = aeth_get_imsg()))
            quit = handle(m);
    }
    for (int i = MAXWIN - 1; i > 0; i--)
        if (wins[i])
            close_drawer(wins[i]);
    aeth_close_window(bd->w);
    unlink(pidfile);
    return 0;
}
