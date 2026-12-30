/*
 * AetherOS SYS:Prefs — what every Prefs program shares: the window around the program's widgets,
 * the Zapisz / Użyj / Anuluj row, the Projekt and Edycja menus, the event loop.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#ifndef AETHER_PREFSUI_H
#define AETHER_PREFSUI_H

#define _GNU_SOURCE
#include <aether/gadtools.h>
#include <aether/prefs.h>
#include <aether/widget.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { PB_SAVE = 900, PB_USE, PB_CANCEL };
enum { PM_QUIT = 1, PM_DEFAULTS, PM_LASTSAVED, PM_RESTORE };

struct prefsui
{
    AWWindow *win;
    /* the program's own parts */
    void (*to_widgets)(struct prefsui *ui, struct aeth_prefs *p);
    void (*from_widgets)(struct prefsui *ui, struct aeth_prefs *p);
    int  (*save)(struct prefsui *ui, struct aeth_prefs *p, int archive);   /* NULL: aeth_prefs_save */
    void (*defaults)(struct aeth_prefs *p);
    void (*changed)(struct prefsui *ui, AWEvent *ev);                      /* other widgets */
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

/* the window: the program's widgets above the three buttons */
static inline int prefs_open(struct prefsui *ui, const char *title, AWidget *content)
{
    if (aeth_intuition_open() < 0)
    {
        fprintf(stderr, "%s: brak ekranu (aether-display)\n", title);
        return -1;
    }
    AWidget *root = aw_vgroup(0, content,
                              aw_hgroup(AW_EQUAL, aw_button("Zapisz", PB_SAVE), aw_space(), aw_button("Użyj", PB_USE),
                                        aw_space(), aw_button("Anuluj", PB_CANCEL), NULL),
                              NULL);
    ui->win = aw_window_open(title, root, AW_CLOSE);
    if (!ui->win)
        return -1;
    aeth_set_menu(aw_window_win(ui->win), prefs_menu);
    return 0;
}

static inline int prefs_store(struct prefsui *ui, int archive)
{
    ui->from_widgets(ui, ui->p);
    int rc = ui->save ? ui->save(ui, ui->p, archive) : aeth_prefs_save(ui->p, ui->name, archive, ui->secret);
    if (rc < 0)
        ag_easy_request("Prefs", "Nie udało się zapisać ustawień.", "OK");
    return rc;
}

static inline int prefs_run(struct prefsui *ui)
{
    ui->p = aeth_prefs_load(ui->name);
    ui->to_widgets(ui, ui->p);
    aw_window_redraw(ui->win);
    for (;;)
    {
        AWEvent ev;
        int r = aw_window_wait_timeout(ui->win, &ev, 2000);
        if (r == 0)
            return 20;
        if (r < 0)
        {
            if (ui->idle)
                ui->idle(ui);
            continue;
        }
        if (ev.kind == AWV_CLOSE)
            return 0;
        if (ev.kind == AWV_MENU)
        {
            intptr_t what = (intptr_t)aeth_menu_userdata(aw_window_win(ui->win), ev.menu);
            if (what == PM_QUIT)
                return 0;
            if (what == PM_DEFAULTS && ui->defaults)
                ui->defaults(ui->p);
            if (what == PM_LASTSAVED || what == PM_RESTORE)
            {
                aeth_prefs_free(ui->p);
                ui->p = aeth_prefs_load(ui->name);
            }
            ui->to_widgets(ui, ui->p);
            aw_window_redraw(ui->win);
            continue;
        }
        if (ev.kind != AWV_CHANGED)
            continue;
        if (ev.id == PB_SAVE && prefs_store(ui, 1) == 0)
            return 0;
        if (ev.id == PB_USE && prefs_store(ui, 0) == 0)
            return 0;
        if (ev.id == PB_CANCEL)
            return 0;
        if (ev.id < PB_SAVE && ui->changed)
            ui->changed(ui, &ev);
    }
}

#endif
