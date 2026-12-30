/*
 * AetherOS C:Info — volumes: size, used, free, how full.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   DEVICE
 */
#include "cmd.h"

#include <sys/statvfs.h>

static const char *only;

static void size_str(unsigned long long b, char *out, size_t sz)
{
    const char *u = "KMGT";
    double v = (double)b / 1024.0;
    int i = 0;
    while (v >= 1000.0 && i < 3)
    {
        v /= 1024.0;
        i++;
    }
    snprintf(out, sz, v < 10 ? "%.1f%c" : "%.0f%c", v, u[i]);
}

static int show(char kind, const char *name, const char *host, void *user)
{
    struct statvfs vs;
    char total[16], used[16], free_[16];
    if (kind != 'V')
        return 0;
    if (only && strcasecmp(only, name))
        return 0;
    if (statvfs(host, &vs) < 0)
        return 0;
    unsigned long long t = (unsigned long long)vs.f_blocks * vs.f_frsize;
    unsigned long long f = (unsigned long long)vs.f_bavail * vs.f_frsize;
    unsigned long long u = t - (unsigned long long)vs.f_bfree * vs.f_frsize;
    size_str(t, total, sizeof(total));
    size_str(u, used, sizeof(used));
    size_str(f, free_, sizeof(free_));
    printf("%-14s %7s %7s %7s %4d%% %4d  %-10s %s\n", name, total, used, free_,
           t ? (int)(u * 100 / t) : 0, 0, (vs.f_flag & ST_RDONLY) ? "Read Only" : "Read/Write", name);
    (*(int *)user)++;
    return 0;
}

int main(int argc, char **argv)
{
    intptr_t a[1];
    int n = 0;
    cmd_args("Info", "DEVICE", a, 1, argc, argv);
    if (a[0])
    {
        static char name[AETHER_NAME_MAX + 1];
        snprintf(name, sizeof(name), "%s", ARG_STR(a[0]));
        char *c = strchr(name, ':');
        if (c)
            *c = 0;
        only = name;
    }
    printf("\nMounted disks:\n");
    printf("%-14s %7s %7s %7s %5s %4s  %-10s %s\n", "Unit", "Size", "Used", "Free", "Full", "Errs", "Status", "Name");
    aeth_devices(show, &n);
    if (only && !n)
    {
        fprintf(stderr, "Info: nie ma woluminu %s:\n", only);
        return RETURN_ERROR;
    }
    printf("\n");
    return 0;
}
