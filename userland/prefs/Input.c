/*
 * AetherOS SYS:Prefs/Input — keyboard (XKB layout, key repeat) and mouse/touchpad (libinput):
 * ENV:Sys/keyboard.prefs and ENV:Sys/pointer.prefs. aether-display applies them at once.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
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

static AWidget *layout, *delay, *delay_ms, *rate, *rate_n, *speed, *speed_n, *tap, *drag, *natural, *dwt, *left;
static struct aeth_prefs *ptr;          /* pointer.prefs: a second file in the same window */

static void to_widgets(struct prefsui *ui, struct aeth_prefs *p)
{
    const char *lay = aeth_prefs_get(p, "layout", "pl"), *var = aeth_prefs_get(p, "variant", "");
    int sel = 0;
    for (int i = 0; i < NLAYOUTS; i++)
        if (!strcmp(layout_codes[i][0], lay) && !strcmp(layout_codes[i][1], var))
            sel = i;
    aw_set(layout, sel);
    aw_set(delay, aeth_prefs_int(p, "repeat_delay", 400));
    aw_set(delay_ms, aw_get(delay));
    aw_set(rate, aeth_prefs_int(p, "repeat_rate", 25));
    aw_set(rate_n, aw_get(rate));
    if (!ptr)
        ptr = aeth_prefs_load("pointer.prefs");
    double acc = atof(aeth_prefs_get(ptr, "accel", "0.0"));
    aw_set(speed, (long)(acc * 100.0 + (acc < 0 ? -0.5 : 0.5)));
    aw_set(speed_n, aw_get(speed));
    aw_set(tap, aeth_prefs_int(ptr, "tap", 1));
    aw_set(drag, aeth_prefs_int(ptr, "tap_drag", 1));
    aw_set(natural, aeth_prefs_int(ptr, "natural_scroll", 0));
    aw_set(dwt, aeth_prefs_int(ptr, "dwt", 0));
    aw_set(left, aeth_prefs_int(ptr, "left_handed", 0));
}

static void from_widgets(struct prefsui *ui, struct aeth_prefs *p)
{
    long l = aw_get(layout);
    aeth_prefs_set(p, "layout", layout_codes[l][0]);
    aeth_prefs_set(p, "variant", layout_codes[l][1]);
    aeth_prefs_setint(p, "repeat_delay", aw_get(delay));
    aeth_prefs_setint(p, "repeat_rate", aw_get(rate));
    char b[16];
    snprintf(b, sizeof(b), "%.2f", aw_get(speed) / 100.0);
    aeth_prefs_set(ptr, "accel", b);
    aeth_prefs_setint(ptr, "tap", aw_get(tap));
    aeth_prefs_setint(ptr, "tap_drag", aw_get(drag));
    aeth_prefs_setint(ptr, "natural_scroll", aw_get(natural));
    aeth_prefs_setint(ptr, "dwt", aw_get(dwt));
    aeth_prefs_setint(ptr, "left_handed", aw_get(left));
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

/* a slider with its number beside it, each following the other */
static AWidget *slider_pair(long min, long max, AWidget **s, AWidget **n)
{
    *s = aw_slider(min, max, min);
    *n = aw_integer(min, max, min);
    aw_link(*s, *n);
    aw_link(*n, *s);
    return aw_hgroup(0, *s, *n, NULL);
}

int main(void)
{
    struct prefsui ui = { 0 };
    ui.name = "keyboard.prefs";
    ui.to_widgets = to_widgets;
    ui.from_widgets = from_widgets;
    ui.save = save;
    ui.defaults = defaults;
    layout = aw_chooser(layout_names, NLAYOUTS, 0);
    AWidget *keyboard = aw_group_title(aw_vgroup(0,
        aw_labeled("Układ", layout),
        aw_labeled("Opóźnienie (ms)", slider_pair(150, 1000, &delay, &delay_ms)),
        aw_labeled("Powtarzanie (/s)", slider_pair(5, 50, &rate, &rate_n)),
        aw_labeled("Wypróbuj", aw_string("", 80)),
        NULL), "Klawiatura");
    tap = aw_checkbox("Stuknięcie = kliknięcie", 1);
    drag = aw_checkbox("Przeciąganie stuknięciem", 1);
    natural = aw_checkbox("Naturalne przewijanie", 0);
    dwt = aw_checkbox("Wyłącz przy pisaniu", 0);
    left = aw_checkbox("Dla leworęcznych", 0);
    AWidget *pointer = aw_group_title(aw_vgroup(0,
        aw_labeled("Prędkość", slider_pair(-100, 100, &speed, &speed_n)),
        aw_hgroup(0, aw_vgroup(0, tap, drag, left, NULL), aw_vgroup(0, natural, dwt, NULL), NULL),
        NULL), "Mysz i touchpad");
    if (prefs_open(&ui, "Input", aw_vgroup(0, keyboard, pointer, NULL)) < 0)
        return 20;
    return prefs_run(&ui);
}
