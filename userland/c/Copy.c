/*
 * AetherOS C:Copy — copy files and drawers.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   FROM/M,TO/A,ALL/S,QUIET/S,BUF=BUFFER/K/N,CLONE/S,DATES/S,NOPRO/S,COM/S,NOREQ/S
 * Several sources or a pattern copy into the TO drawer; one file may be copied to a new name.
 * CLONE and DATES keep the date (and protection).
 */
#include "cmd.h"

#include <fcntl.h>
#include <sys/time.h>
#include <utime.h>

enum { A_FROM, A_TO, A_ALL, A_QUIET, A_BUF, A_CLONE, A_DATES, A_NOPRO, A_COM, A_NOREQ, A_N };
static intptr_t a[A_N];
static int errors;

static int copy_file(const char *from, const char *to, const struct stat *st, const char *shown, int depth)
{
    char buf[65536];
    int in = open(from, O_RDONLY | O_CLOEXEC), out;
    ssize_t n;

    if (in < 0)
    {
        fprintf(stderr, "%*s%s: nie mogę otworzyć: %s\n", depth * 2, "", shown, strerror(errno));
        return -1;
    }
    out = open(to, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, a[A_NOPRO] ? 0644 : (st->st_mode & 07777));
    if (out < 0)
    {
        fprintf(stderr, "%*s%s: nie mogę utworzyć celu: %s\n", depth * 2, "", shown, strerror(errno));
        close(in);
        return -1;
    }
    while ((n = read(in, buf, sizeof(buf))) > 0)
        if (write(out, buf, (size_t)n) != n)
        {
            n = -1;
            break;
        }
    close(in);
    if (close(out) < 0 || n < 0)
    {
        fprintf(stderr, "%*s%s: błąd zapisu: %s\n", depth * 2, "", shown, strerror(errno));
        unlink(to);
        return -1;
    }
    if (a[A_CLONE] || a[A_DATES])
    {
        struct utimbuf ut = { st->st_atime, st->st_mtime };
        utime(to, &ut);
    }
    if (!a[A_QUIET])
        printf("%*s%s..copied\n", depth * 2, "", shown);
    return 0;
}

static int copy_any(const char *from, const char *to, const char *shown, int depth);

static int copy_dir(const char *from, const char *to, const struct stat *st, const char *shown, int depth)
{
    DIR *d;
    struct dirent *e;
    if (mkdir(to, st->st_mode & 07777) < 0 && errno != EEXIST)
    {
        fprintf(stderr, "%*s%s: nie mogę utworzyć szuflady: %s\n", depth * 2, "", shown, strerror(errno));
        return -1;
    }
    if (!a[A_QUIET])
        printf("%*s%s (dir)\n", depth * 2, "", shown);
    d = opendir(from);
    if (!d)
        return -1;
    while ((e = readdir(d)) && !cmd_check_break())
    {
        char f[AETHER_PATH_MAX], t[AETHER_PATH_MAX];
        if (e->d_name[0] == '.' && (!e->d_name[1] || (e->d_name[1] == '.' && !e->d_name[2])))
            continue;
        snprintf(f, sizeof(f), "%s/%s", from, e->d_name);
        snprintf(t, sizeof(t), "%s/%s", to, e->d_name);
        if (copy_any(f, t, e->d_name, depth + 1) < 0)
            errors++;
    }
    closedir(d);
    return 0;
}

static int copy_any(const char *from, const char *to, const char *shown, int depth)
{
    struct stat st, tst;
    if (stat(from, &st) < 0)
        return -1;
    if (stat(to, &tst) == 0 && st.st_dev == tst.st_dev && st.st_ino == tst.st_ino)
    {
        fprintf(stderr, "%s: źródło i cel to ten sam plik\n", shown);
        return -1;
    }
    if (S_ISDIR(st.st_mode))
        return a[A_ALL] ? copy_dir(from, to, &st, shown, depth) : 0;
    return copy_file(from, to, &st, shown, depth);
}

