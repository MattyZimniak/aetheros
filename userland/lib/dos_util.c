/*
 * AetherOS libaether — AmigaDOS patterns, dates and protection bits (see include/aether/dos.h).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/dos.h>

#include <ctype.h>
#include <regex.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

int aeth_is_wild(const char *p)
{
    for (; *p; p++)
    {
        if (*p == '\'' && p[1]) { p++; continue; }
        if (strchr("?#()|~[]%", *p))
            return 1;
        if (*p == '*')          /* "*" as a wildcard, as many Amiga users set it */
            return 1;
    }
    return 0;
}

/*
 * An AmigaDOS pattern becomes a POSIX extended regular expression, anchored, without case:
 *   ? -> .    #? and * -> .*    #x -> (x)*    (a|b) -> (a|b)    % -> nothing    [a-z] / [~a-z] -> [a-z] / [^a-z]
 *   'x -> x literally. A leading ~ negates the whole rest: ~(#?.info) = everything but .info files.
 */
static const char *xlate_elem(const char *p, char **o, char *end);

static int put(char **o, char *end, const char *s)
{
    size_t l = strlen(s);
    if (*o + l >= end)
        return -1;
    memcpy(*o, s, l);
    *o += l;
    **o = 0;
    return 0;
}

/* translate up to an unmatched ')' or '|' handled by the caller; returns where it stopped */
static const char *xlate_seq(const char *p, char **o, char *end, int in_group)
{
    while (*p && !(in_group && (*p == ')')))
    {
        if (*p == '|')
        {
            if (put(o, end, "|") < 0) return NULL;
            p++;
            continue;
        }
        p = xlate_elem(p, o, end);
        if (!p) return NULL;
    }
    return p;
}

static const char *xlate_elem(const char *p, char **o, char *end)
{
    char lit[4] = { '\\', 0, 0, 0 };
    switch (*p)
    {
    case '?': return put(o, end, ".") < 0 ? NULL : p + 1;
    case '*': return put(o, end, ".*") < 0 ? NULL : p + 1;
    case '%': return p + 1;
    case '#':
        if (p[1] == '?') return put(o, end, ".*") < 0 ? NULL : p + 2;
        if (!p[1]) return put(o, end, "\\#") < 0 ? NULL : p + 1;
        if (put(o, end, "(") < 0) return NULL;
        p = xlate_elem(p + 1, o, end);
        if (!p || put(o, end, ")*") < 0) return NULL;
        return p;
    case '(':
        if (put(o, end, "(") < 0) return NULL;
        p = xlate_seq(p + 1, o, end, 1);
        if (!p || put(o, end, ")") < 0) return NULL;
        return *p == ')' ? p + 1 : p;
    case '[':
    {
        const char *q = p + 1;
        if (put(o, end, "[") < 0) return NULL;
        if (*q == '~' || *q == '^') { if (put(o, end, "^") < 0) return NULL; q++; }
        for (; *q && *q != ']'; q++)
        {
            char c[2] = { *q, 0 };
            if (*q == '\\' && put(o, end, "\\") < 0) return NULL;
            if (put(o, end, c) < 0) return NULL;
        }
        if (put(o, end, "]") < 0) return NULL;
        return *q ? q + 1 : q;
    }
    case '\'':
        if (p[1]) { lit[1] = p[1]; return put(o, end, lit) < 0 ? NULL : p + 2; }
        return put(o, end, "'") < 0 ? NULL : p + 1;
    default:
        if (strchr(".^$+{}\\|)", *p)) { lit[1] = *p; return put(o, end, lit) < 0 ? NULL : p + 1; }
        lit[0] = *p;
        lit[1] = 0;
        return put(o, end, lit) < 0 ? NULL : p + 1;
    }
}

int aeth_match(const char *pattern, const char *name)
{
    char re[1024], *o = re;
    regex_t rx;
    int neg = 0, r;

    if (*pattern == '~')
    {
        neg = 1;
        pattern++;
    }
    re[0] = 0;
    if (put(&o, re + sizeof(re), "^(") < 0 || !xlate_seq(pattern, &o, re + sizeof(re), 0) ||
        put(&o, re + sizeof(re), ")$") < 0)
        return 0;
    if (regcomp(&rx, re, REG_EXTENDED | REG_ICASE | REG_NOSUB))
        return 0;
    r = regexec(&rx, name, 0, NULL, 0) == 0;
    regfree(&rx);
    return neg ? !r : r;
}

void aeth_date(time_t t, char *day, char *date, char *tm)
{
    static const char *days[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
    static const char *mon[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    struct tm lt;
    localtime_r(&t, &lt);
    if (day)  strcpy(day, days[lt.tm_wday]);
    if (date) sprintf(date, "%02d-%s-%02d", lt.tm_mday, mon[lt.tm_mon], lt.tm_year % 100);
    if (tm)   sprintf(tm, "%02d:%02d:%02d", lt.tm_hour, lt.tm_min, lt.tm_sec);
}

void aeth_protection(unsigned mode, char out[9])
{
    /* h s p a: hidden, script, pure, archived — not kept by Linux; r w e d from the owner's bits */
    snprintf(out, 9, "----%c%c%c%c", (mode & S_IRUSR) ? 'r' : '-', (mode & S_IWUSR) ? 'w' : '-',
             (mode & S_IXUSR) ? 'e' : '-', (mode & S_IWUSR) ? 'd' : '-');
}
