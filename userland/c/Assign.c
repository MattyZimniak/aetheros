/*
 * AetherOS C:Assign — list or change volumes and logical device names.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 *   Assign                         list volumes and assigns
 *   Assign NAME: dir               NAME: points at dir (replaces what it was)
 *   Assign NAME: dir ADD           dir joins NAME: (a multi-assign, searched in order)
 *   Assign NAME: dir REMOVE        dir leaves NAME:
 *   Assign NAME:                   NAME: goes away
 */
#define _GNU_SOURCE
#include <aether/dos.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

struct entry { char kind; char name[AETHER_NAME_MAX + 1]; char path[AETHER_PATH_MAX]; int order; };
static struct entry *ents;
static int nents;

static int collect(char kind, const char *name, const char *host, void *user)
{
    struct entry *e = realloc(ents, (nents + 1) * sizeof(*ents));
    if (!e)
        return 1;
    ents = e;
    e = &ents[nents];
    e->kind = kind;
    e->order = nents++;
    snprintf(e->name, sizeof(e->name), "%s", name);
    if (aeth_to_amiga(host, e->path, sizeof(e->path)) < 0)
        snprintf(e->path, sizeof(e->path), "%s", host);
    return 0;
}

/* by name; the directories of one multi-assign keep their search order */
static int cmp(const void *a, const void *b)
{
    const struct entry *x = a, *y = b;
    int c = strcasecmp(x->name, y->name);
    return c ? c : x->order - y->order;
}

static void list(void)
{
    aeth_devices(collect, NULL);
    qsort(ents, nents, sizeof(*ents), cmp);
    printf("Volumes:\n");
    for (int i = 0; i < nents; i++)
        if (ents[i].kind == 'V')
            printf("%s [Mounted]\n", ents[i].name);
    printf("\nDirectories:\n");
    for (int i = 0; i < nents; i++)
    {
        if (ents[i].kind != 'A')
            continue;
        if (i > 0 && ents[i - 1].kind == 'A' && !strcasecmp(ents[i - 1].name, ents[i].name))
            printf("%-14s + %s\n", "", ents[i].path);    /* next directory of a multi-assign */
        else
            printf("%-16s %s\n", ents[i].name, ents[i].path);
    }
}

int main(int argc, char **argv)
{
    char name[AETHER_NAME_MAX + 2], host[AETHER_PATH_MAX];
    enum aeth_assign_mode mode = ASSIGN_SET;
    const char *dir = NULL;

    if (argc == 1)
    {
        list();
        return 0;
    }

    size_t nl = strlen(argv[1]);
    if (nl < 2 || argv[1][nl - 1] != ':' || nl - 1 > AETHER_NAME_MAX)
    {
        fprintf(stderr, "Assign: %s: nazwa musi kończyć się dwukropkiem, np. WORK:\n", argv[1]);
        return 20;
    }
    snprintf(name, sizeof(name), "%.*s", (int)(nl - 1), argv[1]);

    for (int i = 2; i < argc; i++)
    {
        if (!strcasecmp(argv[i], "ADD"))
            mode = ASSIGN_ADD;
        else if (!strcasecmp(argv[i], "REMOVE"))
            mode = ASSIGN_REMOVE_PATH;
        else if (!dir)
            dir = argv[i];
        else
        {
            fprintf(stderr, "Assign: za dużo argumentów\n");
            return 20;
        }
    }

    if (!dir)
    {
        if (aeth_assign(name, NULL, ASSIGN_REMOVE) < 0)
        {
            fprintf(stderr, "Assign: %s: nie ma takiego przypisania\n", argv[1]);
            return 10;
        }
        return 0;
    }
    if (aeth_resolve(dir, ARF_EXISTING, host, sizeof(host)) < 0)
    {
        fprintf(stderr, "Assign: nie mogę znaleźć %s\n", dir);
        return 20;
    }
    if (aeth_assign(name, host, mode) < 0)
    {
        fprintf(stderr, "Assign: %s: %s\n", argv[1], strerror(errno));
        return 20;
    }
    return 0;
}
