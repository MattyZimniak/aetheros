/* AetherOS — file type detection. SPDX-License-Identifier: LicenseRef-LCL-1.5 */
#define _GNU_SOURCE
#include <aether/filetype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int ok, bad;
static char dir[] = "/tmp/aether-ft.XXXXXX";

static void make(const char *name, const void *data, size_t len, size_t pad_to, int exec)
{
    char p[300];
    snprintf(p, sizeof(p), "%s/%s", dir, name);
    FILE *f = fopen(p, "w");
    fwrite(data, 1, len, f);
    for (size_t i = len; i < pad_to; i++)
        fputc(0, f);
    fclose(f);
    if (exec)
        chmod(p, 0755);
}

static void check(const char *name, const char *want, int group)
{
    char p[300];
    struct aeth_filetype t;
    snprintf(p, sizeof(p), "%s/%s", dir, name);
    aeth_filetype(p, &t);
    if (!strcmp(t.name, want) && t.group == group) ok++;
    else { bad++; printf("BŁĄD %s: %s/%d, oczekiwano %s/%d\n", name, t.name, t.group, want, group); }
}

int main(void)
{
    if (!mkdtemp(dir))
        return 1;
    make("obrazek.dat", "\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16, 0, 0);       /* by contents, any name */
    make("zdjecie.jpg", "\xff\xd8\xff\xe0", 4, 0, 0);
    make("paczka", "PK\x03\x04", 4, 64, 0);
    make("gra.lha", "\x00\x00-lh5-", 7, 64, 0);
    char mod[1100] = { 0 };
    memcpy(mod + 1080, "M.K.", 4);
    make("muzyka.mod", mod, sizeof(mod), 0, 0);
    make("dyskietka.adf", "DOS\0", 4, 1024, 0);
    make("ReadMe", "Zażółć gęślą jaźń\nTo jest tekst.\n", strlen("Zażółć gęślą jaźń\nTo jest tekst.\n"), 0, 0);
    make("skrypt", "#!/bin/sh\necho hej\n", 19, 0, 1);
    make("prog.c", "int main(void) { return 0; }\n", 29, 0, 0);
    make("dane.bin", "\x01\x02\x03\x00\xff", 5, 0, 0);
    make("narzedzie", "\x7f" "ELF\x02\x01\x01", 7, 64, 1);
    make("amiga-prog", "\x00\x00\x03\xf3", 4, 64, 0);
    make("tekst.jpg", "to nie jest obraz\n", 18, 0, 0);    /* the name lies, the contents tell */
    char d[300];
    snprintf(d, sizeof(d), "%s/Szuflada", dir);
    mkdir(d, 0755);

    check("obrazek.dat", "png", FTG_IMAGE);
    check("zdjecie.jpg", "jpeg", FTG_IMAGE);
    check("paczka", "zip", FTG_ARCHIVE);
    check("gra.lha", "lha", FTG_ARCHIVE);
    check("muzyka.mod", "mod", FTG_MUSIC);
    check("dyskietka.adf", "adf", FTG_DISK);
    check("ReadMe", "text", FTG_TEXT);
    check("skrypt", "script", FTG_SCRIPT);
    check("prog.c", "source", FTG_TEXT);
    check("dane.bin", "binary", FTG_OTHER);
    check("narzedzie", "elf", FTG_PROGRAM);
    check("amiga-prog", "hunk", FTG_PROGRAM);
    check("tekst.jpg", "text", FTG_TEXT);
    check("Szuflada", "drawer", FTG_DRAWER);
    printf("%d/%d checks passed\n", ok, ok + bad);
    return bad ? 1 : 0;
}
