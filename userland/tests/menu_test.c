/*
 * AetherOS — menu test: a window with a strip; the right button opens it, the pointer picks an
 * item, a sub item, check marks with mutual exclusion; an Amiga-key shortcut.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   menu_test OUT_PREFIX     (aether-display mem:960x600 running, AETHER_RUN set)
 */
#define _GNU_SOURCE
#include <aether/intuition.h>
#include "../lib/display_proto.h"

#include <linux/input-event-codes.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int aeth_display_test(const struct dmsg *m);

static void send(struct dmsg m)
{
    aeth_display_test(&m);
    usleep(20000);
}

static void mouse(int x, int y, int buttons)
{
    send((struct dmsg){ .type = DM_INJECT_MOUSE, .a = x, .b = y, .c = buttons });
}

static void shot(const char *prefix, const char *name)
{
    struct dmsg m = { .type = DM_SCREENSHOT };
    snprintf(m.text, sizeof(m.text), "%s-%s.ppm", prefix, name);
    send(m);
    usleep(150000);
}

static struct AIntuiMessage *pick(void)
{
    for (int i = 0; i < 50; i++)
    {
        struct AIntuiMessage *m = aeth_get_imsg();
        if (m && m->Class == IDCMP_MENUPICK)
            return m;
        if (!m)
            usleep(20000);
    }
    return NULL;
}

static int fails;
static void expect(const char *what, int ok)
{
    printf("%s: %s\n", what, ok ? "ok" : "BŁĄD");
    if (!ok)
        fails++;
}

static const struct ANewMenu strip[] = {
    { NM_TITLE, "Projekt", NULL, 0, 0, NULL },
    { NM_ITEM, "Otwórz…", "O", 0, 0, (void *)"open" },
    { NM_ITEM, "Zapisz", "S", NM_ITEMDISABLED, 0, (void *)"save" },
    { NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
    { NM_ITEM, "Zakończ", "Q", 0, 0, (void *)"quit" },
    { NM_TITLE, "Widok", NULL, 0, 0, NULL },
    { NM_ITEM, "Pokaż", NULL, 0, 0, NULL },
    { NM_SUB, "Tylko ikony", NULL, CHECKIT | CHECKED, 2, (void *)"icons" },
    { NM_SUB, "Wszystkie pliki", NULL, CHECKIT, 1, (void *)"all" },
    { NM_ITEM, "Siatka", NULL, CHECKIT | MENUTOGGLE, 0, (void *)"grid" },
    { NM_END, NULL, NULL, 0, 0, NULL },
};

int main(int argc, char **argv)
{
    const char *prefix = argc > 1 ? argv[1] : "/tmp/menu";
    if (aeth_intuition_open() < 0)
        return 1;
    struct AWindow *w = aeth_open_window(200, 120, 400, 200, "Okno z menu", WFLG_STANDARD, IDCMP_MENUPICK);
    if (!w || aeth_set_menu(w, strip) < 0)
        return 2;
    struct AFont *f = aeth_screen_font();
    int bar_h = f->height + 4, ih = f->height + 2;
    int t1 = 4 + 8, t2 = 4 + aeth_text_length(f, "Projekt", -1) + 16 + 8;
    int item_y0 = bar_h - 1 + 2;
#define ITEM_Y(i) (item_y0 + (i) * ih + ih / 2)
    usleep(100000);

    /* Projekt > Otwórz */
    mouse(300, 300, 2);
    mouse(t1, 5, 2);
    mouse(t1 + 10, ITEM_Y(0), 2);
    shot(prefix, "1-projekt");
    mouse(t1 + 10, ITEM_Y(0), 0);
    struct AIntuiMessage *m = pick();
    expect("Projekt > Otwórz", m && m->Code == FULLMENUNUM(0, 0, NOSUB) &&
                               !strcmp(aeth_menu_userdata(w, m->Code), "open"));

    /* the disabled item gives MENUNULL */
    mouse(t1, 5, 2);
    mouse(t1 + 10, ITEM_Y(1), 2);
    mouse(t1 + 10, ITEM_Y(1), 0);
    m = pick();
    expect("wyłączona pozycja: MENUNULL", m && m->Code == MENUNULL);

    /* Widok > Pokaż > Wszystkie pliki: the sub menu, and the mutual exclusion */
    mouse(t2, 5, 2);
    mouse(t2 + 10, ITEM_Y(0), 2);
    /* the sub box: right of the menu box, its first item level with the item */
    int sub_x = 0;
    {
        /* the menu box width as the display computes it: wide enough for "Pokaż" and the » */
        int lw = aeth_text_length(f, "Pokaż", -1), lw2 = aeth_text_length(f, "Siatka", -1);
        sub_x = (t2 - 8) + 8 + 14 + (lw > lw2 ? lw : lw2) + 16 + 8 - 12 + 20;
    }
    mouse(sub_x, ITEM_Y(0), 2);
    mouse(sub_x, ITEM_Y(1), 2);
    shot(prefix, "2-podmenu");
    mouse(sub_x, ITEM_Y(1), 0);
    m = pick();
    expect("Widok > Pokaż > Wszystkie pliki", m && m->Code == FULLMENUNUM(1, 0, 1) && (m->MenuFlags & CHECKED));
    /* now "Tylko ikony" is unchecked: picking it checks it again */
    mouse(t2, 5, 2);
    mouse(t2 + 10, ITEM_Y(0), 2);
    mouse(sub_x, ITEM_Y(0), 2);
    shot(prefix, "3-wykluczanie");
    mouse(sub_x, ITEM_Y(0), 0);
    m = pick();
    expect("wzajemne wykluczanie", m && m->Code == FULLMENUNUM(1, 0, 0) && (m->MenuFlags & CHECKED));

    /* the toggle: on, then off */
    for (int round = 0; round < 2; round++)
    {
        mouse(t2, 5, 2);
        mouse(t2 + 10, ITEM_Y(1), 2);
        mouse(t2 + 10, ITEM_Y(1), 0);
        m = pick();
        expect(round ? "Siatka wyłączona" : "Siatka włączona",
               m && m->Code == FULLMENUNUM(1, 1, NOSUB) && !!(m->MenuFlags & CHECKED) == !round);
    }

    /* Amiga+Q (the left Windows key) */
    mouse(300, 200, 1);
    mouse(300, 200, 0);
    send((struct dmsg){ .type = DM_INJECT_KEY, .a = KEY_LEFTMETA, .b = 1 });
    send((struct dmsg){ .type = DM_INJECT_KEY, .a = KEY_Q, .b = 1 });
    send((struct dmsg){ .type = DM_INJECT_KEY, .a = KEY_Q, .b = 0 });
    send((struct dmsg){ .type = DM_INJECT_KEY, .a = KEY_LEFTMETA, .b = 0 });
    m = pick();
    expect("skrót Amiga+Q", m && m->Code == FULLMENUNUM(0, 3, NOSUB));

    /* outside every menu: MENUNULL */
    mouse(t1, 5, 2);
    mouse(700, 500, 2);
    mouse(700, 500, 0);
    m = pick();
    expect("puszczenie poza menu", m && m->Code == MENUNULL);
    shot(prefix, "4-po");
    aeth_close_window(w);
    return fails ? 3 : 0;
}
