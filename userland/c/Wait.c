/*
 * AetherOS C:Wait — wait a while, or until a time of day.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   /N,SEC=SECS/S,MIN=MINS/S,UNTIL/K       (Ctrl+C ends it with WARN)
 */
#include "cmd.h"

#include <time.h>

int main(int argc, char **argv)
{
    intptr_t a[4];
    long secs;
    cmd_args("Wait", "/N,SEC=SECS/S,MIN=MINS/S,UNTIL/K", a, 4, argc, argv);
    cmd_break_init();

    if (a[3])
    {
        int h, m;
        if (sscanf(ARG_STR(a[3]), "%d:%d", &h, &m) != 2)
        {
            fprintf(stderr, "Wait: podaj godzinę jako HH:MM\n");
            return RETURN_ERROR;
        }
        time_t now = time(NULL);
        struct tm t;
        localtime_r(&now, &t);
        t.tm_hour = h;
        t.tm_min = m;
        t.tm_sec = 0;
        time_t then = mktime(&t);
        if (then <= now)
            then += 24 * 3600;
        secs = (long)(then - now);
    }
    else
    {
        secs = ARG_NUM(a[0], 1);
        if (a[2])
            secs *= 60;
    }
    struct timespec ts = { secs, 0 };
    while (nanosleep(&ts, &ts) < 0 && errno == EINTR)
        if (cmd_break)
        {
            printf("***Break\n");
            return RETURN_WARN;
        }
    return 0;
}
