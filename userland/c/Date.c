/*
 * AetherOS C:Date — show or set the date and time.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   DAY,DATE,TIME,TO=VER/K
 *   Date                         -> Tuesday 29-Dec-26 16:10:02
 *   Date 29-Dec-26 16:10:00      sets the clock (DD-MMM-YY and HH:MM[:SS], either one)
 */
#include "cmd.h"

#include <ctype.h>
#include <time.h>

static int parse_date(const char *s, struct tm *t)
{
    static const char *mon[] = { "jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec" };
    int d, y;
    char m[8];
    if (sscanf(s, "%d-%3[A-Za-z]-%d", &d, m, &y) != 3)
        return -1;
    for (int i = 0; i < 12; i++)
        if (!strcasecmp(m, mon[i]))
        {
            t->tm_mday = d;
            t->tm_mon = i;
            t->tm_year = (y < 100 ? (y < 78 ? 2000 + y : 1900 + y) : y) - 1900;
            return 0;
        }
    return -1;
}

int main(int argc, char **argv)
{
    intptr_t a[4];
    char day[16], date[16], tm[16];
    cmd_args("Date", "DAY,DATE,TIME,TO=VER/K", a, 4, argc, argv);

    if (a[0] || a[1] || a[2])
    {
        time_t now = time(NULL);
        struct tm t;
        localtime_r(&now, &t);
        int ok = 0;
        for (int i = 0; i < 3; i++)
        {
            const char *s = ARG_STR(a[i]);
            if (!s)
                continue;
            int h, mi, se = 0;
            if (strchr(s, '-') && parse_date(s, &t) == 0)
                ok = 1;
            else if (sscanf(s, "%d:%d:%d", &h, &mi, &se) >= 2)
            {
                t.tm_hour = h;
                t.tm_min = mi;
                t.tm_sec = se;
                ok = 1;
            }
        }
        if (!ok)
        {
            fprintf(stderr, "Date: nieprawidłowa data lub godzina\n");
            return RETURN_ERROR;
        }
        t.tm_isdst = -1;
        struct timespec ts = { mktime(&t), 0 };
        if (clock_settime(CLOCK_REALTIME, &ts) < 0)
        {
            fprintf(stderr, "Date: nie mogę ustawić zegara: %s\n", strerror(errno));
            return RETURN_ERROR;
        }
    }
    aeth_date(time(NULL), day, date, tm);
    FILE *out = stdout;
    if (a[3])
    {
        char host[AETHER_PATH_MAX];
        if (aeth_resolve(ARG_STR(a[3]), ARF_PARENT, host, sizeof(host)) < 0 || !(out = fopen(host, "w")))
            return RETURN_ERROR;
    }
    fprintf(out, "%s %s %s\n", day, date, tm);
    if (out != stdout)
        fclose(out);
    return 0;
}
