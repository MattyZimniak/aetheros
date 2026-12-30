/*
 * AetherOS — gadtools test: every gadget kind in a window, driven by injected mouse and keys.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   gadget_test OUT_PREFIX     (aether-display mem:960x600 running, AETHER_RUN set)
 */
#define _GNU_SOURCE
#include <aether/gadtools.h>
#include "../lib/display_proto.h"

#include <linux/input-event-codes.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int aeth_display_test(const struct dmsg *m);

static struct AWindow *win;
static struct AGadList *gl;
static int wx, wy;                       /* the inside's top left on the screen */

static void send(struct dmsg m)
{
    aeth_display_test(&m);
    usleep(15000);
}

static void click(int x, int y)
{
    send((struct dmsg){ .type = DM_INJECT_MOUSE, .a = wx + x, .b = wy + y, .c = 0 });
    send((struct dmsg){ .type = DM_INJECT_MOUSE, .a = wx + x, .b = wy + y, .c = 1 });
    send((struct dmsg){ .type = DM_INJECT_MOUSE, .a = wx + x, .b = wy + y, .c = 0 });
}

static void type(const char *s)
{
    while (*s)
    {
        struct dmsg m = { .type = DM_INJECT_KEY, .a = KEY_A, .b = 1 };
        int l = 1;
        while (s[l] && ((unsigned char)s[l] & 0xC0) == 0x80)
            l++;
        memcpy(m.text, s, (size_t)l);
        send(m);
        m.b = 0;
        m.text[0] = 0;
        send(m);
        s += l;
    }
}

static void shot(const char *prefix, const char *name)
{
    struct dmsg m = { .type = DM_SCREENSHOT };
    snprintf(m.text, sizeof(m.text), "%s-%s.ppm", prefix, name);
    send(m);
    usleep(150000);
}

/* the events of what was sent: the last gadget event, or 0 */
static int pump(struct AGadEvent *last)
{
    int got = 0;
    struct AGadEvent ev;
    for (int idle = 0; idle < 8;)
    {
        struct AIntuiMessage *m = aeth_get_imsg();
        if (!m)
        {
            idle++;
            usleep(15000);
            continue;
        }
        idle = 0;
        if (ag_handle(gl, m, &ev))
        {
            *last = ev;
            got = 1;
        }
    }
    return got;
}

static int fails;
static void expect(const char *what, int ok)
{
    printf("%s: %s\n", what, ok ? "ok" : "BŁĄD");
    if (!ok)
        fails++;
}

enum { ID_NAME = 1, ID_PASS, ID_NUM, ID_CHECK, ID_CYCLE, ID_SLIDER, ID_LIST, ID_MX, ID_OK };

