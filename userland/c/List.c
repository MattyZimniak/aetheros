/*
 * AetherOS C:List — directory contents with size, protection and date.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   DIR/M,P=PAT/K,KEYS/S,DATES/S,NODATES/S,TO/K,SUB/K,SINCE/K,UPTO/K,QUICK/S,BLOCK/S,NOHEAD/S,
 *   FILES/S,DIRS/S,LFORMAT/K,ALL/S
 * LFORMAT: %N name, %S size... as AmigaDOS: %N name, %L size, %A protection, %D date, %T time,
 * %P path (Amiga form), %F full name.
 */
#include "cmd.h"

enum { A_DIR, A_PAT, A_KEYS, A_DATES, A_NODATES, A_TO, A_SUB, A_SINCE, A_UPTO, A_QUICK, A_BLOCK, A_NOHEAD,
       A_FILES, A_DIRS, A_LFORMAT, A_ALL, A_N };

static intptr_t a[A_N];
static long nfiles, ndirs, nbytes, nblocks;

struct ent { char name[256]; struct stat st; };

static int cmp(const void *x, const void *y)
{
    return strcasecmp(((const struct ent *)x)->name, ((const struct ent *)y)->name);
}

static void lformat(const char *fmt, const char *host, const char *name, const struct stat *st)
{
    char apath[AETHER_PATH_MAX], d[16], t[16], prot[9];
    cmd_amiga(host, apath, sizeof(apath));
    aeth_date(st->st_mtime, NULL, d, t);
    aeth_protection(st->st_mode, prot);
    for (const char *p = fmt; *p; p++)
    {
        if (*p == '%' && p[1])
        {
            switch (*++p | 0x20)
            {
            case 'n': fputs(name, stdout); break;
            case 'l': if (S_ISDIR(st->st_mode)) fputs("Dir", stdout); else printf("%lld", (long long)st->st_size); break;
            case 'a': fputs(prot, stdout); break;
            case 'd': fputs(d, stdout); break;
            case 't': fputs(t, stdout); break;
            case 'p': { size_t l = strlen(apath) - strlen(name); printf("%.*s", (int)l, apath); } break;
            case 'f': fputs(apath, stdout); break;
            case 'b': printf("%lld", (long long)st->st_blocks / 2); break;
            default: putchar(*p);
            }
        }
        else if (*p == '*' && (p[1] == 'n' || p[1] == 'N'))
        {
            putchar('\n');
            p++;
        }
        else
            putchar(*p);
    }
    putchar('\n');
}

static void list_dir(const char *host, const char *pat)
{
    DIR *d = opendir(host);
    struct dirent *e;
    struct ent *ents = NULL;
    int n = 0;
    char apath[AETHER_PATH_MAX], day[16], date[16];

    if (!d)
        return;
    while ((e = readdir(d)))
    {
        char p[AETHER_PATH_MAX];
        if (cmd_hidden(e->d_name))
            continue;
        if (pat && *pat && !aeth_match(pat, e->d_name))
            continue;
        if (a[A_SUB] && !strcasestr(e->d_name, ARG_STR(a[A_SUB])))
            continue;
        snprintf(p, sizeof(p), "%s/%s", host, e->d_name);
        ents = realloc(ents, (size_t)(n + 1) * sizeof(*ents));
        if (lstat(p, &ents[n].st) < 0)
            continue;
        if (S_ISLNK(ents[n].st.st_mode))
            stat(p, &ents[n].st);
        snprintf(ents[n].name, sizeof(ents[n].name), "%s", e->d_name);
        n++;
    }
    closedir(d);
    qsort(ents, (size_t)n, sizeof(*ents), cmp);

    if (!a[A_NOHEAD] && !a[A_LFORMAT])
    {
        aeth_date(time(NULL), day, date, NULL);
        printf("Directory \"%s\" on %s %s\n", cmd_amiga(host, apath, sizeof(apath)), day, date);
    }
    for (int i = 0; i < n && !cmd_check_break(); i++)
    {
        struct stat *st = &ents[i].st;
        int isdir = S_ISDIR(st->st_mode);
        char p[AETHER_PATH_MAX], prot[9], d[16], t[16];
        if ((a[A_FILES] && isdir) || (a[A_DIRS] && !isdir))
            continue;
        snprintf(p, sizeof(p), "%s/%s", host, ents[i].name);
        if (a[A_LFORMAT])
            lformat(ARG_STR(a[A_LFORMAT]), p, ents[i].name, st);
        else if (a[A_QUICK])
            printf("%s\n", ents[i].name);
        else
        {
            aeth_protection(st->st_mode, prot);
            aeth_date(st->st_mtime, NULL, d, t);
            cmd_pad(ents[i].name, 24);
            if (isdir)
                printf(" %8s %s %s %s\n", "Dir", prot, d, t);
            else if (a[A_BLOCK])
                printf(" %8lld %s %s %s\n", (long long)st->st_blocks / 2, prot, d, t);
            else
                printf(" %8lld %s %s %s\n", (long long)st->st_size, prot, d, t);
        }
        if (isdir)
            ndirs++;
        else
        {
            nfiles++;
            nbytes += st->st_size;
            nblocks += st->st_blocks / 2;
        }
    }
    if (a[A_ALL])
        for (int i = 0; i < n && !cmd_break; i++)
            if (S_ISDIR(ents[i].st.st_mode))
            {
                char p[AETHER_PATH_MAX];
                snprintf(p, sizeof(p), "%s/%s", host, ents[i].name);
                list_dir(p, pat);
            }
    free(ents);
}

