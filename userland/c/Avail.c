/*
 * AetherOS C:Avail — memory in use and free.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   CHIP/S,FAST/S,TOTAL/S,FLUSH/S
 * There is no Chip RAM: the chip line shows 0, all memory is "fast".
 */
#include "cmd.h"

static unsigned long long meminfo(const char *key)
{
    FILE *f = fopen("/proc/meminfo", "r");
    char line[256];
    unsigned long long v = 0;
    size_t kl = strlen(key);
    if (!f)
        return 0;
    while (fgets(line, sizeof(line), f))
        if (!strncmp(line, key, kl) && line[kl] == ':')
        {
            v = strtoull(line + kl + 1, NULL, 10) * 1024ULL;
            break;
        }
    fclose(f);
    return v;
}

int main(int argc, char **argv)
{
    intptr_t a[4];
    cmd_args("Avail", "CHIP/S,FAST/S,TOTAL/S,FLUSH/S", a, 4, argc, argv);
    unsigned long long total = meminfo("MemTotal"), avail = meminfo("MemAvailable");
    unsigned long long used = total - avail;
    if (a[3])
    {
        sync();
        FILE *f = fopen("/proc/sys/vm/drop_caches", "w");
        if (f)
        {
            fputs("1", f);
            fclose(f);
        }
        avail = meminfo("MemAvailable");
        used = total - avail;
    }
    if (a[0]) { printf("0\n"); return 0; }
    if (a[1]) { printf("%llu\n", avail); return 0; }
    if (a[2]) { printf("%llu\n", avail); return 0; }
    printf("Type   Available    In-Use   Maximum   Largest\n");
    printf("chip           0         0         0         0\n");
    printf("fast  %10llu %9llu %9llu %9llu\n", avail, used, total, avail);
    printf("total %10llu %9llu %9llu %9llu\n", avail, used, total, avail);
    return 0;
}
