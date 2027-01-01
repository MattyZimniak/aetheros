/*
 * AetherOS — ReAction classes: clicktab with pages, fuelgauge, scroller, palette, speedbar,
 * gradientslider, tapedeck, datebrowser, glyph, led, bevel, bitmap.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   reaction_test OUT_PREFIX     (aether-display running, AETHER_RUN set)
 */
#define _GNU_SOURCE
#include <aether/reaction.h>
#include "../lib/display_proto.h"

#include <aether/dos.h>

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <string.h>
#include <unistd.h>

int aeth_display_test(const struct dmsg *m);
static void send(struct dmsg m) { aeth_display_test(&m); usleep(12000); }
static int ox, oy;
static AWWindow *win;
static void mouse(int x, int y, int b) { send((struct dmsg){ .type = DM_INJECT_MOUSE, .a = ox + x, .b = oy + y, .c = b }); }
static void click(int x, int y) { mouse(x, y, 0); mouse(x, y, 1); mouse(x, y, 0); }
static void click_w(AWidget *w, int dx, int dy) { click(w->x + dx, w->y + dy); }
static void shot(const char *prefix, const char *name)
{
    struct dmsg m = { .type = DM_SCREENSHOT };
    snprintf(m.text, sizeof(m.text), "%s-%s.ppm", prefix, name);
    send(m);
    usleep(150000);
}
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

enum { ID_TABS = 1, ID_FUEL, ID_SCROLL, ID_PAL, ID_SPEED, ID_GRAD, ID_TAPE, ID_DATE, ID_LB, ID_GETFILE, ID_GETCOL };

/* the requesters wait for an answer: a second thread plays the user, by the layout dumps */
static char dumpdir[256];
static const char *shot_prefix;
struct lw { char cls[32], label[64], text[256]; int id, x, y, w, h; };
static int find_widget(const char *title, const char *cls, const char *text, struct lw *out)
{
    char p[600], ln[1024];
    snprintf(p, sizeof(p), "%s/%s.layout", dumpdir, title);
    FILE *f = fopen(p, "r");
    if (!f)
        return 0;
    int got = 0;
    while (!got && fgets(ln, sizeof(ln), f))
    {
        struct lw w = { 0 };
        char *t[8], *save = NULL, *q = ln;
        int n = 0;
        ln[strcspn(ln, "\n")] = 0;
        for (char *c = q; n < 8; c = NULL)
        {
            char *tok = strsep(&q, "\t");
            (void)c; (void)save;
            if (!tok) break;
            t[n++] = tok;
        }
        if (n < 8)
            continue;
        snprintf(w.cls, sizeof(w.cls), "%s", t[0]);
        snprintf(w.text, sizeof(w.text), "%s", t[2]);
        w.x = atoi(t[4]); w.y = atoi(t[5]); w.w = atoi(t[6]); w.h = atoi(t[7]);
        if (!strcmp(w.cls, cls) && (!text || !strcmp(w.text, text)))
        {
            *out = w;
            got = 1;
        }
    }
    fclose(f);
    return got;
}
static void sclick(int x, int y)
{
    struct dmsg m = { .type = DM_INJECT_MOUSE, .a = x, .b = y, .c = 0 };
    aeth_display_test(&m); usleep(30000);
    m.c = 1; aeth_display_test(&m); usleep(30000);
    m.c = 0; aeth_display_test(&m); usleep(60000);
}
static int wait_layout(const char *title, const char *cls, const char *text, struct lw *out)
{
    for (int i = 0; i < 200; i++)
    {
        if (find_widget(title, cls, text, out))
            return 1;
        usleep(20000);
    }
    return 0;
}
static void *file_user(void *arg)
{
    (void)arg;
    struct lw l, ok;
    if (!wait_layout("Wybierz plik", "listbrowser", NULL, &l) || !wait_layout("Wybierz plik", "button", "OK", &ok))
        return NULL;
    usleep(300000);
    int rh = aw_font()->height + 2;
    sclick(l.x + 40, l.y + 2 + 2 * rh + rh / 2);        /* b.txt: after the drawer sub and a.txt */
    shot(shot_prefix, "asl-file");
    sclick(ok.x + ok.w / 2, ok.y + ok.h / 2);
    return NULL;
}
static void *colour_user(void *arg)
{
    (void)arg;
    struct lw hex, ok;
    if (!wait_layout("Wybierz kolor", "string", NULL, &hex) || !wait_layout("Wybierz kolor", "button", "OK", &ok))
        return NULL;
    usleep(300000);
    shot(shot_prefix, "asl-colour");
    sclick(ok.x + ok.w / 2, ok.y + ok.h / 2);
    return NULL;
}

