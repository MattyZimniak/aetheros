/*
 * AetherOS C:NewShell — a new Shell in its own window (SYS:System/Console).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 *   NewShell [WINDOW=CON:x/y/w/h/Title] [FROM=script]
 */
#define _GNU_SOURCE
#include "cmd.h"

#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    intptr_t a[2] = { 0 };
    cmd_args("NewShell", "WINDOW,FROM/K", a, 2, argc, argv);
    char host[AETHER_PATH_MAX];
    if (aeth_resolve("SYS:System/Console", ARF_EXISTING, host, sizeof(host)) < 0)
    {
        fprintf(stderr, "NewShell: brak SYS:System/Console\n");
        return RETURN_FAIL;
    }
    char win[300];
    snprintf(win, sizeof(win), "WINDOW=%s", a[0] ? (const char *)a[0] : "CON:40/60/640/300/AetherOS Shell");
    pid_t p = fork();
    if (p == 0)
    {
        setsid();
        int fd = open("/dev/null", O_RDWR);
        if (fd >= 0) { dup2(fd, 0); dup2(fd, 1); dup2(fd, 2); if (fd > 2) close(fd); }
        if (a[1])
        {
            char *args[] = { host, win, "C:Shell", "FROM", (char *)a[1], NULL };
            execv(host, args);
        }
        else
        {
            char *args[] = { host, win, "C:Shell", NULL };
            execv(host, args);
        }
        _exit(127);
    }
    return p > 0 ? RETURN_OK : RETURN_FAIL;
}