int main(int argc, char **argv)
{
    const char *prefix = argc > 1 ? argv[1] : "/tmp/gad";
    if (aeth_intuition_open() < 0)
        return 1;
    win = aeth_open_window(100, 60, 560, 400, "Gadżety", WFLG_STANDARD, AG_IDCMP);
    if (!win)
        return 2;
    /* the inside on the screen: left border 4, top border = screen font height + 6 */
    struct AFont *sf = aeth_screen_font();
    wx = 100 + 4;
    wy = 60 + sf->height + 6;
    struct ARastPort *rp = &win->rp;
    rp->apen = PEN_BACKGROUND;
    aeth_rect_fill(rp, 0, 0, win->Width - 1, win->Height - 1);

    gl = ag_new(win);
    int h = ag_std_height(gl), lx = 110;
    struct AGadget *name = ag_add(gl, STRING_KIND, lx, 10, 220, 0, "Nazwa", ID_NAME);
    struct AGadget *pass = ag_add(gl, STRING_KIND, lx, 10 + (h + 6), 220, 0, "Hasło", ID_PASS);
    pass->secret = 1;
    struct AGadget *num = ag_add(gl, INTEGER_KIND, lx, 10 + 2 * (h + 6), 80, 0, "Liczba", ID_NUM);
    ag_set_range(num, 0, 100);
    struct AGadget *chk = ag_add(gl, CHECKBOX_KIND, lx, 10 + 3 * (h + 6), 0, 0, "Włączone", ID_CHECK);
    static const char *cyc[] = { "Polski", "English", "Deutsch" };
    struct AGadget *cy = ag_add(gl, CYCLE_KIND, lx, 10 + 4 * (h + 6), 160, 0, "Język", ID_CYCLE);
    ag_set_labels(cy, cyc, 3);
    struct AGadget *sl = ag_add(gl, SLIDER_KIND, lx, 10 + 5 * (h + 6), 220, 0, "Głośność", ID_SLIDER);
    ag_set_range(sl, 0, 64);
    static const char *items[] = { "Ram Disk", "System", "Work", "ESP", "Pendrive", "Dysk sieciowy",
                                   "Archiwum", "Zdjęcia", "Muzyka", "Filmy", "Dokumenty", "Gry" };
    struct AGadget *lv = ag_add(gl, LISTVIEW_KIND, 350, 10, 190, 6 * (sf->height + 2) + 4, "", ID_LIST);
    ag_set_labels(lv, items, 12);
    static const char *mx[] = { "Ikony", "Nazwy", "Daty" };
    struct AGadget *rad = ag_add(gl, MX_KIND, 350, 10 + 7 * (sf->height + 2) + 30, 0, 0, "Pokaż", ID_MX);
    ag_set_labels(rad, mx, 3);
    struct AGadget *ok = ag_add(gl, BUTTON_KIND, 10, 400 - h - 10, 100, 0, "Zapisz", ID_OK);
    ag_render(gl);
    usleep(100000);

    struct AGadEvent ev;
    /* string: click, type Polish text, Enter */
    click(lx + 10, 10 + h / 2);
    type("Zażółć");
    type("\r");
    expect("pole tekstowe (UTF-8)", pump(&ev) && ev.id == ID_NAME && !strcmp(ag_text(name), "Zażółć"));
    /* backspace removes one character (two bytes) */
    click(lx + 10, 10 + h / 2);
    send((struct dmsg){ .type = DM_INJECT_KEY, .a = KEY_END, .b = 1 });
    send((struct dmsg){ .type = DM_INJECT_KEY, .a = KEY_END, .b = 0 });
    type("\b\r");
    expect("Backspace usuwa cały znak", pump(&ev) && !strcmp(ag_text(name), "Zażół"));
    /* the password: dots on screen, text kept */
    click(lx + 10, 10 + (h + 6) + h / 2);
    type("tajne\t");
    expect("hasło + Tab do następnego pola", pump(&ev) && ev.id == ID_PASS && !strcmp(ag_text(pass), "tajne") &&
                                            gl->active == num);
    type("\b250\r");
    expect("liczba ograniczona do 100", pump(&ev) && ev.id == ID_NUM && num->value == 100);
    click(lx + 5, 10 + 3 * (h + 6) + h / 2);
    expect("checkbox", pump(&ev) && ev.id == ID_CHECK && chk->value == 1);
    click(lx + 20, 10 + 4 * (h + 6) + h / 2);
    expect("cycle", pump(&ev) && ev.id == ID_CYCLE && cy->value == 1);
    /* the slider: drag the knob to the right end */
    int sy = 10 + 5 * (h + 6) + h / 2;
    send((struct dmsg){ .type = DM_INJECT_MOUSE, .a = wx + lx + 4, .b = wy + sy, .c = 1 });
    send((struct dmsg){ .type = DM_INJECT_MOUSE, .a = wx + lx + 120, .b = wy + sy, .c = 1 });
    send((struct dmsg){ .type = DM_INJECT_MOUSE, .a = wx + lx + 400, .b = wy + sy, .c = 1 });
    send((struct dmsg){ .type = DM_INJECT_MOUSE, .a = wx + lx + 400, .b = wy + sy, .c = 0 });
    expect("suwak przeciągnięty do końca", pump(&ev) && ev.id == ID_SLIDER && sl->value == 64);
    /* the list: one click selects, two quick ones are a double click */
    int ry = 10 + 2 + 2 * (sf->height + 2) + 4;
    click(360, ry);
    expect("lista: wybór", pump(&ev) && ev.id == ID_LIST && lv->value == 2 && !ev.dbl);
    click(360, ry);
    expect("lista: podwójne kliknięcie", pump(&ev) && ev.id == ID_LIST && ev.dbl);
    /* the scroller's down arrow */
    click(350 + 190 - 8, 10 + lv->h - 8);
    pump(&ev);
    expect("lista: przewijanie strzałką", lv->top == 1);
    click(355, rad->y + rad->h * 2 + rad->h / 2);
    expect("przyciski MX", pump(&ev) && ev.id == ID_MX && rad->value == 2);
    shot(prefix, "1-wszystkie");
    click(30, ok->y + h / 2);
    expect("przycisk", pump(&ev) && ev.id == ID_OK);
    ag_free(gl);
    aeth_close_window(win);
    return fails ? 3 : 0;
}
