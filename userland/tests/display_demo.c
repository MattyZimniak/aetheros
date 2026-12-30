/*
 * AetherOS — a test program for aether-display in memory mode: two windows, text, clicks, a drag,
 * a resize, the close gadget; screenshots along the way.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   display_demo OUT_PREFIX      (aether-display mem:WxH must be running, AETHER_RUN set)
 */
#define _GNU_SOURCE
#include <aether/intuition.h>
#include "../lib/display_proto.h"

#include <linux/input-event-codes.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int aeth_display_test(const struct dmsg *m);

static void shot(const char *prefix, const char *name)
{
    struct dmsg m = { .type = DM_SCREENSHOT };
    snprintf(m.text, sizeof(m.text), "%s-%s.ppm", prefix, name);
    aeth_display_test(&m);
    usleep(150000);
}

static void mouse(int x, int y, int buttons)
{
    struct dmsg m = { .type = DM_INJECT_MOUSE, .a = x, .b = y, .c = buttons };
    aeth_display_test(&m);
    usleep(30000);
}

static void fill(struct AWindow *w, const char *who)
{
    struct ARastPort *rp = &w->rp;
    rp->apen = PEN_BACKGROUND;
    aeth_rect_fill(rp, 0, 0, w->Width - 1, w->Height - 1);
    rp->apen = PEN_TEXT;
    char line[128];
    snprintf(line, sizeof(line), "%s: %dx%d", who, w->Width, w->Height);
    aeth_move(rp, 8, 8 + rp->font->baseline);
    aeth_text(rp, line, -1);
    aeth_move(rp, 8, 8 + rp->font->height + rp->font->baseline);
    aeth_text(rp, "Zażółć gęślą jaźń — ĄĆĘŁŃÓŚŹŻ", -1);
    aeth_bevel(rp, 8, 8 + 2 * rp->font->height + 6, 120, 24, 0);
    aeth_move(rp, 20, 8 + 2 * rp->font->height + 6 + 4 + rp->font->baseline);
    aeth_text(rp, "Przycisk", -1);
    aeth_refresh_window(w, 0, 0, 0, 0);
}

int main(int argc, char **argv)
{
    const char *prefix = argc > 1 ? argv[1] : "/tmp/demo";
    if (aeth_intuition_open() < 0)
    {
        fprintf(stderr, "no display\n");
        return 1;
    }
    struct AWindow *a = aeth_open_window(40, 60, 420, 160, "Okno pierwsze", WFLG_STANDARD, IDCMP_VANILLAKEY | IDCMP_MOUSEBUTTONS);
    struct AWindow *b = aeth_open_window(260, 150, 380, 180, "Drugie okno: Shell", WFLG_STANDARD, IDCMP_VANILLAKEY);
    if (!a || !b)
        return 2;
    fill(a, "Pierwsze");
    fill(b, "Drugie");
    usleep(100000);
    shot(prefix, "1-dwa-okna");

    /* click inside the first window: it becomes active (and stays behind) */
    mouse(100, 140, 1);
    mouse(100, 140, 0);
    int got_click = 0;
    for (int i = 0; i < 10; i++)
    {
        struct AIntuiMessage *m = aeth_get_imsg();
        if (!m) { usleep(20000); continue; }
        if (m->Class == IDCMP_MOUSEBUTTONS && m->Code == SELECTDOWN && m->IDCMPWindow == a)
            got_click = 1;
    }
    printf("click inside window 1: %s\n", got_click ? "ok" : "MISSING");
    shot(prefix, "2-aktywne-pierwsze");

    /* depth gadget of the first window: to the front */
    int dx = 40 + 4 + 420 + 20 - 10, dy = 60 + 6;          /* the 3.2 frame: right border 20 */
    mouse(dx, dy, 1);
    mouse(dx, dy, 0);
    shot(prefix, "3-pierwsze-na-wierzchu");

    /* drag the second window by its title bar (right of the first window, which is in front now) */
    mouse(560, 160, 1);
    mouse(620, 300, 1);
    mouse(660, 420, 0);
    shot(prefix, "4-przeciagniete");

    /* size the first window from its bottom-right gadget */
    int sx = 40 + 4 + 420 + 20 - 6, sy = 60 + 20 + 160 + 4 - 6;
    mouse(sx, sy, 1);
    mouse(sx + 120, sy + 80, 1);
    mouse(sx + 120, sy + 80, 0);
    int newsize = 0;
    for (int i = 0; i < 20 && !newsize; i++)
    {
        struct AIntuiMessage *m = aeth_get_imsg();
        if (!m) { usleep(20000); continue; }
        if (m->Class == IDCMP_NEWSIZE && m->IDCMPWindow == a)
            newsize = 1;
    }
    printf("new size: %s %dx%d\n", newsize ? "ok" : "MISSING", a->Width, a->Height);
    fill(a, "Pierwsze");
    usleep(100000);
    shot(prefix, "5-wieksze");

    /* close gadget of the second window: dragged by (+100, +260), then kept on the screen (600 - 204) */
    struct AIntuiMessage *m;
    int closed = 0;
    mouse(360 + 8, 396 + 8, 1);
    mouse(360 + 8, 396 + 8, 0);
    for (int i = 0; i < 20 && !closed; i++)
    {
        m = aeth_get_imsg();
        if (!m) { usleep(20000); continue; }
        if (m->Class == IDCMP_CLOSEWINDOW && m->IDCMPWindow == b)
            closed = 1;
    }
    printf("close gadget: %s\n", closed ? "ok" : "MISSING");
    if (closed)
        aeth_close_window(b);
    usleep(100000);
    shot(prefix, "6-zamkniete");
    aeth_close_window(a);

    /* a border scroller: the down arrow moves the top by an eighth of what shows */
    struct AWindow *c = aeth_open_window(500, 100, 200, 100, "Przewijanie", WFLG_STANDARD | WFLG_VSCROLL, IDCMP_IDCMPUPDATE);
    int scrolled = 0;
    if (c)
    {
        aeth_set_scroller(c, 0, 1000, 100, 0);
        usleep(100000);
        /* outer 224×124: the down arrow above the size gadget, at the right */
        mouse(500 + 224 - 10, 100 + 124 - 20 - 10, 1);
        mouse(500 + 224 - 10, 100 + 124 - 20 - 10, 0);
        for (int i = 0; i < 20 && !scrolled; i++)
        {
            m = aeth_get_imsg();
            if (!m) { usleep(20000); continue; }
            if (m->Class == IDCMP_IDCMPUPDATE && m->Code == 0 && m->MouseX == 12)
                scrolled = 1;
        }
        printf("scroller: %s\n", scrolled ? "ok" : "MISSING");
        shot(prefix, "7-przewijanie");
        aeth_close_window(c);
    }
    return (got_click && newsize && closed && scrolled) ? 0 : 3;
}
