/*
 * AetherOS C: commands — small shared helpers.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#ifndef AETHER_CMD_H
#define AETHER_CMD_H

#define _GNU_SOURCE
#include <aether/dos.h>

#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define ARG_STR(a)  ((const char *)(a))
#define ARG_LIST(a) ((char **)(a))
#define ARG_NUM(a, def) ((a) ? *(long *)(a) : (def))

/* ReadArgs or the error message; "?" prints the template and ends */
static inline int cmd_args(const char *name, const char *tmpl, intptr_t *a, int n, int argc, char **argv)
{
    if (aeth_readargs(tmpl, a, n, argc, argv) == 0)
        return 0;
    if (errno)
        fprintf(stderr, "%s: %s\n", name, aeth_fault());
    else
        printf("\n");
    exit(RETURN_ERROR);
}

/* Ctrl+C between items, as the Amiga's ***Break */
static volatile sig_atomic_t cmd_break;
static void cmd_on_int(int s) { (void)s; cmd_break = 1; }
static inline void cmd_break_init(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = cmd_on_int;
    sigaction(SIGINT, &sa, NULL);
}
static inline int cmd_check_break(void)
{
    if (cmd_break)
    {
        printf("***Break\n");
        return 1;
    }
    return 0;
}

/* entries an Amiga never shows: ".", "..", and ext4's lost+found */
static inline int cmd_hidden(const char *name)
{
    if (name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2])))
        return 1;
    return !strcmp(name, "lost+found");
}

/* Amiga name of a Linux path, or the path itself */
static inline const char *cmd_amiga(const char *host, char *buf, size_t sz)
{
    if (aeth_to_amiga(host, buf, sz) < 0)
        snprintf(buf, sz, "%s", host);
    return buf;
}

/* Split "Work:dir/#?.txt" into the directory part and the pattern after it */
static inline void cmd_split(const char *apath, char *dir, size_t dsz, const char **pat)
{
    const char *slash = strrchr(apath, '/');
    const char *colon = strrchr(apath, ':');
    const char *cut = (slash && (!colon || slash > colon)) ? slash : colon;
    if (cut)
    {
        size_t l = (size_t)(cut - apath) + (cut == colon ? 1 : 0);
        snprintf(dir, dsz, "%.*s", (int)l, apath);
        *pat = cut + 1;
    }
    else
    {
        dir[0] = 0;
        *pat = apath;
    }
}


/* Columns count characters, not bytes: file names are UTF-8 (Zażółć.txt is 10 wide, not 14). */
static inline int cmd_width(const char *s)
{
    int n = 0;
    for (; *s; s++)
        if (((unsigned char)*s & 0xC0) != 0x80)
            n++;
    return n;
}

/* print s left-aligned in a field of `width` characters */
static inline void cmd_pad(const char *s, int width)
{
    fputs(s, stdout);
    for (int n = cmd_width(s); n < width; n++)
        putchar(' ');
}

#endif
