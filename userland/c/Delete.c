/*
 * AetherOS C:Delete — delete files and drawers.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   FILE/M/A,ALL/S,QUIET/S,FORCE/S
 * A drawer goes only when empty, or with ALL (its contents first).
 */
#include "cmd.h"

static int quiet, all;
static int errors;

static int del(const char *host, const char *shown)
{
    struct stat st;
    if (lstat(host, &st) < 0)
        return -1;
    if (S_ISDIR(st.st_mode))
    {
        if (all)
        {
            DIR *d = opendir(host);
            struct dirent *e;
            while (d && (e = readdir(d)) && !cmd_check_break())
            {
                char p[AETHER_PATH_MAX];
                if (e->d_name[0] == '.' && (!e->d_name[1] || (e->d_name[1] == '.' && !e->d_name[2])))
                    continue;
                snprintf(p, sizeof(p), "%s/%s", host, e->d_name);
                if (del(p, e->d_name) < 0)
                    errors++;
            }
            if (d)
                closedir(d);
        }
        if (rmdir(host) < 0)
        {
            fprintf(stderr, "%s  Not Deleted: %s\n", shown, errno == ENOTEMPTY ? "Directory not empty" : strerror(errno));
            return -1;
        }
    }
    else if (unlink(host) < 0)
    {
        fprintf(stderr, "%s  Not Deleted: %s\n", shown, strerror(errno));
        return -1;
    }
    if (!quiet)
        printf("%s  Deleted\n", shown);
    return 0;
}

int main(int argc, char **argv)
{
    intptr_t a[4];
    cmd_args("Delete", "FILE/M/A,ALL/S,QUIET/S,FORCE/S", a, 4, argc, argv);
    cmd_break_init();
    all = a[1] != 0;
    quiet = a[2] != 0;
    char **files = ARG_LIST(a[0]);
    int found_any = 0;

    for (int i = 0; files[i] && !cmd_break; i++)
    {
        char dir[AETHER_PATH_MAX], host[AETHER_PATH_MAX];
        const char *pat;
        if (aeth_is_wild(files[i]))
        {
            cmd_split(files[i], dir, sizeof(dir), &pat);
            if (aeth_resolve(dir, ARF_EXISTING, host, sizeof(host)) < 0)
                continue;
            DIR *d = opendir(host);
            struct dirent *e;
            while (d && (e = readdir(d)) && !cmd_check_break())
            {
                char p[AETHER_PATH_MAX];
                if (e->d_name[0] == '.' && (!e->d_name[1] || (e->d_name[1] == '.' && !e->d_name[2])))
                    continue;
                if (!aeth_match(pat, e->d_name))
                    continue;
                snprintf(p, sizeof(p), "%s/%s", host, e->d_name);
                found_any = 1;
                if (del(p, e->d_name) < 0)
                    errors++;
            }
            if (d)
                closedir(d);
            continue;
        }
        if (aeth_resolve(files[i], ARF_EXISTING, host, sizeof(host)) < 0)
        {
            fprintf(stderr, "Delete: %s: object not found\n", files[i]);
            errors++;
            continue;
        }
        found_any = 1;
        if (del(host, files[i]) < 0)
            errors++;
    }
    if (!found_any && !errors)
    {
        fprintf(stderr, "No file to delete\n");
        return RETURN_WARN;
    }
    return cmd_break ? RETURN_WARN : errors ? RETURN_ERROR : 0;
}
