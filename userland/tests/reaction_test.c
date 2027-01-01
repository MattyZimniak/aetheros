/*
 * AetherOS — ReAction classes: clicktab with pages, fuelgauge, scroller, palette, speedbar,
 * gradientslider, tapedeck, datebrowser, glyph, led, bevel, bitmap.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   reaction_test OUT_PREFIX     (aether-display running, AETHER_RUN set)
 */
#define _GNU_SOURCE
#include <aether/reaction.h>
#include "../lib/display_proto.h"

#include <stdio.h>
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

enum { ID_TABS = 1, ID_FUEL, ID_SCROLL, ID_PAL, ID_SPEED, ID_GRAD, ID_TAPE, ID_DATE };

int main(int argc, char **argv)
{
    const char *prefix = argc > 1 ? argv[1] : "/tmp/r";
    if (aeth_intuition_open() < 0)
        return 1;
    static const char *tabs[] = { "Gadżety", "Obrazy", "Kalendarz" };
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
    AWidget *tabsw = aw_id(aw_clicktab(tabs, 3, 0, page1, page2, page3, NULL), ID_TABS);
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

    aw_window_close(win);
    return fails ? 1 : 0;
}
