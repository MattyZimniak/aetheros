/*
 * AetherOS libaether — settings files (see include/aether/prefs.h).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/prefs.h>
#include <aether/dos.h>

#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static FILE *open_in(const char *dev, const char *name)
{
    char apath[256], host[AETHER_PATH_MAX];
    snprintf(apath, sizeof(apath), "%s:Sys/%s", dev, name);
    if (aeth_resolve(apath, ARF_EXISTING, host, sizeof(host)) < 0)
        return NULL;
    return fopen(host, "r");
}

struct aeth_prefs *aeth_prefs_load(const char *name)
{
    struct aeth_prefs *p = calloc(1, sizeof(*p));
    FILE *f = open_in("ENV", name);
    if (!f)
        f = open_in("ENVARC", name);
    char line[1024];
    while (f && fgets(line, sizeof(line), f))
    {
        line[strcspn(line, "\r\n")] = 0;
        char *s = line;
        while (isspace((unsigned char)*s))
            s++;
        if (*s == ';' || *s == '#' || !*s)
        {
            if (!p->comment && (*s == ';' || *s == '#'))
                p->comment = strdup(line);
            continue;
        }
        char *eq = strchr(s, '=');
        if (!eq)
            continue;
        *eq = 0;
        char *k = s, *v = eq + 1;
        for (char *e = k + strlen(k); e > k && isspace((unsigned char)e[-1]);) *--e = 0;
        while (isspace((unsigned char)*v)) v++;
        aeth_prefs_set(p, k, v);
    }
    if (f)
        fclose(f);
    return p;
}

const char *aeth_prefs_get(const struct aeth_prefs *p, const char *key, const char *def)
{
    for (int i = 0; i < p->n; i++)
        if (!strcasecmp(p->key[i], key))
            return p->val[i];
    return def;
}

long aeth_prefs_int(const struct aeth_prefs *p, const char *key, long def)
{
    const char *v = aeth_prefs_get(p, key, NULL);
    return v && *v ? strtol(v, NULL, 10) : def;
}

void aeth_prefs_set(struct aeth_prefs *p, const char *key, const char *val)
{
    for (int i = 0; i < p->n; i++)
        if (!strcasecmp(p->key[i], key))
        {
            free(p->val[i]);
            p->val[i] = strdup(val ? val : "");
            return;
        }
    p->key = realloc(p->key, (size_t)(p->n + 1) * sizeof(char *));
    p->val = realloc(p->val, (size_t)(p->n + 1) * sizeof(char *));
    p->key[p->n] = strdup(key);
    p->val[p->n] = strdup(val ? val : "");
    p->n++;
}

void aeth_prefs_setint(struct aeth_prefs *p, const char *key, long val)
{
    char b[32];
    snprintf(b, sizeof(b), "%ld", val);
    aeth_prefs_set(p, key, b);
}

static int write_one(const char *dev, const char *name, const char *text, int secret)
{
    char apath[256], host[AETHER_PATH_MAX], tmp[AETHER_PATH_MAX + 8];
    snprintf(apath, sizeof(apath), "%s:Sys", dev);
    if (aeth_resolve(apath, ARF_EXISTING, host, sizeof(host)) < 0)
    {
        /* Sys/ is missing: make it */
        char base[AETHER_PATH_MAX];
        snprintf(apath, sizeof(apath), "%s:", dev);
        if (aeth_resolve(apath, ARF_EXISTING, base, sizeof(base)) < 0)
            return -1;
        snprintf(host, sizeof(host), "%s/Sys", base);
        mkdir(host, 0755);
    }
    char file[AETHER_PATH_MAX];
    snprintf(file, sizeof(file), "%s/%s", host, name);
    snprintf(tmp, sizeof(tmp), "%s.new", file);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, secret ? 0600 : 0644);
    if (fd < 0)
        return -1;
    size_t len = strlen(text);
    int ok = write(fd, text, len) == (ssize_t)len && fsync(fd) == 0;
    close(fd);
    /* written whole, then renamed: readers never see half a file */
    if (!ok || rename(tmp, file) < 0)
    {
        unlink(tmp);
        return -1;
    }
    return 0;
}

int aeth_prefs_write_raw(const char *name, const char *text, int archive, int secret)
{
    int rc = write_one("ENV", name, text, secret);
    if (archive && write_one("ENVARC", name, text, secret) < 0)
        rc = -1;
    return rc;
}

int aeth_prefs_save(const struct aeth_prefs *p, const char *name, int archive, int secret)
{
    size_t cap = 256, len = 0;
    char *text = malloc(cap);
    text[0] = 0;
    for (int i = -1; i < p->n; i++)
    {
        char line[2200];
        if (i < 0)
        {
            if (!p->comment)
                continue;
            snprintf(line, sizeof(line), "%s\n", p->comment);
        }
        else
            snprintf(line, sizeof(line), "%s=%s\n", p->key[i], p->val[i]);
        size_t l = strlen(line);
        if (len + l + 1 > cap)
        {
            cap = (len + l + 1) * 2;
            text = realloc(text, cap);
        }
        memcpy(text + len, line, l + 1);
        len += l;
    }
    int rc = aeth_prefs_write_raw(name, text, archive, secret);
    free(text);
    return rc;
}

void aeth_prefs_free(struct aeth_prefs *p)
{
    if (!p)
        return;
    for (int i = 0; i < p->n; i++)
    {
        free(p->key[i]);
        free(p->val[i]);
    }
    free(p->key);
    free(p->val);
    free(p->comment);
    free(p);
}