int main(int argc, char **argv)
{
    static char *here[] = { "", NULL };
    cmd_args("List", "DIR/M,P=PAT/K,KEYS/S,DATES/S,NODATES/S,TO/K,SUB/K,SINCE/K,UPTO/K,QUICK/S,BLOCK/S,"
                     "NOHEAD/S,FILES/S,DIRS/S,LFORMAT/K,ALL/S", a, A_N, argc, argv);
    cmd_break_init();
    if (a[A_TO])
    {
        char host[AETHER_PATH_MAX];
        if (aeth_resolve(ARG_STR(a[A_TO]), ARF_PARENT, host, sizeof(host)) < 0 || !freopen(host, "w", stdout))
        {
            fprintf(stderr, "List: nie mogę otworzyć %s\n", ARG_STR(a[A_TO]));
            return RETURN_ERROR;
        }
    }
    char **dirs = a[A_DIR] ? ARG_LIST(a[A_DIR]) : here;
    int rc = 0;
    for (int i = 0; dirs[i] && !cmd_break; i++)
    {
        char dir[AETHER_PATH_MAX], host[AETHER_PATH_MAX];
        const char *pat = ARG_STR(a[A_PAT]);
        if (aeth_is_wild(dirs[i]))
            cmd_split(dirs[i], dir, sizeof(dir), &pat);
        else
            snprintf(dir, sizeof(dir), "%s", dirs[i]);
        if (aeth_resolve(dir, ARF_EXISTING, host, sizeof(host)) < 0)
        {
            fprintf(stderr, "List: can't examine \"%s\": object not found\n", dirs[i]);
            rc = RETURN_WARN;
            continue;
        }
        struct stat st;
        if (stat(host, &st) == 0 && !S_ISDIR(st.st_mode))
        {
            char d[16], t[16], prot[9];
            aeth_date(st.st_mtime, NULL, d, t);
            aeth_protection(st.st_mode, prot);
            if (a[A_LFORMAT])
                lformat(ARG_STR(a[A_LFORMAT]), host, strrchr(host, '/') + 1, &st);
            else
            {
                cmd_pad(strrchr(host, '/') + 1, 24);
                printf(" %8lld %s %s %s\n", (long long)st.st_size, prot, d, t);
            }
            nfiles++;
            nbytes += st.st_size;
            continue;
        }
        list_dir(host, pat);
    }
    if (!a[A_NOHEAD] && !a[A_LFORMAT] && !a[A_QUICK])
    {
        if (a[A_BLOCK])
            printf("%ld file%s - %ld director%s - %ld blocks used\n", nfiles, nfiles == 1 ? "" : "s",
                   ndirs, ndirs == 1 ? "y" : "ies", nblocks);
        else
            printf("%ld file%s - %ld director%s - %ld bytes used\n", nfiles, nfiles == 1 ? "" : "s",
                   ndirs, ndirs == 1 ? "y" : "ies", nbytes);
    }
    return cmd_break ? RETURN_WARN : rc;
}
