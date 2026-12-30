/*
 * AetherOS C:Status — the Shell processes (CLIs) and what they are running.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   PROCESS/N,FULL/S,TCB/S,CLI=ALL/S,COM=COMMAND/K
 * With COMMAND: the number of the CLI running it (for Break), WARN if none.
 */
#include "cmd.h"

#include <signal.h>

int main(int argc, char **argv)
{
    intptr_t a[5];
    char dir[AETHER_PATH_MAX];
    int found = 0;
    cmd_args("Status", "PROCESS/N,FULL/S,TCB/S,CLI=ALL/S,COM=COMMAND/K", a, 5, argc, argv);
    snprintf(dir, sizeof(dir), "%s/cli", aeth_rundir());

    for (int n = 1; n < 1000; n++)
    {
        char p[AETHER_PATH_MAX + 16], what[256] = "";
        int pid = 0;
        snprintf(p, sizeof(p), "%s/%d", dir, n);
        FILE *f = fopen(p, "r");
        if (!f)
            continue;
        if (fscanf(f, "%d %255[^\n]", &pid, what) < 1)
            pid = 0;
        fclose(f);
        if (pid <= 0 || kill(pid, 0) < 0)
            continue;
        if (a[0] && ARG_NUM(a[0], 0) != n)
            continue;
        if (a[4])
        {
            if (!strcasecmp(what, ARG_STR(a[4])))
            {
                printf("%d\n", n);
                found = 1;
            }
            continue;
        }
        found = 1;
        if (a[1])
            printf("Process %2d: pid %d, Loaded as command: %s\n", n, pid, what);
        else
            printf("Process %2d: %s\n", n, strcasecmp(what, "Shell") ? what : "No command loaded");
    }
    return (a[4] || a[0]) && !found ? RETURN_WARN : 0;
}
