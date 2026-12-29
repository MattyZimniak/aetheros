/*
 * AetherOS — Console test: start SYS:System/Console with the Shell, type commands into the window,
 * check their result and the close gadget (EndCLI).
 * SPDX-License-Identifier: GPL-3.0-or-later
 *   console_test CONSOLE OUT_PREFIX SYSDIR     (aether-display mem:960x600 running, AETHER_RUN set)
 */
#define _GNU_SOURCE
#include <aether/intuition.h>
#include "../lib/display_proto.h"

#include <linux/input-event-codes.h>
#include <stdio.h>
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
    type("Echo \"Zażółć\" >SYS:wynik\n");
    type("Dir SYS:\n");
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
