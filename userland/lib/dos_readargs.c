/*
 * AetherOS libaether — ReadArgs: command arguments by an AmigaDOS template (see include/aether/dos.h).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/dos.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_ITEMS 32
#define MAX_NAMES 4

struct item
{
    char names[MAX_NAMES][32];
    int  nnames;
    int  a, k, s, t, n, m, f;
    int  given;
};

static char fault[160];
static void **allocs;
static int nallocs;

const char *aeth_fault(void) { return fault; }

static void *keep(void *p)
{
    void **n = realloc(allocs, (nallocs + 1) * sizeof(*allocs));
    if (!n)
        return NULL;
    allocs = n;
    allocs[nallocs++] = p;
    return p;
}

void aeth_freeargs(void)
{
    for (int i = 0; i < nallocs; i++)
        free(allocs[i]);
    free(allocs);
    allocs = NULL;
    nallocs = 0;
}

static int parse_template(const char *tmpl, struct item *it, int max)
{
    int n = 0;
    const char *p = tmpl;
    while (*p && n < max)
    {
        struct item *x = &it[n];
        memset(x, 0, sizeof(*x));
        const char *end = strchr(p, ',');
        if (!end)
            end = p + strlen(p);
        const char *slash = memchr(p, '/', (size_t)(end - p));
        const char *nend = slash ? slash : end;
        /* names: A=B=C */
        const char *q = p;
        while (q < nend && x->nnames < MAX_NAMES)
        {
            const char *eq = memchr(q, '=', (size_t)(nend - q));
            const char *e = eq ? eq : nend;
            snprintf(x->names[x->nnames++], 32, "%.*s", (int)(e - q), q);
            q = eq ? eq + 1 : nend;
        }
        for (const char *m = slash; m && m < end; m++)
        {
            if (*m != '/' || m + 1 >= end)
                continue;
            switch (m[1] | 0x20)
            {
            case 'a': x->a = 1; break;
            case 'k': x->k = 1; break;
            case 's': x->s = 1; break;
            case 't': x->t = 1; break;
            case 'n': x->n = 1; break;
            case 'm': x->m = 1; break;
            case 'f': x->f = 1; break;
            }
        }
        n++;
        p = *end ? end + 1 : end;
    }
    return n;
}

static int find_key(struct item *it, int n, const char *word, size_t len)
{
    for (int i = 0; i < n; i++)
        for (int j = 0; j < it[i].nnames; j++)
            if (strlen(it[i].names[j]) == len && !strncasecmp(it[i].names[j], word, len))
                return i;
    return -1;
}

static int set_value(struct item *x, intptr_t *slot, const char *v)
{
    if (x->n)
    {
        char *e;
        long val = strtol(v, &e, 10);
        if (!*v || *e)
        {
            snprintf(fault, sizeof(fault), "nieprawidłowa liczba: %s", v);
            return -1;
        }
        long *pl = keep(malloc(sizeof(long)));
        if (!pl)
            return -1;
        *pl = val;
        *slot = (intptr_t)pl;
    }
    else
        *slot = (intptr_t)v;
    x->given = 1;
    return 0;
}

static char *join_rest(int from, int argc, char **argv)
{
    size_t len = 1;
    for (int i = from; i < argc; i++)
        len += strlen(argv[i]) + 1;
    char *s = keep(malloc(len));
    if (!s)
        return NULL;
    s[0] = 0;
    for (int i = from; i < argc; i++)
    {
        if (i > from)
            strcat(s, " ");
        strcat(s, argv[i]);
    }
    return s;
}

int aeth_readargs(const char *tmpl, intptr_t *array, int nitems, int argc, char **argv)
{
    struct item it[MAX_ITEMS];
    int n = parse_template(tmpl, it, MAX_ITEMS);
    char **pos = keep(calloc((size_t)argc + 1, sizeof(char *)));
    int npos = 0;

    fault[0] = 0;
    if (!pos)
        return -1;
    if (n > nitems)
        n = nitems;
    memset(array, 0, (size_t)nitems * sizeof(*array));

    if (argc == 2 && !strcmp(argv[1], "?"))
    {
        printf("%s: ", tmpl);
        fflush(stdout);
        errno = 0;
        return -1;
    }

    for (int i = 1; i < argc; i++)
    {
        const char *w = argv[i];
        const char *eq = strchr(w, '=');
        int k = find_key(it, n, w, eq ? (size_t)(eq - w) : strlen(w));
        if (k < 0)
        {
            pos[npos++] = argv[i];
            continue;
        }
        struct item *x = &it[k];
        if (x->s || x->t)
        {
            if (eq)
                array[k] = (x->t && (!strcasecmp(eq + 1, "OFF") || !strcasecmp(eq + 1, "NO"))) ? 0 : 1;
            else
                array[k] = 1;
            x->given = 1;
            continue;
        }
        if (x->f)
        {
            char *rest = eq ? NULL : join_rest(i + 1, argc, argv);
            if (eq)
            {
                /* KEY=first word, then the rest of the line */
                char *first = join_rest(i, argc, argv);
                rest = first ? first + (eq + 1 - w) : NULL;
            }
            if (!rest || !*rest)
            {
                snprintf(fault, sizeof(fault), "słowo kluczowe %s wymaga argumentu", x->names[0]);
                return -1;
            }
            array[k] = (intptr_t)rest;
            x->given = 1;
            break;
        }
        const char *v = eq ? eq + 1 : (i + 1 < argc ? argv[++i] : NULL);
        if (!v)
        {
            snprintf(fault, sizeof(fault), "słowo kluczowe %s wymaga argumentu", x->names[0]);
            return -1;
        }
        if (x->m)
        {
            pos[npos++] = (char *)v;      /* KEY value of a /M item: just another one of them */
            continue;
        }
        if (set_value(x, &array[k], v) < 0)
            return -1;
    }

    /* positional values, in template order */
    int p = 0;
    for (int k = 0; k < n && p < npos; k++)
    {
        struct item *x = &it[k];
        if (x->given || x->k || x->s || x->t)
            continue;
        if (x->f)
        {
            array[k] = (intptr_t)join_rest(0, npos - p, pos + p);
            x->given = 1;
            p = npos;
            break;
        }
        if (x->m)
        {
            /* leave one value for each later required item still empty */
            int need = 0;
            for (int j = k + 1; j < n; j++)
                if (it[j].a && !it[j].given && !it[j].k && !it[j].s && !it[j].t)
                    need++;
            int take = npos - p - need;
            if (take < 0)
                take = 0;
            char **list = keep(calloc((size_t)take + 1, sizeof(char *)));
            if (!list)
                return -1;
            for (int j = 0; j < take; j++)
                list[j] = pos[p++];
            if (take)
            {
                array[k] = (intptr_t)list;
                x->given = 1;
            }
            continue;
        }
        if (set_value(x, &array[k], pos[p++]) < 0)
            return -1;
    }
    if (p < npos)
    {
        snprintf(fault, sizeof(fault), "za dużo argumentów");
        return -1;
    }
    for (int k = 0; k < n; k++)
        if (it[k].a && !it[k].given)
        {
            snprintf(fault, sizeof(fault), "brak wymaganego argumentu %s", it[k].names[0]);
            return -1;
        }
    return 0;
}
