/*
 * AetherOS — Workbench test: the backdrop with volumes, a drawer opened by a double click, the list
 * view from the menu, Amiga+K, then Quit with its requester.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *   wb_test WORKBENCH OUT_PREFIX     (aether-display mem:960x600 running, AETHER_RUN set)
 */
#define _GNU_SOURCE
#include <aether/intuition.h>
#include "../lib/display_proto.h"

#include <linux/input-event-codes.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

int aeth_display_test(const struct dmsg *m);

static void send(struct dmsg m) { aeth_display_test(&m); usleep(20000); }
static void mouse(int x, int y, int b) { send((struct dmsg){ .type = DM_INJECT_MOUSE, .a = x, .b = y, .c = b }); }
static void click(int x, int y) { mouse(x, y, 0); mouse(x, y, 1); mouse(x, y, 0); }
static void key(int code, int down) { send((struct dmsg){ .type = DM_INJECT_KEY, .a = code, .b = down }); }
static void shot(const char *prefix, const char *name)
{
    struct dmsg m = { .type = DM_SCREENSHOT };
    snprintf(m.text, sizeof(m.text), "%s-%s.ppm", prefix, name);
    send(m);
    usleep(200000);
}

int main(int argc, char **argv)
{
    if (argc < 3 || aeth_intuition_open() < 0)
        return 1;
    pid_t wb = fork();
    if (wb == 0)
    {
        execl(argv[1], "Workbench", (char *)NULL);
        _exit(127);
    }
    usleep(700000);
    shot(argv[2], "1-tlo");
    struct AFont *f = aeth_screen_font();
    int bar = f->height + 4;
    /* the first volume (System): top right */
    int ix = 960 - 100 - 8 + 50, iy = bar + 8 + 18;
    click(ix, iy);
    usleep(50000);
    click(ix, iy);
    usleep(500000);
    shot(argv[2], "2-szuflada");
    /* the drawer is the active window; its menu: Okno (2nd title) > Widok > Nazwy */
    int t2 = 4 + aeth_text_length(f, "Workbench", -1) + 16 + 8;
    mouse(500, 400, 2);
    mouse(t2, 4, 2);
    int ih = f->height + 2, y0 = bar - 1 + 2;
    /* Okno: Nowa, Otwórz nadrzędną, Zamknij, Uaktualnij, Zaznacz, Uporządkuj, Pokaż, Widok */
    int widok_y = y0 + 7 * ih + ih / 2;
    mouse(t2 + 10, widok_y, 2);
    /* the sub box: right of the menu box; the second entry */
    int mw = 0;
    const char *items[] = { "Nowa szuflada…", "Otwórz nadrzędną", "Zamknij", "Uaktualnij", "Zaznacz wszystko", "Uporządkuj" };
    for (int i = 0; i < 6; i++) { int l = aeth_text_length(f, items[i], -1); if (l > mw) mw = l; }
    int kw = f->height + 4 + aeth_text_length(f, "N", -1);
    int box_w = 8 + 14 + mw + 16 + kw + 16 + 8;
    int sx = (t2 - 8) + box_w - 12 + 30;
    mouse(sx, widok_y, 2);
    mouse(sx, widok_y + ih, 2);
    shot(argv[2], "3-menu");
    mouse(sx, widok_y + ih, 0);
    usleep(300000);
    shot(argv[2], "4-nazwy");
    /* Amiga+K closes the drawer */
    key(KEY_LEFTMETA, 1); key(KEY_K, 1); key(KEY_K, 0); key(KEY_LEFTMETA, 0);
    usleep(300000);
    shot(argv[2], "5-zamknieta");
    /* Amiga+Q: the requester, Return answers "Zakończ" */
    key(KEY_LEFTMETA, 1); key(KEY_Q, 1); key(KEY_Q, 0); key(KEY_LEFTMETA, 0);
    usleep(400000);
    shot(argv[2], "6-pytanie");
    key(KEY_ENTER, 1); key(KEY_ENTER, 0);
    int st = -1;
    for (int i = 0; i < 40; i++)
    {
        if (waitpid(wb, &st, WNOHANG) == wb)
            break;
        st = -1;
        usleep(50000);
    }
    if (st == -1)
    {
        fprintf(stderr, "wb: Workbench did not quit\n");
        kill(wb, SIGKILL);
        return 2;
    }
    return WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : 3;
}
