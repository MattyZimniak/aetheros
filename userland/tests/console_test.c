/*
 * AetherOS — Console test: start SYS:System/Console with the Shell, type commands into the window,
 * check their result and the close gadget (EndCLI).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   console_test CONSOLE OUT_PREFIX SYSDIR     (aether-display mem:960x600 running, AETHER_RUN set)
 */
#define _GNU_SOURCE
#include <aether/intuition.h>
#include "../lib/display_proto.h"

#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

int aeth_display_test(const struct dmsg *m);

static void send(struct dmsg m)
{
    aeth_display_test(&m);
    usleep(5000);
}

static void type(const char *s)
{
    for (; *s; s++)
    {
        struct dmsg m = { .type = DM_INJECT_KEY, .a = KEY_A, .b = 1 };
        m.text[0] = *s == '\n' ? '\r' : *s;
        send(m);
        m.b = 0;
        m.text[0] = 0;
        send(m);
    }
}

static void raw(int code, int down)
{
    struct dmsg m = { .type = DM_INJECT_KEY, .a = code, .b = down };
    send(m);
}

static void shot(const char *prefix, const char *name)
{
    struct dmsg m = { .type = DM_SCREENSHOT };
    snprintf(m.text, sizeof(m.text), "%s-%s.ppm", prefix, name);
    send(m);
    usleep(150000);
}

int main(int argc, char **argv)
{
    if (argc < 4 || aeth_intuition_open() < 0)
        return 1;
    char result[4096];
    snprintf(result, sizeof(result), "%s/wynik", argv[3]);
    unlink(result);

    pid_t p = fork();
    if (p == 0)
    {
        execl(argv[1], "Console", "WINDOW=CON:20/40/640/320/AetherOS Shell", (char *)NULL);
        _exit(127);
    }
    usleep(800000);                           /* window, Shell, Shell-Startup */
    /* the clipboard: an output line selected with the mouse, Amiga+C, then Amiga+V into a command */
    {
        type("Echo Zażółć gęślą jaźń\n");
        usleep(300000);
        struct AFont *mono = aeth_default_font(), *sf = aeth_screen_font();
        int ix = 20 + 4, iy = 40 + sf->height + 6;
        int ry = iy + 2 * mono->height + mono->height / 2;
        struct dmsg mm = { .type = DM_INJECT_MOUSE, .a = ix + 2, .b = ry, .c = 0 };
        send(mm);
        mm.c = 1; send(mm);
        mm.a = ix + 30 * mono->width; send(mm);
        mm.c = 0; send(mm);
        raw(KEY_LEFTMETA, 1); raw(KEY_C, 1); raw(KEY_C, 0); raw(KEY_LEFTMETA, 0);
        usleep(200000);
        size_t len;
        char *clip = aeth_clip_get(&len);
        if (!clip || strcmp(clip, "Zażółć gęślą jaźń"))
        {
            fprintf(stderr, "console: the clipboard has \"%s\"\n", clip ? clip : "(nic)");
            kill(p, 9);
            return 5;
        }
        free(clip);
        type("Echo ");
        raw(KEY_LEFTMETA, 1); raw(KEY_V, 1); raw(KEY_V, 0); raw(KEY_LEFTMETA, 0);
        type(" >SYS:wklejone\n");
        usleep(300000);
        char path[4096], buf[64] = { 0 };
        snprintf(path, sizeof(path), "%s/wklejone", argv[3]);
        FILE *fp = fopen(path, "r");
        if (!fp || !fgets(buf, sizeof(buf), fp) || strcmp(buf, "Zażółć gęślą jaźń\n"))
        {
            fprintf(stderr, "console: pasted \"%s\"\n", buf);
            kill(p, 9);
            return 6;
        }
        fclose(fp);
    }
    type("Echo \"Zażółć\" >SYS:wynik\n");
    type("Dir SYS:\n");
    /* through the keymap: Echo ż>SYS:pl  with AltGr+z (Polish programmer's layout) */
    type("Echo ");
    raw(KEY_RIGHTALT, 1); raw(KEY_Z, 1); raw(KEY_Z, 0); raw(KEY_RIGHTALT, 0);
    type(" >SYS:pl\n");
    usleep(500000);
    shot(argv[2], "1-shell");

    struct stat st;
    int ok = 0;
    for (int i = 0; i < 20 && !ok; i++)
    {
        ok = stat(result, &st) == 0 && st.st_size > 0;
        usleep(50000);
    }
    if (!ok)
    {
        fprintf(stderr, "console: the command did not run (no SYS:wynik)\n");
        kill(p, 9);
        return 2;
    }

    char pl[4096], buf[16] = { 0 };
    snprintf(pl, sizeof(pl), "%s/pl", argv[3]);
    FILE *fp = fopen(pl, "r");
    if (!fp || !fgets(buf, sizeof(buf), fp) || strcmp(buf, "\xc5\xbc\n"))
    {
        fprintf(stderr, "console: AltGr+z gave \"%s\", not ż\n", buf);
        kill(p, 9);
        return 4;
    }
    fclose(fp);

    /* the close gadget at the window's top left: EndCLI, the Console ends */
    struct dmsg m = { .type = DM_INJECT_MOUSE, .a = 28, .b = 48, .c = 1 };
    send(m);
    m.c = 0;
    send(m);
    int status = -1;
    for (int i = 0; i < 40; i++)
    {
        if (waitpid(p, &status, WNOHANG) == p)
            break;
        usleep(50000);
    }
    if (status < 0)
    {
        fprintf(stderr, "console: the close gadget did not end the Shell\n");
        kill(p, 9);
        return 3;
    }
    shot(argv[2], "2-zamkniete");
    return 0;
}
