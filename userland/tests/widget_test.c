/*
 * AetherOS — widgets: layout with a label column, a slider linked both ways with a number,
 * Tab between fields, a list with a double click, buttons; resizing lays the window out again.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   widget_test OUT_PREFIX     (aether-display mem:960x600 running, AETHER_RUN set)
 */
#define _GNU_SOURCE
#include <aether/widget.h>
#include "../lib/display_proto.h"

#include <linux/input-event-codes.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int aeth_display_test(const struct dmsg *m);
static void send(struct dmsg m) { aeth_display_test(&m); usleep(12000); }
static int ox, oy;              /* the window's inside on the screen */
static AWWindow *win;
static void mouse(int x, int y, int b) { send((struct dmsg){ .type = DM_INJECT_MOUSE, .a = ox + x, .b = oy + y, .c = b }); }
static void click_w(AWidget *w, int dx) { int x = w->x + (dx ? dx : w->w / 2), y = w->y + w->h / 2; mouse(x, y, 0); mouse(x, y, 1); mouse(x, y, 0); }
static void type(const char *s)
{
    while (*s)
    {
        struct dmsg m = { .type = DM_INJECT_KEY, .a = KEY_A, .b = 1 };
        int l = 1;
        while (s[l] && ((unsigned char)s[l] & 0xC0) == 0x80) l++;
        memcpy(m.text, s, (size_t)l);
        send(m);
        m.b = 0; m.text[0] = 0;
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
/* the events that came; the last one for `id` in *out */
static int events(int id, AWEvent *out)
{
    int got = 0;
    AWEvent ev;
    for (int idle = 0; idle < 6;)
    {
        struct AIntuiMessage *m = aeth_get_imsg();
        if (!m) { idle++; usleep(15000); continue; }
        idle = 0;
        while (aw_window_handle(win, m, &ev))
        {
            if (ev.id == id && ev.kind == AWV_CHANGED) { *out = ev; got = 1; }
            m = NULL;
        }
    }
    return got;
}
static int fails;
static void expect(const char *what, int ok) { printf("%s: %s\n", what, ok ? "ok" : "BŁĄD"); if (!ok) fails++; }

enum { ID_NAME = 1, ID_PASS, ID_VOL, ID_NUM, ID_CHK, ID_LANG, ID_LIST, ID_VIEW, ID_SAVE, ID_CANCEL };

int main(int argc, char **argv)
{
    const char *prefix = argc > 1 ? argv[1] : "/tmp/w";
    if (aeth_intuition_open() < 0)
        return 1;
    static const char *langs[] = { "Polski", "English", "Deutsch" };
    static const char *items[] = { "Ram Disk", "System", "Work", "ESP", "Pendrive", "Archiwum", "Zdjęcia", "Muzyka", "Filmy" };
    static const char *views[] = { "Ikony", "Nazwy" };
    AWidget *name = aw_id(aw_string("", 40), ID_NAME);
    AWidget *pass = aw_id(aw_password(63), ID_PASS);
    AWidget *vol = aw_id(aw_slider(0, 64, 32), ID_VOL);
    AWidget *num = aw_id(aw_integer(0, 64, 32), ID_NUM);
    aw_link(vol, num);
    aw_link(num, vol);
    AWidget *chk = aw_id(aw_checkbox("Włączone", 0), ID_CHK);
    AWidget *lang = aw_id(aw_chooser(langs, 3, 0), ID_LANG);
    AWidget *list = aw_id(aw_list(items, 9, 5), ID_LIST);
    AWidget *view = aw_id(aw_radio(views, 2, 0), ID_VIEW);
    AWidget *save = aw_button("Zapisz", ID_SAVE);
    AWidget *root = aw_vgroup(0,
        aw_group_title(aw_vgroup(0,
            aw_labeled("Nazwa", name),
            aw_labeled("Hasło", pass),
            aw_labeled("Głośność", aw_hgroup(0, vol, num, NULL)),
            aw_labeled("Język", lang),
            chk, NULL), "Ustawienia"),
        aw_hgroup(0, list, aw_labeled("Widok", view), NULL),
        aw_hgroup(AW_EQUAL, save, aw_space(), aw_button("Anuluj", ID_CANCEL), NULL),
        NULL);
    win = aw_window_open_at("Widżety", root, AW_CLOSE | AW_SIZE, 100, 40);
    if (!win)
        return 2;
    ox = 100 + 4;
    oy = 40 + aw_font()->height + 6;
    usleep(100000);
    shot(prefix, "1-uklad");
    AWEvent ev;
    expect("układ: etykiety w jednej kolumnie", name->x == pass->x && pass->x == lang->x && name->x > 60);
    expect("układ: przyciski równej szerokości", save->w == root->kids[2]->kids[2]->w);

    /* the first text field has the cursor; type, Tab, type, Return */
    type("Zażółć");
    type("\t");
    expect("Tab: pole Nazwa zgłoszone", events(ID_NAME, &ev) && !strcmp(aw_get_text(name), "Zażółć"));
    type("tajne\r");
    expect("hasło", events(ID_PASS, &ev) && !strcmp(aw_get_text(pass), "tajne"));
    /* the slider to the right end: the number follows */
    mouse(vol->x + 2, vol->y + vol->h / 2, 0);
    AWidget *v = vol;
    int kx = v->x + 2 + (v->w - 4 - 14) / 2 + 5;
    mouse(kx, v->y + v->h / 2, 1);
    mouse(kx + 400, v->y + v->h / 2, 1);
    mouse(kx + 400, v->y + v->h / 2, 0);
    expect("suwak → liczba", events(ID_VOL, &ev) && aw_get(vol) == 64 && aw_get(num) == 64 && !strcmp(aw_get_text(num), "64"));
    /* the number: 10, Return; the slider follows */
    click_w(num, 0);
    struct dmsg m = { .type = DM_INJECT_KEY, .a = KEY_A, .b = 1 };
    m.text[0] = 'x';
    m.a = KEY_X;
    /* clear with Amiga+X */
    send((struct dmsg){ .type = DM_INJECT_KEY, .a = KEY_LEFTMETA, .b = 1 });
    send((struct dmsg){ .type = DM_INJECT_KEY, .a = KEY_X, .b = 1 });
    send((struct dmsg){ .type = DM_INJECT_KEY, .a = KEY_X, .b = 0 });
    send((struct dmsg){ .type = DM_INJECT_KEY, .a = KEY_LEFTMETA, .b = 0 });
    type("10\r");
    expect("liczba → suwak", events(ID_NUM, &ev) && aw_get(num) == 10 && aw_get(vol) == 10);
    click_w(chk, 8);
    expect("checkbox", events(ID_CHK, &ev) && aw_get(chk) == 1);
    click_w(lang, 0);
    expect("chooser", events(ID_LANG, &ev) && aw_get(lang) == 1);
    /* the list: the third entry, then a double click */
    int ry = list->y + 2 + 2 * (aw_font()->height + 2) + 4;
    mouse(list->x + 20, ry, 0); mouse(list->x + 20, ry, 1); mouse(list->x + 20, ry, 0);
    expect("lista: wybór", events(ID_LIST, &ev) && ev.value == 2 && !ev.dbl);
    mouse(list->x + 20, ry, 1); mouse(list->x + 20, ry, 0);
    expect("lista: podwójne kliknięcie", events(ID_LIST, &ev) && ev.value == 2 && ev.dbl);
    click_w(view, 0);
    mouse(view->x + 5, view->y + view->h * 3 / 4, 0); mouse(view->x + 5, view->y + view->h * 3 / 4, 1); mouse(view->x + 5, view->y + view->h * 3 / 4, 0);
    expect("radio", events(ID_VIEW, &ev) && aw_get(view) == 1);
    shot(prefix, "2-po");
    /* bigger window: the list and the fields take the room */
    int lw = list->w, nw = name->w;
    struct AWindow *aw = aw_window_win(win);
    /* the 3.2 frame: left 4, right 20 (sizing gadget in its bottom corner), title font + 4, bottom 4 */
    int sx = 100 + aw->Width + 4 + 20 - 6, sy = 40 + aw->Height + aw_font()->height + 4 + 4 - 6;
    send((struct dmsg){ .type = DM_INJECT_MOUSE, .a = sx, .b = sy, .c = 0 });
    send((struct dmsg){ .type = DM_INJECT_MOUSE, .a = sx, .b = sy, .c = 1 });
    send((struct dmsg){ .type = DM_INJECT_MOUSE, .a = sx + 200, .b = sy + 120, .c = 1 });
    send((struct dmsg){ .type = DM_INJECT_MOUSE, .a = sx + 200, .b = sy + 120, .c = 0 });
    events(-1, &ev);
    shot(prefix, "3-wieksze");
    expect("większe okno: lista i pola szersze", list->w > lw && name->w > nw);
    click_w(save, 0);
    expect("przycisk", events(ID_SAVE, &ev));
    aw_window_close(win);
    return fails ? 3 : 0;
}
