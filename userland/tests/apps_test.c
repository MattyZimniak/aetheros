/*
 * AetherOS — Ed and MultiView: pictures (PNG, IFF ILBM), text, typing with undo, saving.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   apps_test BUILD DIR OUT_PREFIX    (aether-display mem:960x600 running, AETHER_RUN set; DIR has
 *                                      obraz.png, obraz.iff, tekst.txt)
 */
#define _GNU_SOURCE
#include <aether/intuition.h>
#include "../lib/display_proto.h"

#include <linux/input-event-codes.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

int aeth_display_test(const struct dmsg *m);
static void send(struct dmsg m) { aeth_display_test(&m); usleep(15000); }
static void raw(int code, int down) { send((struct dmsg){ .type = DM_INJECT_KEY, .a = code, .b = down }); }
static void amiga(int code) { raw(KEY_LEFTMETA, 1); raw(code, 1); raw(code, 0); raw(KEY_LEFTMETA, 0); usleep(200000); }
static void type(const char *s)
{
    while (*s)
    {
        struct dmsg m = { .type = DM_INJECT_KEY, .a = KEY_A, .b = 1 };
        int l = 1;
        while (s[l] && ((unsigned char)s[l] & 0xC0) == 0x80) l++;
        memcpy(m.text, s, (size_t)l);
        if (*s == '\n') m.text[0] = '\r';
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
    usleep(200000);
}
static int fails;
static void expect(const char *what, int ok) { printf("%s: %s\n", what, ok ? "ok" : "BŁĄD"); if (!ok) fails++; }

static pid_t run(const char *prog, const char *arg)
{
    pid_t p = fork();
    if (p == 0) { execl(prog, prog, arg, (char *)NULL); _exit(127); }
    usleep(800000);
    return p;
}
static int ended(pid_t p)
{
    int st;
    for (int i = 0; i < 40; i++) { if (waitpid(p, &st, WNOHANG) == p) return WIFEXITED(st) && !WEXITSTATUS(st); usleep(50000); }
    kill(p, SIGKILL);
    waitpid(p, &st, 0);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 4 || aeth_intuition_open() < 0)
        return 1;
    char mv[600], ed[600], f[600];
    snprintf(mv, sizeof(mv), "%s/Utilities/MultiView", argv[1]);
    snprintf(ed, sizeof(ed), "%s/Tools/Ed", argv[1]);
    const char *files[] = { "obraz.png", "obraz.iff", "tekst.txt" };
    for (int i = 0; i < 3; i++)
    {
        snprintf(f, sizeof(f), "%s/%s", argv[2], files[i]);
        pid_t p = run(mv, f);
        char nm[64];
        snprintf(nm, sizeof(nm), "mv-%s", files[i]);
        shot(argv[3], nm);
        amiga(KEY_Q);
        char what[80];
        snprintf(what, sizeof(what), "MultiView %s: Amiga+Q", files[i]);
        expect(what, ended(p));
    }
    /* Ed: a new file, Polish text, undo of the last word, save, quit */
    snprintf(f, sizeof(f), "%s/notatka.txt", argv[2]);
    unlink(f);
    pid_t p = run(ed, f);
    type("Zażółć gęślą jaźń\n\tdruga linia");
    usleep(2200000);                     /* a pause: the next typing is its own undo step */
    type(" zbędne");
    amiga(KEY_Z);
    shot(argv[3], "ed");
    amiga(KEY_S);
    amiga(KEY_Q);
    expect("Ed: Amiga+S, Amiga+Q", ended(p));
    FILE *fp = fopen(f, "r");
    char buf[200] = { 0 };
    size_t n = fp ? fread(buf, 1, sizeof(buf) - 1, fp) : 0;
    if (fp) fclose(fp);
    buf[n] = 0;
    expect("Ed: zapisany tekst (z cofnięciem i wcięciem)", !strcmp(buf, "Zażółć gęślą jaźń\n\tdruga linia\n"));
    if (strcmp(buf, "Zażółć gęślą jaźń\n\tdruga linia\n"))
        printf("   jest: [%s]\n", buf);
    return fails ? 3 : 0;
}
