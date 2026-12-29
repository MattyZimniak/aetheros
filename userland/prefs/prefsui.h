/*
 * AetherOS SYS:Prefs — what every Prefs program shares: the window, the Zapisz / Użyj / Anuluj
 * buttons, the Projekt and Edycja menus, the event loop.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef AETHER_PREFSUI_H
#define AETHER_PREFSUI_H

#define _GNU_SOURCE
#include <aether/gadtools.h>
#include <aether/prefs.h>

#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PB_SAVE = 900, PB_USE, PB_CANCEL };
enum { PM_QUIT = 1, PM_DEFAULTS, PM_LASTSAVED, PM_RESTORE };

struct prefsui
{
    struct AWindow  *win;
    struct AGadList *gl;
    int              h;              /* standard gadget height */
    /* the program's own parts */
    void (*to_gadgets)(struct prefsui *ui, struct aeth_prefs *p);
    void (*from_gadgets)(struct prefsui *ui, struct aeth_prefs *p);
    int  (*save)(struct prefsui *ui, struct aeth_prefs *p, int archive);   /* NULL: aeth_prefs_save */
    void (*defaults)(struct aeth_prefs *p);
    void (*gadget)(struct prefsui *ui, struct AGadEvent *ev);              /* other gadgets */
    void (*idle)(struct prefsui *ui);                                      /* every 2 s */
    const char *name;                /* NAME.prefs */
    int secret;
    struct aeth_prefs *p;
};

static const struct ANewMenu prefs_menu[] = {
    { NM_TITLE, "Projekt", NULL, 0, 0, NULL },
    { NM_ITEM, "Zakończ", "Q", 0, 0, (void *)(intptr_t)PM_QUIT },
    { NM_TITLE, "Edycja", NULL, 0, 0, NULL },
    { NM_ITEM, "Ustawienia domyślne", "D", 0, 0, (void *)(intptr_t)PM_DEFAULTS },
    { NM_ITEM, "Ostatnio zapisane", "L", 0, 0, (void *)(intptr_t)PM_LASTSAVED },
    { NM_ITEM, "Przywróć", "R", 0, 0, (void *)(intptr_t)PM_RESTORE },
    { NM_END, NULL, NULL, 0, 0, NULL },
};

/* the window: w x h inside, the three buttons along the bottom (inside the given height) */
static inline int prefs_open(struct prefsui *ui, const char *title, int w, int h)
{
    if (aeth_intuition_open() < 0)
    {
        fprintf(stderr, "%s: brak ekranu (aether-display)\n", title);
        return -1;
    }
    int sw, sh;
    aeth_screen_size(&sw, &sh);
    /* in the middle of the screen */
    ui->win = aeth_open_window((sw - w) / 2, (sh - h) / 2, w, h, title, WFLG_DRAGBAR | WFLG_DEPTHGADGET | WFLG_CLOSEGADGET | WFLG_ACTIVATE,
                               AG_IDCMP | IDCMP_MENUPICK | IDCMP_CLOSEWINDOW);
    if (!ui->win)
        return -1;
    aeth_set_menu(ui->win, prefs_menu);
    struct ARastPort *rp = &ui->win->rp;
    rp->apen = PEN_BACKGROUND;
    aeth_rect_fill(rp, 0, 0, ui->win->Width - 1, ui->win->Height - 1);
    ui->gl = ag_new(ui->win);
    ui->h = ag_std_height(ui->gl);
    int by = ui->win->Height - ui->h - 8, bw = 100;
    ag_add(ui->gl, BUTTON_KIND, 10, by, bw, 0, "Zapisz", PB_SAVE);
    ag_add(ui->gl, BUTTON_KIND, (ui->win->Width - bw) / 2, by, bw, 0, "Użyj", PB_USE);
    ag_add(ui->gl, BUTTON_KIND, ui->win->Width - bw - 10, by, bw, 0, "Anuluj", PB_CANCEL);
    return 0;
}

/* a group frame with a title, as 3.x Prefs draw them */
static inline void prefs_group(struct prefsui *ui, int x, int y, int w, int h, const char *title)
{
    struct ARastPort *rp = &ui->win->rp;
    struct AFont *f = ui->gl->font;
    rp->font = f;
    aeth_bevel(rp, x, y, w, h, 1);
    aeth_bevel(rp, x + 1, y + 1, w - 2, h - 2, 0);
    if (title && *title)
    {
        int tw = aeth_text_length(f, title, -1);
        rp->apen = PEN_BACKGROUND;
        aeth_rect_fill(rp, x + 10, y - f->height / 2, x + 18 + tw, y + f->height / 2);
        rp->apen = PEN_TEXT;
        rp->jam2 = 0;
        aeth_move(rp, x + 14, y - f->height / 2 + f->baseline);
        aeth_text(rp, title, -1);
    }
}

static inline int prefs_store(struct prefsui *ui, int archive)
{
    ui->from_gadgets(ui, ui->p);
    int rc = ui->save ? ui->save(ui, ui->p, archive) : aeth_prefs_save(ui->p, ui->name, archive, ui->secret);
    if (rc < 0)
        ag_easy_request(ui->win ? "Prefs" : "Prefs", "Nie udało się zapisać ustawień.", "OK");
    return rc;
}

static inline int prefs_run(struct prefsui *ui)
{
    ui->p = aeth_prefs_load(ui->name);
    ui->to_gadgets(ui, ui->p);
    ag_render(ui->gl);
    aeth_refresh_window(ui->win, 0, 0, 0, 0);
    for (;;)
    {
        struct AIntuiMessage *m = aeth_get_imsg();
        if (!m)
        {
            /* nothing waits: sleep until the display sends something, or 2 s pass */
            struct pollfd pf = { aeth_intuition_fd(), POLLIN, 0 };
            if (poll(&pf, 1, 2000) == 0 && ui->idle)
                ui->idle(ui);
            if (pf.revents & (POLLHUP | POLLERR))
                return 20;
            continue;
        }
        if (m->IDCMPWindow != ui->win)
            continue;
        if (m->Class == IDCMP_CLOSEWINDOW)
            return 0;
        if (m->Class == IDCMP_MENUPICK)
        {
            intptr_t what = (intptr_t)aeth_menu_userdata(ui->win, m->Code);
            if (what == PM_QUIT)
                return 0;
            if (what == PM_DEFAULTS && ui->defaults)
            {
                ui->defaults(ui->p);
                ui->to_gadgets(ui, ui->p);
                ag_render(ui->gl);
            }
            if (what == PM_LASTSAVED || what == PM_RESTORE)
            {
                /* last saved: ENVARC:, restore: what is in use (ENV:) */
                aeth_prefs_free(ui->p);
                ui->p = aeth_prefs_load(ui->name);
                ui->to_gadgets(ui, ui->p);
                ag_render(ui->gl);
            }
            continue;
        }
        struct AGadEvent ev;
        if (!ag_handle(ui->gl, m, &ev))
            continue;
        if (ev.id == PB_SAVE && prefs_store(ui, 1) == 0)
            return 0;
        if (ev.id == PB_USE && prefs_store(ui, 0) == 0)
            return 0;
        if (ev.id == PB_CANCEL)
            return 0;
        if (ev.id < PB_SAVE && ui->gadget)
            ui->gadget(ui, &ev);
    }
}

#endif
