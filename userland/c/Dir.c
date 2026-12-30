/*
 * AetherOS C:Dir — directory contents: drawers first, then files in two columns.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   DIR,OPT/K,ALL/S,DIRS/S,FILES/S,INTER/S
 */
#include "cmd.h"

struct ent { char name[256]; int dir; };

static int cmp(const void *a, const void *b)
{
    return strcasecmp(((const struct ent *)a)->name, ((const struct ent *)b)->name);
}

static int list(const char *host, const char *pat, int all, int dirs_only, int files_only, int indent)
{
    DIR *d = opendir(host);
    struct dirent *e;
    struct ent *ents = NULL;
    int n = 0;

    if (!d)
        return RETURN_ERROR;
    while ((e = readdir(d)))
    {
        char p[AETHER_PATH_MAX];
        struct stat st;
        if (cmd_hidden(e->d_name))
            continue;
        if (pat && *pat && !aeth_match(pat, e->d_name))
            continue;
        snprintf(p, sizeof(p), "%s/%s", host, e->d_name);
        if (stat(p, &st) < 0)
            continue;
        ents = realloc(ents, (size_t)(n + 1) * sizeof(*ents));
        snprintf(ents[n].name, sizeof(ents[n].name), "%s", e->d_name);
        ents[n].dir = S_ISDIR(st.st_mode);
        n++;
    }
    closedir(d);
    qsort(ents, (size_t)n, sizeof(*ents), cmp);

    int col = 0;
    for (int i = 0; i < n && !cmd_check_break(); i++)
        if (ents[i].dir && !files_only)
        {
            printf("%*s     %s (dir)\n", indent, "", ents[i].name);
            if (all)
            {
                char p[AETHER_PATH_MAX];
                snprintf(p, sizeof(p), "%s/%s", host, ents[i].name);
                list(p, pat, all, dirs_only, files_only, indent + 5);
            }
        }
    for (int i = 0; i < n && !dirs_only && !cmd_break; i++)
        if (!ents[i].dir)
        {
            printf("%*s  ", indent, ""); if (col & 1) printf("%s\n", ents[i].name); else cmd_pad(ents[i].name, 32);
            col++;
        }
    if (col & 1)
        printf("\n");
    free(ents);
    return cmd_break ? RETURN_WARN : 0;
}

int main(int argc, char **argv)
{
    intptr_t a[6];
    char dir[AETHER_PATH_MAX], host[AETHER_PATH_MAX];
    const char *pat = NULL, *arg;

    cmd_args("Dir", "DIR,OPT/K,ALL/S,DIRS/S,FILES/S,INTER/S", a, 6, argc, argv);
    cmd_break_init();
    arg = a[0] ? ARG_STR(a[0]) : "";
    const char *opt = ARG_STR(a[1]);
    int all = a[2] || (opt && strchr(opt, 'a'));
    int dirs = a[3] || (opt && strchr(opt, 'd'));
    int files = a[4] || (opt && strchr(opt, 'f'));

    if (aeth_is_wild(arg))
        cmd_split(arg, dir, sizeof(dir), &pat);
    else
        snprintf(dir, sizeof(dir), "%s", arg);
    if (aeth_resolve(dir[0] ? dir : "", ARF_EXISTING, host, sizeof(host)) < 0)
    {
        fprintf(stderr, "Can't examine \"%s\": object not found\n", arg);
        return RETURN_ERROR;
    }
    struct stat st;
    if (stat(host, &st) == 0 && !S_ISDIR(st.st_mode))
    {
        printf("  %s\n", strrchr(host, '/') ? strrchr(host, '/') + 1 : host);
        return 0;
    }
    return list(host, pat, all, dirs, files, 0);
}