int main(int argc, char **argv)
{
    const char *prefix = argc > 1 ? argv[1] : "/tmp/r";
    shot_prefix = prefix;
    snprintf(dumpdir, sizeof(dumpdir), "/tmp/aether-rt.XXXXXX");
    if (!mkdtemp(dumpdir))
        return 1;
    setenv("AETHER_LAYOUT_DUMP", dumpdir, 1);
    if (aeth_intuition_open() < 0)
        return 1;
    static const char *tabs[] = { "Gadżety", "Obrazy", "Kalendarz", "Pliki" };
    static const char *tools[] = { "Nowy", "Otwórz", "Zapisz", "Drukuj" };
    static const uint32_t cols[16] = { 0x121010, 0x1C1919, 0x2E1414, 0x3A3331, 0x8F857E, 0xD8CFC7, 0xF0E6DE, 0xC84630,
                                       0xE05D44, 0x6E9E6E, 0xD18F3B, 0xD94141, 0x3B6EA5, 0x7A5BA8, 0x2F8F8F, 0x000000 };
    static uint32_t pic[32 * 32];
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++)
        {
            int dx = x - 16, dy = y - 16, r2 = dx * dx + dy * dy;
            pic[y * 32 + x] = r2 < 196 ? (0xFF000000u | (r2 < 64 ? 0xE05D44 : 0xC84630)) : r2 < 225 ? 0x80C84630 : 0;
        }

    AWidget *fuel = aw_id(aw_fuelgauge(0, 100, 40), ID_FUEL);
    AWidget *scr = aw_id(aw_scroller(1, 100, 20, 0), ID_SCROLL);
    AWidget *pal = aw_id(aw_palette(cols, 16, 7), ID_PAL);
    AWidget *speed = aw_id(aw_speedbar(tools, 4), ID_SPEED);
    AWidget *grad = aw_id(aw_gradientslider(1, 0x121010, 0xC84630, 255, 128), ID_GRAD);
    AWidget *tape = aw_id(aw_tapedeck(), ID_TAPE);
    AWidget *date = aw_id(aw_datebrowser(2027, 1, 1), ID_DATE);
    AWidget *led = aw_led(5, 0);
    aw_set_text(led, "22:15");

    AWidget *page1 = aw_vgroup(0,
        speed,
        aw_labeled("Postęp", fuel),
        aw_labeled("Przewijanie", scr),
        aw_labeled("Jasność", grad),
        aw_labeled("Kolor", pal),
        aw_labeled("Odtwarzacz", aw_hgroup(0, tape, aw_space(), NULL)),
        NULL);
    AWidget *page2 = aw_vgroup(0,
        aw_hgroup(0, aw_glyph(AW_GLYPH_UP), aw_glyph(AW_GLYPH_DOWN), aw_glyph(AW_GLYPH_LEFT), aw_glyph(AW_GLYPH_RIGHT),
                  aw_glyph(AW_GLYPH_POPUP), aw_glyph(AW_GLYPH_DROPDOWN), aw_glyph(AW_GLYPH_CHECK),
                  aw_glyph(AW_GLYPH_RETURN), aw_glyph(AW_GLYPH_DRAWER), aw_glyph(AW_GLYPH_FILE),
                  aw_glyph(AW_GLYPH_FONT), aw_glyph(AW_GLYPH_SCREEN), aw_space(), NULL),
        aw_separator(0),
        aw_hgroup(0, aw_image(pic, 32, 32), aw_separator(1), aw_led(3, 128), aw_space(), NULL),
        NULL);
    AWidget *page3 = aw_hgroup(0, date, aw_vgroup(0, led, aw_label("Styczeń 2027"), aw_space(), NULL), NULL);
    /* a listbrowser with columns, a title bar and a tree */
    AWidget *lb = aw_id(aw_listbrowser(3, (const char *[]){ "Nazwa", "Rozmiar", "Typ" }, 6), ID_LB);
    aw_lb_column(lb, 0, 3, 0);
    aw_lb_column(lb, 1, 2, AW_LB_RIGHT);
    aw_lb_column(lb, 2, 2, 0);
    aw_lb_add(lb, (const char *[]){ "Zdjęcia", "", "Szuflada" }, 0, AW_LB_PARENT | AW_LB_EMPH);
    aw_lb_add(lb, (const char *[]){ "morze.jpg", "204800", "Obraz" }, 1, 0);
    aw_lb_add(lb, (const char *[]){ "góry.png", "98304", "Obraz" }, 1, AW_LB_CHECK | AW_LB_CHECKED);
    aw_lb_add(lb, (const char *[]){ "notatki.txt", "1200", "Tekst" }, 0, 0);
    aw_lb_add(lb, (const char *[]){ "Archiwum.lha", "5000000", "Archiwum" }, 0, 0);
    /* files for the file requester */
    char host[4096];
    if (aeth_resolve("RAM:", 0, host, sizeof(host)) == 0)
    {
        char p[4200];
        snprintf(p, sizeof(p), "%s/asltest", host); mkdir(p, 0755);
        snprintf(p, sizeof(p), "%s/asltest/sub", host); mkdir(p, 0755);
        snprintf(p, sizeof(p), "%s/asltest/a.txt", host); fclose(fopen(p, "w"));
        snprintf(p, sizeof(p), "%s/asltest/b.txt", host); fclose(fopen(p, "w"));
        snprintf(p, sizeof(p), "%s/asltest/a.txt.info", host); fclose(fopen(p, "w"));
    }
    AWidget *gfile = aw_id(aw_getfile("", "RAM:asltest/", 0), ID_GETFILE);
    AWidget *gcol = aw_id(aw_getcolor("", 0xC84630), ID_GETCOL);
    AWidget *page4 = aw_vgroup(0, lb,
        aw_labeled("Plik", gfile),
        aw_labeled("Czcionka", aw_getfont("", "FONTS:topaz_unicode_ks13_regular.ttf/16")),
        aw_labeled("Tryb ekranu", aw_getscreenmode("", "960x600@60")),
        aw_labeled("Kolor", aw_hgroup(0, gcol, aw_colorwheel(0xC84630), aw_space(), NULL)),
        NULL);
    AWidget *tabsw = aw_id(aw_clicktab(tabs, 4, 0, page1, page2, page3, page4, NULL), ID_TABS);
    AWidget *root = aw_vgroup(0, tabsw, NULL);

    win = aw_window_open_at("ReAction", root, AW_CLOSE | AW_SIZE, 60, 40);
    if (!win)
        return 1;
    ox = 60 + 4;
    oy = 40 + aw_font()->height + 6;
    AWEvent ev;
    events(-1, &ev);
    shot(prefix, "gadgets");

    /* palette: the fourth swatch */
    int cols_n = (pal->w - 4) / 18;
    if (cols_n > 16) cols_n = 16;
    int sw = (pal->w - 4) / cols_n;
    click_w(pal, 2 + 3 * sw + sw / 2, pal->h / 2 > 10 ? 10 : pal->h / 2);
    expect("palette", events(ID_PAL, &ev) && ev.value == 3 && aw_get(pal) == 3);

    /* scroller: the right arrow, one step */
    click_w(scr, scr->w - 6, scr->h / 2);
    expect("scroller: strzałka", events(ID_SCROLL, &ev) && ev.value == 1);
    /* a page click right of the knob */
    click_w(scr, scr->w - 40, scr->h / 2);
    expect("scroller: strona", events(ID_SCROLL, &ev) && ev.value == 21);

    /* speedbar: the second button */
    int b0 = aeth_text_length(aw_font(), tools[0], -1) + 16;
    click_w(speed, b0 + 10, speed->h / 2);
    expect("speedbar", events(ID_SPEED, &ev) && ev.value == 1);

    /* gradient slider: near the right end */
    click_w(grad, grad->w - 4, grad->h / 2);
    expect("gradientslider", events(ID_GRAD, &ev) && ev.value > 240);

    /* tapedeck: play */
    click_w(tape, tape->w / 5 + tape->w / 10, tape->h / 2);
    expect("tapedeck", events(ID_TAPE, &ev) && ev.value == AW_TAPE_PLAY);

    /* fuel gauge: value and text */
    aw_set(fuel, 75);
    aw_set_text(fuel, "Kopiowanie… 75%");
    expect("fuelgauge", aw_get(fuel) == 75 && !strcmp(aw_get_text(fuel), "Kopiowanie… 75%"));
    events(-1, &ev);
    shot(prefix, "gadgets2");

    /* clicktab: the third tab shows the calendar and hides the first page */
    int t0 = aeth_text_length(aw_font(), tabs[0], -1) + 24, t1 = aeth_text_length(aw_font(), tabs[1], -1) + 24;
    click_w(tabsw, 4 + t0 + t1 + 10, 6);
    expect("clicktab", events(ID_TABS, &ev) && ev.value == 2 && page1->hidden && !page3->hidden && aw_shown(date));
    shot(prefix, "calendar");

    /* datebrowser: 15 January 2027 (the 1st is a Friday) */
    int cw = (date->w - 4) / 7, ch = (date->h - 4) / 7;
    click_w(date, 2 + 4 * cw + cw / 2, 2 + 3 * ch + ch / 2);
    int y, mo, d;
    int got = events(ID_DATE, &ev);
    aw_datebrowser_get(date, &y, &mo, &d);
    expect("datebrowser", got && ev.value == 15 && d == 15 && mo == 1 && y == 2027);

    /* a click where the hidden first page was does not reach its widgets */
    click(pal->x + 10, pal->y + 5);
    expect("ukryta strona", !events(ID_PAL, &ev));

    click_w(tabsw, 4 + t0 + 10, 6);
    expect("clicktab: obrazy", events(ID_TABS, &ev) && ev.value == 1 && !page2->hidden && page3->hidden);
    shot(prefix, "images");

    /* the files page: the listbrowser sorts by a column and opens its tree */
    int t2 = aeth_text_length(aw_font(), tabs[2], -1) + 24;
    click_w(tabsw, 4 + t0 + t1 + t2 + 10, 6);
    expect("clicktab: pliki", events(ID_TABS, &ev) && ev.value == 3);
    shot(prefix, "files");
    int rh = aw_font()->height + 2, th = aw_font()->height + 6;
    expect("listbrowser: drzewo zamknięte", !strcmp(aw_lb_cell(lb, 0, 0), "Zdjęcia"));
    click_w(lb, 6, 2 + th + rh / 2);                     /* the triangle of Zdjęcia */
    events(-1, &ev);
    click_w(lb, 60, 2 + th + 2 * rh + rh / 2);           /* its second child */
    expect("listbrowser: dziecko", events(ID_LB, &ev) && ev.value == 2);
    int lw = lb->w - 16;
    click_w(lb, 2 + lw * 3 / 7 + lw / 7, 2 + th / 2);    /* the title Rozmiar: sort */
    events(-1, &ev);
    /* by size: the drawer (no size) with its children, then 1200, then 5000000 */
    expect("listbrowser: sortowanie", !strcmp(aw_lb_cell(lb, 0, 0), "Zdjęcia") && !strcmp(aw_lb_cell(lb, 1, 0), "morze.jpg") &&
           !strcmp(aw_lb_cell(lb, 3, 0), "notatki.txt") && !strcmp(aw_lb_cell(lb, 4, 0), "Archiwum.lha"));
    shot(prefix, "files2");

    /* getfile: the requester lists the drawer (drawers first, no .info) and gives the file picked */
    pthread_t th1;
    pthread_create(&th1, NULL, file_user, NULL);
    click_w(gfile, gfile->w - 8, gfile->h / 2);
    events(ID_GETFILE, &ev);
    pthread_join(th1, NULL);
    expect("getfile", !strcmp(aw_get_text(gfile), "RAM:asltest/b.txt"));

    pthread_create(&th1, NULL, colour_user, NULL);
    click_w(gcol, 10, gcol->h / 2);
    events(ID_GETCOL, &ev);
    pthread_join(th1, NULL);
    expect("getcolor", aw_get(gcol) == 0xC84630);

    aw_window_close(win);
    return fails ? 1 : 0;
}
