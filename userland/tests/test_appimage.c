/* AetherOS — the squashfs reader and AppImages (needs mksquashfs; skipped without it).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5 */
#define _GNU_SOURCE
#include <aether/appimage.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("BŁĄD %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static int sh(const char *fmt, const char *a)
{
    char cmd[2048];
    snprintf(cmd, sizeof(cmd), fmt, a, a, a, a);
    return system(cmd);
}

int main(void)
{
    if (system("command -v mksquashfs >/dev/null 2>&1"))
    {
        printf("test_appimage: brak mksquashfs, pominięty\n");
        return 0;
    }
    char t[] = "/tmp/aether-ai.XXXXXX";
    if (!mkdtemp(t))
        return 1;
    /* an AppDir: a big file (many blocks + a fragment), the .desktop file, an icon behind a link */
    sh("mkdir -p %s/app/usr/share && cd %s/app && printf '[Desktop Entry]\\nType=Application\\nName=Próba\\n"
       "Comment=Zażółć\\nIcon=probe\\n[Desktop Action x]\\nName=Nie to\\n' > probe.desktop && "
       "printf '\\211PNG\\r\\n\\032\\nicon-data' > usr/share/probe.png && ln -s usr/share/probe.png probe.png && "
       "ln -s probe.png .DirIcon && head -c 300000 /dev/urandom > big.bin && seq 1 50000 > text.txt", t);
    static const char *comp[] = { "gzip", "zstd", "xz" };
    for (int c = 0; c < 3; c++)
    {
        char cmd[1024], img[600];
        snprintf(img, sizeof(img), "%s/Probe-%s.AppImage", t, comp[c]);
        /* the runtime: an ELF with "AI\2" at 8, the squashfs from where its section headers end */
        snprintf(cmd, sizeof(cmd), "cp /bin/true %s && printf 'AI\\002' | dd of=%s bs=1 seek=8 conv=notrunc 2>/dev/null && "
                 "mksquashfs %s/app %s/fs.sqfs -comp %s -noappend -quiet -no-progress >/dev/null && cat %s/fs.sqfs >> %s",
                 img, img, t, t, comp[c], t, img);
        CHECK(system(cmd) == 0);
        struct stat st;
        stat("/bin/true", &st);
        CHECK(aeth_appimage_type(img) == 2);
        CHECK(aeth_appimage_offset(img) == st.st_size);

        unsigned char *d = NULL, *ref = NULL;
        size_t n = 0, rn = 0;
        const char *kind = "";
        CHECK(aeth_appimage_icon(img, &d, &n, &kind) == 0);
        CHECK(n == 17 && !memcmp(d + 8, "icon-data", 9) && !strcmp(kind, "png"));
        free(d);

        char name[64], comment[64];
        CHECK(aeth_appimage_desktop(img, name, sizeof(name), comment, sizeof(comment)) == 0);
        CHECK(!strcmp(name, "Próba") && !strcmp(comment, "Zażółć"));

        /* the big file and the text, byte for byte */
        char p[600];
        snprintf(p, sizeof(p), "%s/app/big.bin", t);
        FILE *f = fopen(p, "rb");
        ref = malloc(300000);
        rn = f ? fread(ref, 1, 300000, f) : 0;
        if (f) fclose(f);
        CHECK(aeth_appimage_read(img, "big.bin", &d, &n, 1 << 20) == 0 && n == rn && !memcmp(d, ref, n));
        free(d);
        free(ref);
        CHECK(aeth_appimage_read(img, "text.txt", &d, &n, 1 << 20) == 0 && n > 200000 && !memcmp(d, "1\n2\n3\n", 6) &&
              !memcmp(d + n - 6, "50000\n", 6));
        free(d);
        CHECK(aeth_appimage_read(img, "big.bin", &d, &n, 1000) == -EFBIG);
        CHECK(aeth_appimage_read(img, "brak", &d, &n, 1000) == -ENOENT);
    }
    CHECK(aeth_appimage_type("/bin/true") == 0);
    CHECK(aeth_appimage_offset("/bin/true") == -1);
    sh("rm -rf %s", t);
    printf("test_appimage: %d/%d\n", checks - fails, checks);
    return fails != 0;
}
