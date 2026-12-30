/* AetherOS — Amiga .info icons: DiskObject and GlowIcons written and read back.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5 */
#define _GNU_SOURCE
#include <aether/amigaicon.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("BŁĄD %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(void)
{
    enum { W = 46, H = 40 };
    static uint32_t a[W * H], b[W * H];
    /* a gradient (more than 255 colours) in a circle, transparent round it */
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
        {
            int in = (x - 23) * (x - 23) + (y - 20) * (y - 20) < 18 * 18;
            a[y * W + x] = in ? 0xFF000000u | (uint32_t)(x * 5) << 16 | (uint32_t)(y * 6) << 8 | 0x40 : 0;
            b[y * W + x] = in ? 0xFFF0C040u : (x + y) % 7 == 0 ? 0x80FFD070u : 0;
        }
    struct aeth_diskobject d;
    memset(&d, 0, sizeof(d));
    d.type = WBPROJECT;
    d.default_tool = "SYS:Utilities/MultiView";
    char *tt[] = { "PUBSCREEN=Workbench", "(DONOTWAIT)", "CX_PRIORITY=5", "FLAG", NULL };
    d.tooltypes = tt;
    d.x = 120;
    d.y = 33;
    d.glow[0].w = d.glow[1].w = W;
    d.glow[0].h = d.glow[1].h = H;
    d.glow[0].argb = aeth_icon_to_glow(a, W, H, 0xAAAAAA);
    d.glow[1].argb = aeth_icon_to_glow(b, W, H, 0xAAAAAA);
    char path[] = "/tmp/aether-dob.XXXXXX";
    close(mkstemp(path));
    CHECK(aeth_diskobject_write(path, &d) == 0);

    struct aeth_diskobject r;
    CHECK(aeth_diskobject_read(path, &r) == 0);
    CHECK(r.type == WBPROJECT && r.x == 120 && r.y == 33 && r.stack == 4096);
    CHECK(r.default_tool && !strcmp(r.default_tool, "SYS:Utilities/MultiView"));
    CHECK(r.tooltypes && r.tooltypes[3] && !strcmp(r.tooltypes[3], "FLAG") && !r.tooltypes[4]);
    const char *v = aeth_diskobject_tooltype(&r, "pubscreen");
    CHECK(v && !strcmp(v, "Workbench"));
    CHECK(aeth_diskobject_tooltype(&r, "DONOTWAIT") == NULL);       /* in brackets: off */
    v = aeth_diskobject_tooltype(&r, "FLAG");
    CHECK(v && !*v);
    CHECK(r.highlight == HL_IMAGE);
    /* the GlowIcons images exactly as quantized; the classic ones made from them */
    CHECK(r.glow[0].argb && r.glow[1].argb && r.glow[0].w == W && r.glow[0].h == H);
    CHECK(r.glow[0].argb && !memcmp(r.glow[0].argb, d.glow[0].argb, sizeof(a)));
    CHECK(r.glow[1].argb && !memcmp(r.glow[1].argb, d.glow[1].argb, sizeof(b)));
    CHECK(r.glow[0].argb[0] == 0 && r.glow[0].argb[20 * W + 23] >> 24 == 255);
    CHECK(r.classic[0].argb && r.classic[1].argb && r.classic[0].w == W);
    /* ≤ 256 colours, alpha 0 or 255 */
    int bad = 0, ncol = 0;
    uint32_t seen[300];
    for (int i = 0; i < W * H; i++)
    {
        uint32_t p = r.glow[0].argb[i];
        if ((p >> 24) != 0 && (p >> 24) != 255)
            bad++;
        int k = 0;
        while (k < ncol && seen[k] != p) k++;
        if (k == ncol && ncol < 300) seen[ncol++] = p;
    }
    CHECK(!bad && ncol <= 256);
    aeth_diskobject_free(&r);

    /* a drawer: its window, view mode */
    struct aeth_diskobject dr;
    memset(&dr, 0, sizeof(dr));
    dr.type = WBDRAWER;
    dr.x = dr.y = NO_ICON_POSITION;
    dr.dw_left = 10; dr.dw_top = 20; dr.dw_width = 300; dr.dw_height = 150;
    dr.dd_flags = 2; dr.dd_viewmodes = 2;
    dr.glow[0] = d.glow[0];
    CHECK(aeth_diskobject_write(path, &dr) == 0);
    CHECK(aeth_diskobject_read(path, &r) == 0);
    CHECK(r.type == WBDRAWER && r.has_drawer && r.dw_left == 10 && r.dw_width == 300 && r.dw_height == 150);
    CHECK(r.dd_flags == 2 && r.dd_viewmodes == 2 && r.x == NO_ICON_POSITION);
    CHECK(r.glow[0].argb && !r.glow[1].argb && r.highlight == HL_COMPLEMENT);
    aeth_diskobject_free(&r);

    /* not an icon */
    FILE *f = fopen(path, "wb");
    fputs("hello", f);
    fclose(f);
    CHECK(aeth_diskobject_read(path, &r) == -1);
    unlink(path);
    free(d.glow[0].argb);
    free(d.glow[1].argb);
    printf("test_amigaicon: %d/%d\n", checks - fails, checks);
    return fails != 0;
}
