/* AetherOS — screens: a program's own screen in front, dragged down by its bar to show the
 * Workbench behind, its depth gadget, left Amiga + N. Checked on screenshots.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5 */
#define _DEFAULT_SOURCE
#include <aether/graphics.h>
#include <aether/intuition.h>
#include "../lib/display_proto.h"

#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int aeth_display_test(const struct dmsg *m);
static int fails, checks;
static const char *prefix;
static int W = 960, H = 600;

static void expect(const char *what, int ok)
{
    checks++;
    if (!ok)
        fails++;
    printf("%s: %s\n", what, ok ? "ok" : "BŁĄD");
}

static void mouse(int x, int y, int b)
{
    aeth_display_test(&(struct dmsg){ .type = DM_INJECT_MOUSE, .a = x, .b = y, .c = b });
    usleep(30000);
}

static void keyc(int code, int down)
{
    aeth_display_test(&(struct dmsg){ .type = DM_INJECT_KEY, .a = code, .b = down });
    usleep(30000);
}

/* a screenshot, read back: the pixel at x, y */
static unsigned char *img;
static void shot(const char *name)
{
    char path[512];
    snprintf(path, sizeof(path), "%s-%s.ppm", prefix, name);
    struct dmsg m = { .type = DM_SCREENSHOT };
    snprintf(m.text, sizeof(m.text), "%s", path);
    aeth_display_test(&m);
    usleep(150000);
    FILE *f = fopen(path, "rb");
    free(img);
    img = malloc((size_t)W * H * 3);
    int w, h, mx;
    if (!f || fscanf(f, "P6 %d %d %d", &w, &h, &mx) != 3 || fgetc(f) < 0 || fread(img, 3, (size_t)W * H, f) != (size_t)W * H)
        memset(img, 0, (size_t)W * H * 3);
    if (f)
        fclose(f);
}
static uint32_t at(int x, int y)
{
    unsigned char *p = img + ((size_t)y * W + x) * 3;
    return (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
}

int main(int argc, char **argv)
{
    prefix = argc > 1 ? argv[1] : "/tmp/screen";
    if (aeth_intuition_open() < 0)
        return 1;
    /* a Workbench window, so that the Workbench screen shows something */
    struct AWindow *wb = aeth_open_window(40, 60, 300, 120, "Na Workbenchu", WFLG_STANDARD, 0);
    int id = aeth_open_screen("Ekran testowy");
    expect("nowy ekran", id > 1);
    aeth_use_screen(id);
    struct AWindow *w = aeth_open_window(400, 200, 300, 150, "Na ekranie testowym", WFLG_STANDARD, 0);
    expect("okno na nowym ekranie", wb && w);
    usleep(150000);

    /* the new screen is in front: the Workbench window (at 40,60) does not show */
    shot("1-przod");
    expect("nowy ekran z przodu: okna Workbencha nie widać", at(150, 120) == PEN_DESKTOP);
    expect("jego okno widać", at(550, 300) != PEN_DESKTOP);

    /* dragged down by its bar to y = 300: above, the Workbench with its window */
    mouse(300, 8, 1);
    mouse(300, 150, 1);
    mouse(300, 308, 1);
    mouse(300, 308, 0);
    shot("2-przeciagniety");
    expect("nad przeciągniętym ekranem widać Workbench z oknem", at(150, 120) != PEN_DESKTOP);
    expect("pasek przeciągniętego ekranu niżej", at(300, 300 + 5) == PEN_LIGHT);

    /* its depth gadget: to the back — the Workbench in front again, whole */
    mouse(W - 8, 300 + 8, 1);
    mouse(W - 8, 300 + 8, 0);
    shot("3-gadzet-glebi");
    expect("gadżet głębi: Workbench z przodu", at(150, 120) != PEN_DESKTOP && at(550, 400) == PEN_DESKTOP);

    /* left Amiga + M: the front (Workbench) to the back — the test screen in front, still lower */
    keyc(KEY_LEFTMETA, 1);
    keyc(KEY_M, 1);
    keyc(KEY_M, 0);
    keyc(KEY_LEFTMETA, 0);
    shot("4-amiga-m");
    expect("Amiga+M: ekran testowy z przodu", at(300, 300 + 5) == PEN_LIGHT && at(150, 120) != PEN_DESKTOP);

    /* left Amiga + N: the Workbench to the front */
    keyc(KEY_LEFTMETA, 1);
    keyc(KEY_N, 1);
    keyc(KEY_N, 0);
    keyc(KEY_LEFTMETA, 0);
    shot("5-amiga-n");
    expect("Amiga+N: Workbench z przodu", at(150, 120) != PEN_DESKTOP && at(550, 400) == PEN_DESKTOP);

    aeth_close_window(w);
    aeth_close_screen(id);
    aeth_close_window(wb);
    printf("screen_test: %d/%d\n", checks - fails, checks);
    return fails != 0;
}
