/*
 * AetherOS SYS:Prefs/Input — keyboard (XKB layout, key repeat) and mouse/touchpad (libinput):
 * ENV:Sys/keyboard.prefs and ENV:Sys/pointer.prefs. aether-display applies them at once.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "prefsui.h"

static const char *layout_names[] = {
    "Polski (programisty)", "Polski (maszynistki)", "English (US)", "English (UK)", "Deutsch", "Français",
    "Español", "Italiano", "Čeština", "Slovenčina", "Українська", "Русский",
};
static const char *layout_codes[][2] = {
    { "pl", "" }, { "pl", "legacy" }, { "us", "" }, { "gb", "" }, { "de", "" }, { "fr", "" },
    { "es", "" }, { "it", "" }, { "cz", "" }, { "sk", "" }, { "ua", "" }, { "ru", "" },
};
#define NLAYOUTS ((int)(sizeof(layout_names) / sizeof(layout_names[0])))

enum { G_LAYOUT = 1, G_DELAY, G_RATE, G_DELAYTXT, G_RATETXT, G_SPEED, G_SPEEDTXT, G_TAP, G_DRAG, G_NATURAL, G_DWT, G_LEFT, G_TEST };

static struct AGadget *g_layout, *g_delay, *g_rate, *g_delaytxt, *g_ratetxt, *g_speed, *g_speedtxt;
static struct AGadget *g_tap, *g_drag, *g_natural, *g_dwt, *g_left;
static struct aeth_prefs *ptr;          /* pointer.prefs: a second file in the same window */

static void show_values(struct prefsui *ui)
{
    char b[32];
    snprintf(b, sizeof(b), "%ld ms", g_delay->value);
    ag_set_text(ui->gl, g_delaytxt, b);
    snprintf(b, sizeof(b), "%ld/s", g_rate->value);
    ag_set_text(ui->gl, g_ratetxt, b);
    snprintf(b, sizeof(b), "%+ld", g_speed->value);
    ag_set_text(ui->gl, g_speedtxt, b);
}

static void to_gadgets(struct prefsui *ui, struct aeth_prefs *p)
{
    const char *lay = aeth_prefs_get(p, "layout", "pl"), *var = aeth_prefs_get(p, "variant", "");
    g_layout->value = 0;
    for (int i = 0; i < NLAYOUTS; i++)
        if (!strcmp(layout_codes[i][0], lay) && !strcmp(layout_codes[i][1], var))
            g_layout->value = i;
    g_delay->value = aeth_prefs_int(p, "repeat_delay", 400);
    g_rate->value = aeth_prefs_int(p, "repeat_rate", 25);
    if (!ptr)
        ptr = aeth_prefs_load("pointer.prefs");
    const char *acc = aeth_prefs_get(ptr, "accel", "0.0");
    g_speed->value = (long)(atof(acc) * 100.0 + (atof(acc) < 0 ? -0.5 : 0.5));
    g_tap->value = aeth_prefs_int(ptr, "tap", 1);
    g_drag->value = aeth_prefs_int(ptr, "tap_drag", 1);
    g_natural->value = aeth_prefs_int(ptr, "natural_scroll", 0);
    g_dwt->value = aeth_prefs_int(ptr, "dwt", 0);
    g_left->value = aeth_prefs_int(ptr, "left_handed", 0);
    show_values(ui);
}

static void from_gadgets(struct prefsui *ui, struct aeth_prefs *p)
{
    aeth_prefs_set(p, "layout", layout_codes[g_layout->value][0]);
    aeth_prefs_set(p, "variant", layout_codes[g_layout->value][1]);
    aeth_prefs_setint(p, "repeat_delay", g_delay->value);
    aeth_prefs_setint(p, "repeat_rate", g_rate->value);
    char b[16];
    snprintf(b, sizeof(b), "%.2f", g_speed->value / 100.0);
    aeth_prefs_set(ptr, "accel", b);
    aeth_prefs_setint(ptr, "tap", g_tap->value);
    aeth_prefs_setint(ptr, "tap_drag", g_drag->value);
    aeth_prefs_setint(ptr, "natural_scroll", g_natural->value);
    aeth_prefs_setint(ptr, "dwt", g_dwt->value);
    aeth_prefs_setint(ptr, "left_handed", g_left->value);
}

