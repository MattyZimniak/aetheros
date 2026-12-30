#define _GNU_SOURCE
/* AetherOS — icon pictures: DualPNG .info written and read back, the generated selected image.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5 */
#include <aether/iconimage.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("BŁĄD %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(void)
{
    enum { W = 48, H = 36 };
    static uint32_t a[W * H], b[W * H];
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
        {
            int in = x >= 12 && x < 36 && y >= 8 && y < 28;
            a[y * W + x] = in ? 0xFFC03030u : 0;          /* red box */
            b[y * W + x] = in ? 0xFFF0C040u : 0;          /* yellow box */
        }
    char path[] = "/tmp/aether-icon.XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    close(fd);

    /* both images: the second one is the selected image as written */
    struct aeth_iconimg ic;
    CHECK(aeth_icon_write_info(path, a, b, W, H) == 0);
    CHECK(aeth_icon_from_info(path, W, H, &ic) == 0);
    CHECK(ic.w == W && ic.h == H && ic.real_selected);
    CHECK(ic.img[0][18 * W + 24] == 0xFFC03030u && ic.img[1][18 * W + 24] == 0xFFF0C040u);
    CHECK(ic.img[0][0] == 0);
    aeth_icon_free(&ic);

    /* one image: the selected one is made, darker (as 3.2.3), with a glow next to the shape */
    CHECK(aeth_icon_write_info(path, a, NULL, W, H) == 0);
    CHECK(aeth_icon_from_info(path, W, H, &ic) == 0 && !ic.real_selected);
    uint32_t n = ic.img[0][18 * W + 24], s = ic.img[1][18 * W + 24];
    CHECK(((s >> 16) & 255) == ((n >> 16) & 255) * 7 / 10 && ((s >> 8) & 255) == ((n >> 8) & 255) * 7 / 10);   /* 30 % darker */
    int edge = 0;
    while (edge < W && (ic.img[0][18 * W + edge] >> 24) < 128)
        edge++;
    CHECK(edge > 2 && edge < W);
    CHECK(ic.img[0][18 * W + edge - 2] == 0 && (ic.img[1][18 * W + edge - 2] >> 24) > 0);   /* the glow */
    uint32_t gl = ic.img[1][18 * W + edge - 1];
    CHECK(((gl >> 16) & 255) > (gl & 255) + 60);                                         /* safelight red, not blue */
    CHECK(ic.img[1][0] == 0);
    aeth_icon_free(&ic);

    /* a bigger picture is fitted into the box, keeping its shape */
    static uint32_t big[200 * 100];
    for (int i = 0; i < 200 * 100; i++)
        big[i] = 0xFF2040A0u;
    CHECK(aeth_icon_write_info(path, big, NULL, 200, 100) == 0);
    CHECK(aeth_icon_from_info(path, W, H, &ic) == 0);
    CHECK(ic.img[0][(H / 2) * W + W / 2] == 0xFF2040A0u);
    CHECK(ic.img[0][2 * W + W / 2] == 0);                 /* 44×22: rows above it stay empty */
    aeth_icon_free(&ic);

    /* an old-style .info (not a PNG) is no picture */
    FILE *f = fopen(path, "wb");
    fwrite("\xe3\x10\x00\x01", 1, 4, f);
    fclose(f);
    CHECK(aeth_icon_from_info(path, W, H, &ic) == -1);
    unlink(path);
    printf("test_iconimage: %d/%d\n", checks - fails, checks);
    return fails != 0;
}