int main(int argc, char **argv)
{
    char tohost[AETHER_PATH_MAX];
    struct stat tst;
    int to_is_dir;

    cmd_args("Copy", "FROM/M,TO/A,ALL/S,QUIET/S,BUF=BUFFER/K/N,CLONE/S,DATES/S,NOPRO/S,COM/S,NOREQ/S",
             a, A_N, argc, argv);
    cmd_break_init();
    char **from = ARG_LIST(a[A_FROM]);
    if (!from)
    {
        fprintf(stderr, "Copy: brak źródła\n");
        return RETURN_ERROR;
    }
    if (aeth_resolve(ARG_STR(a[A_TO]), ARF_PARENT, tohost, sizeof(tohost)) < 0)
    {
        fprintf(stderr, "Copy: nie mogę znaleźć %s\n", ARG_STR(a[A_TO]));
        return RETURN_ERROR;
    }
    to_is_dir = stat(tohost, &tst) == 0 && S_ISDIR(tst.st_mode);
    int many = from[1] != NULL || aeth_is_wild(from[0]);

    for (int i = 0; from[i] && !cmd_break; i++)
    {
        char dir[AETHER_PATH_MAX], host[AETHER_PATH_MAX];
        const char *pat = NULL;
        if (aeth_is_wild(from[i]))
        {
            cmd_split(from[i], dir, sizeof(dir), &pat);
            if (aeth_resolve(dir, ARF_EXISTING, host, sizeof(host)) < 0)
            {
                fprintf(stderr, "Copy: nie mogę znaleźć %s\n", from[i]);
                errors++;
                continue;
            }
            if (!to_is_dir)
            {
                fprintf(stderr, "Copy: %s nie jest szufladą\n", ARG_STR(a[A_TO]));
                return RETURN_ERROR;
            }
            DIR *d = opendir(host);
            struct dirent *e;
            while (d && (e = readdir(d)) && !cmd_check_break())
            {
                char f[AETHER_PATH_MAX], t[AETHER_PATH_MAX];
                if (e->d_name[0] == '.' && (!e->d_name[1] || (e->d_name[1] == '.' && !e->d_name[2])))
                    continue;
                if (!aeth_match(pat, e->d_name))
                    continue;
                snprintf(f, sizeof(f), "%s/%s", host, e->d_name);
                snprintf(t, sizeof(t), "%s/%s", tohost, e->d_name);
                if (copy_any(f, t, e->d_name, 0) < 0)
                    errors++;
            }
            if (d)
                closedir(d);
            continue;
        }
        if (aeth_resolve(from[i], ARF_EXISTING, host, sizeof(host)) < 0)
        {
            fprintf(stderr, "Copy: nie mogę znaleźć %s\n", from[i]);
            errors++;
            continue;
        }
        struct stat st;
        stat(host, &st);
        const char *base = strrchr(host, '/') ? strrchr(host, '/') + 1 : host;
        char t[AETHER_PATH_MAX];
        if (S_ISDIR(st.st_mode))
        {
            /* a drawer: its contents go into TO (as AmigaDOS Copy does) */
            if (!to_is_dir && mkdir(tohost, st.st_mode & 07777) < 0)
            {
                fprintf(stderr, "Copy: nie mogę utworzyć %s\n", ARG_STR(a[A_TO]));
                errors++;
                continue;
            }
            to_is_dir = 1;
            DIR *d = opendir(host);
            struct dirent *e;
            while (d && (e = readdir(d)) && !cmd_check_break())
            {
                char f[AETHER_PATH_MAX];
                if (e->d_name[0] == '.' && (!e->d_name[1] || (e->d_name[1] == '.' && !e->d_name[2])))
                    continue;
                snprintf(f, sizeof(f), "%s/%s", host, e->d_name);
                snprintf(t, sizeof(t), "%s/%s", tohost, e->d_name);
                if (copy_any(f, t, e->d_name, 0) < 0)
                    errors++;
            }
            if (d)
                closedir(d);
            continue;
        }
        if (to_is_dir)
            snprintf(t, sizeof(t), "%s/%s", tohost, base);
        else if (many)
        {
            fprintf(stderr, "Copy: %s nie jest szufladą\n", ARG_STR(a[A_TO]));
            return RETURN_ERROR;
        }
        else
            snprintf(t, sizeof(t), "%s", tohost);
        if (copy_any(host, t, base, 0) < 0)
            errors++;
    }
    if (cmd_break)
        return RETURN_WARN;
    return errors ? RETURN_ERROR : 0;
}
