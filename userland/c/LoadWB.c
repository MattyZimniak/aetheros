/*
 * AetherOS C:LoadWB — starts the Workbench (SYS:System/Workbench) unless it runs already.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 *   LoadWB [DELAY/S] [NEWPATH/S] [DEBUG/S]      (the switches of AmigaOS are accepted, not needed)
 */
#define _GNU_SOURCE
#include "cmd.h"

#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <stdio.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    intptr_t a[3] = { 0 };
    cmd_args("LoadWB", "DELAY/S,NEWPATH/S,DEBUG/S", a, 3, argc, argv);
    char pidfile[AETHER_PATH_MAX];
    snprintf(pidfile, sizeof(pidfile), "%s/workbench.pid", aeth_rundir());
    FILE *f = fopen(pidfile, "r");
    int pid = 0;
    if (f)
    {
        if (fscanf(f, "%d", &pid) != 1)
            pid = 0;
        fclose(f);
    }
    if (pid > 1 && kill(pid, 0) == 0)
    {
        printf("Workbench już działa\n");
        return RETURN_WARN;
    }
    char host[AETHER_PATH_MAX];
    if (aeth_resolve("SYS:System/Workbench", ARF_EXISTING, host, sizeof(host)) < 0)
    {
        fprintf(stderr, "LoadWB: brak SYS:System/Workbench\n");
        return RETURN_FAIL;
    }
    pid_t p = fork();
    if (p == 0)
    {
        /* its own session: the Workbench outlives this Shell */
        setsid();
        int fd = open("/dev/null", O_RDWR);
        if (fd >= 0) { dup2(fd, 0); dup2(fd, 1); dup2(fd, 2); if (fd > 2) close(fd); }
        char *args[] = { host, NULL };
        execv(host, args);
        _exit(127);
    }
    if (p < 0)
        return RETURN_FAIL;
    /* until the Workbench is up (its pid file), so an EndCLI that follows leaves it on screen */
    for (int i = 0; i < 50; i++)
    {
        if (access(pidfile, F_OK) == 0)
            return RETURN_OK;
        int st;
        if (waitpid(p, &st, WNOHANG) == p)
            return RETURN_FAIL;
        usleep(100000);
    }
    return RETURN_WARN;
}