static int save(struct prefsui *ui, struct aeth_prefs *p, int archive)
{
    if (!p->comment)
        p->comment = strdup("; AetherOS: klawiatura (Prefs/Input)");
    if (!ptr->comment)
        ptr->comment = strdup("; AetherOS: mysz i touchpad (Prefs/Input)");
    int a = aeth_prefs_save(p, "keyboard.prefs", archive, 0);
    int b = aeth_prefs_save(ptr, "pointer.prefs", archive, 0);
    return a < 0 || b < 0 ? -1 : 0;
}

static void defaults(struct aeth_prefs *p)
{
    aeth_prefs_set(p, "layout", "pl");
    aeth_prefs_set(p, "variant", "");
    aeth_prefs_setint(p, "repeat_delay", 400);
    aeth_prefs_setint(p, "repeat_rate", 25);
    aeth_prefs_set(ptr, "accel", "0.00");
    aeth_prefs_setint(ptr, "tap", 1);
    aeth_prefs_setint(ptr, "tap_drag", 1);
    aeth_prefs_setint(ptr, "natural_scroll", 0);
    aeth_prefs_setint(ptr, "dwt", 0);
    aeth_prefs_setint(ptr, "left_handed", 0);
}

static void gadget(struct prefsui *ui, struct AGadEvent *ev)
{
    if (ev->id == G_DELAY || ev->id == G_RATE || ev->id == G_SPEED)
        show_values(ui);
}

int main(void)
{
    struct prefsui ui = { 0 };
    ui.name = "keyboard.prefs";
    ui.to_gadgets = to_gadgets;
    ui.from_gadgets = from_gadgets;
    ui.save = save;
    ui.defaults = defaults;
    ui.gadget = gadget;
    if (prefs_open(&ui, "Input", 560, 420) < 0)
        return 20;
    struct AGadList *gl = ui.gl;
    int h = ui.h, x = 170, y = 26, gap = h + 8;

    prefs_group(&ui, 8, 12, 544, 4 * gap + 14, "Klawiatura");
    g_layout = ag_add(gl, CYCLE_KIND, x, y, 260, 0, "Układ", G_LAYOUT);
    ag_set_labels(g_layout, layout_names, NLAYOUTS);
    g_delay = ag_add(gl, SLIDER_KIND, x, y + gap, 260, 0, "Opóźnienie", G_DELAY);
    ag_set_range(g_delay, 150, 1000);
    g_delaytxt = ag_add(gl, TEXT_KIND, x + 270, y + gap, 90, 0, "", G_DELAYTXT);
    g_rate = ag_add(gl, SLIDER_KIND, x, y + 2 * gap, 260, 0, "Powtarzanie", G_RATE);
    ag_set_range(g_rate, 5, 50);
    g_ratetxt = ag_add(gl, TEXT_KIND, x + 270, y + 2 * gap, 90, 0, "", G_RATETXT);
    ag_add(gl, STRING_KIND, x, y + 3 * gap, 360, 0, "Wypróbuj", G_TEST);

    int y2 = y + 4 * gap + 30;
    prefs_group(&ui, 8, y2 - 14, 544, 4 * gap + 10, "Mysz i touchpad");
    g_speed = ag_add(gl, SLIDER_KIND, x, y2, 260, 0, "Prędkość", G_SPEED);
    ag_set_range(g_speed, -100, 100);
    g_speedtxt = ag_add(gl, TEXT_KIND, x + 270, y2, 90, 0, "", G_SPEEDTXT);
    g_tap = ag_add(gl, CHECKBOX_KIND, x, y2 + gap, 0, 0, "Stuknięcie = kliknięcie", G_TAP);
    g_drag = ag_add(gl, CHECKBOX_KIND, x, y2 + 2 * gap, 0, 0, "Przeciąganie stuknięciem", G_DRAG);
    g_natural = ag_add(gl, CHECKBOX_KIND, x + 210, y2 + gap, 0, 0, "Naturalne przewijanie", G_NATURAL);
    g_dwt = ag_add(gl, CHECKBOX_KIND, x + 210, y2 + 2 * gap, 0, 0, "Wyłącz przy pisaniu", G_DWT);
    g_left = ag_add(gl, CHECKBOX_KIND, x, y2 + 3 * gap, 0, 0, "Dla leworęcznych", G_LEFT);
    return prefs_run(&ui);
}
