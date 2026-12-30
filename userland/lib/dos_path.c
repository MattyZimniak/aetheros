/*
 * AetherOS libaether — AmigaDOS paths on top of Linux (see include/aether/dos.h).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/dos.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

const char *aeth_rundir(void)
{
    const char *r = getenv("AETHER_RUN");
    return (r && *r) ? r : "/run/aether";
}

static int join(char *out, size_t outsz, const char *a, const char *b)
{
    int n = snprintf(out, outsz, "%s/%s", a, b);
    if (n < 0 || (size_t)n >= outsz)
    {
        errno = ENAMETOOLONG;
        return -1;
    }
    return 0;
}

static int valid_name(const char *name)
{
    size_t n = strlen(name);
    if (n == 0 || n > AETHER_NAME_MAX)
        return 0;
    for (const char *p = name; *p; p++)
        if (*p == ':' || *p == '/' || (unsigned char)*p < 32)
            return 0;
    return 1;
}

/* Entry of dir whose name equals name ignoring case; exact match first. 1 = found */
static int find_nocase(const char *dir, const char *name, char *found, size_t fsz)
{
    char p[AETHER_PATH_MAX];
    DIR *d;
    struct dirent *e;
    int ok = 0;

    if (join(p, sizeof(p), dir, name) == 0 && access(p, F_OK) == 0)
    {
        snprintf(found, fsz, "%s", name);
        return 1;
    }
    d = opendir(dir);
    if (!d)
        return 0;
    while ((e = readdir(d)))
    {
        if (!strcasecmp(e->d_name, name) && strlen(e->d_name) < fsz)
        {
            snprintf(found, fsz, "%s", e->d_name);
            ok = 1;
            break;
        }
    }
    closedir(d);
    return ok;
}

/* Directories a device name stands for: assign lines first, else the volume root. Returns the count. */
static int device_dirs(const char *name, char dirs[][AETHER_PATH_MAX], int max)
{
    char sub[AETHER_PATH_MAX], real[AETHER_NAME_MAX + 1], p[AETHER_PATH_MAX];
    int n = 0;

    snprintf(sub, sizeof(sub), "%s/assign", aeth_rundir());
    if (find_nocase(sub, name, real, sizeof(real)) && join(p, sizeof(p), sub, real) == 0)
    {
        FILE *f = fopen(p, "r");
        if (f)
        {
            char line[AETHER_PATH_MAX];
            while (n < max && fgets(line, sizeof(line), f))
            {
                line[strcspn(line, "\n")] = 0;
                if (line[0] == '/')
                    snprintf(dirs[n++], AETHER_PATH_MAX, "%s", line);
            }
            fclose(f);
        }
        if (n)
            return n;
    }
    snprintf(sub, sizeof(sub), "%s/vol", aeth_rundir());
    if (find_nocase(sub, name, real, sizeof(real)) && join(p, sizeof(p), sub, real) == 0)
    {
        ssize_t l = readlink(p, dirs[0], AETHER_PATH_MAX - 1);
        if (l > 0)
        {
            dirs[0][l] = 0;
            return 1;
        }
    }
    return 0;
}

/* Volume root holding a Linux path (longest match); name gets the volume name. 0 = found */
static int volume_of(const char *host, char *root, size_t rsz, char *name, size_t nsz)
{
    char sub[AETHER_PATH_MAX], p[AETHER_PATH_MAX], target[AETHER_PATH_MAX];
    size_t best = 0;
    DIR *d;
    struct dirent *e;

    snprintf(sub, sizeof(sub), "%s/vol", aeth_rundir());
    d = opendir(sub);
    if (!d)
        return -1;
    while ((e = readdir(d)))
    {
        ssize_t l;
        size_t tl;
        if (e->d_name[0] == '.')
            continue;
        if (join(p, sizeof(p), sub, e->d_name) < 0)
            continue;
        l = readlink(p, target, sizeof(target) - 1);
        if (l <= 0)
            continue;
        target[l] = 0;
        while (l > 1 && target[l - 1] == '/')
            target[--l] = 0;
        tl = (size_t)l;
        if (!strncmp(host, target, tl) && (host[tl] == 0 || host[tl] == '/' || tl == 1) && tl > best)
        {
            best = tl;
            snprintf(root, rsz, "%s", target);
            snprintf(name, nsz, "%s", e->d_name);
        }
    }
    closedir(d);
    return best ? 0 : -1;
}

/*
 * Apply the part after the device to base. Amiga rules: one '/' separates names,
 * every further '/' (and a leading one) goes to the parent directory.
 */
static int walk(const char *base, const char *stop, const char *rest, int flags, char *out, size_t outsz)
{
    char cur[AETHER_PATH_MAX];
    const char *s = rest;

    if (snprintf(cur, sizeof(cur), "%s", base) >= (int)sizeof(cur))
        return errno = ENAMETOOLONG, -1;

    while (*s)
    {
        if (*s == '/')
        {
            /* parent; never above the volume root or '/' */
            char *slash = strrchr(cur, '/');
            if ((stop && !strcmp(cur, stop)) || !slash || slash == cur)
                return errno = ENOENT, -1;
            *slash = 0;
            s++;
            continue;
        }

        char comp[NAME_MAX + 1], found[NAME_MAX + 1];
        size_t n = strcspn(s, "/");
        if (n > NAME_MAX)
            return errno = ENAMETOOLONG, -1;
        memcpy(comp, s, n);
        comp[n] = 0;
        s += n;
        if (*s == '/')
            s++;                     /* the separator; any further '/' is a parent */
        if (!strcmp(comp, ".") || !strcmp(comp, ".."))
            return errno = EINVAL, -1;

        int last = (*s == 0);
        if (!find_nocase(cur, comp, found, sizeof(found)))
        {
            if ((flags & ARF_EXISTING) || !last)
                return errno = ENOENT, -1;
            snprintf(found, sizeof(found), "%s", comp);   /* a new object keeps the given case */
        }
        size_t cl = strlen(cur);
        if (snprintf(cur + cl, sizeof(cur) - cl, "%s%s", (cl && cur[cl - 1] == '/') ? "" : "/", found)
            >= (int)(sizeof(cur) - cl))
            return errno = ENAMETOOLONG, -1;
    }
    if (snprintf(out, outsz, "%s", cur) >= (int)outsz)
        return errno = ENAMETOOLONG, -1;
    return 0;
}

int aeth_resolve(const char *apath, int flags, char *out, size_t outsz)
{
    static char dirs[16][AETHER_PATH_MAX];
    const char *colon = strchr(apath, ':');
    const char *slash = strchr(apath, '/');
    char cwd[AETHER_PATH_MAX], root[AETHER_PATH_MAX], vname[AETHER_NAME_MAX + 1];
    int count;

    if (!getcwd(cwd, sizeof(cwd)))
        return -1;

    if (!colon || (slash && slash < colon))
        return walk(cwd, NULL, apath, flags, out, outsz);   /* relative */

    if (colon == apath)
    {
        /* ":name" = from the root of the current directory's volume */
        if (volume_of(cwd, root, sizeof(root), vname, sizeof(vname)) < 0)
            return errno = ENOENT, -1;
        return walk(root, root, colon + 1, flags, out, outsz);
    }

    char name[AETHER_NAME_MAX + 1];
    size_t nl = (size_t)(colon - apath);
    if (nl > AETHER_NAME_MAX)
        return errno = ENOENT, -1;
    memcpy(name, apath, nl);
    name[nl] = 0;
    if (strchr(colon + 1, ':'))
        return errno = EINVAL, -1;

    count = device_dirs(name, dirs, 16);
    if (count == 0)
        return errno = ENOENT, -1;

    for (int i = 0; i < count; i++)
    {
        char vroot[AETHER_PATH_MAX];
        const char *stop = NULL;
        /* a volume's root is a hard stop for '/'; an assign may go to its parent */
        if (volume_of(dirs[i], vroot, sizeof(vroot), vname, sizeof(vname)) == 0)
            stop = vroot;
        if (walk(dirs[i], stop, colon + 1, flags, out, outsz) == 0)
        {
            struct stat st;
            if (count == 1 || !(flags & (ARF_EXISTING | ARF_PARENT)))
                return 0;
            if (flags & ARF_EXISTING)
            {
                if (lstat(out, &st) == 0)
                    return 0;
            }
            else
            {
                char parent[AETHER_PATH_MAX];
                snprintf(parent, sizeof(parent), "%s", out);
                char *sl = strrchr(parent, '/');
                if (sl && sl != parent)
                    *sl = 0;
                if (stat(parent, &st) == 0 && S_ISDIR(st.st_mode))
                    return 0;
            }
        }
    }
    return errno = ENOENT, -1;
}

int aeth_to_amiga(const char *hostpath, char *out, size_t outsz)
{
    char real[AETHER_PATH_MAX], root[AETHER_PATH_MAX], name[AETHER_NAME_MAX + 1];
    const char *h = hostpath;

    if (realpath(hostpath, real))
        h = real;
    if (volume_of(h, root, sizeof(root), name, sizeof(name)) < 0)
        return errno = ENOENT, -1;
    const char *rest = h + strlen(root);
    if (strcmp(root, "/") == 0)
        rest = h;
    while (*rest == '/')
        rest++;
    if (snprintf(out, outsz, "%s:%s", name, rest) >= (int)outsz)
        return errno = ENAMETOOLONG, -1;
    return 0;
}

static int ensure_dir(const char *sub, char *out, size_t outsz)
{
    snprintf(out, outsz, "%s", aeth_rundir());
    mkdir(out, 0755);
    if (join(out, outsz, aeth_rundir(), sub) < 0)
        return -1;
    if (mkdir(out, 0755) < 0 && errno != EEXIST)
        return -1;
    return 0;
}

int aeth_volume_add(const char *name, const char *hostroot)
{
    char dir[AETHER_PATH_MAX], p[AETHER_PATH_MAX], tmp[AETHER_PATH_MAX], real[AETHER_NAME_MAX + 1];

    if (!valid_name(name) || hostroot[0] != '/')
        return errno = EINVAL, -1;
    if (ensure_dir("vol", dir, sizeof(dir)) < 0)
        return -1;
    /* one volume per name, whatever its case */
    if (find_nocase(dir, name, real, sizeof(real)) && join(p, sizeof(p), dir, real) == 0)
        unlink(p);
    if (join(p, sizeof(p), dir, name) < 0)
        return -1;
    snprintf(tmp, sizeof(tmp), "%s.%d", p, (int)getpid());
    unlink(tmp);
    if (symlink(hostroot, tmp) < 0)
        return -1;
    return rename(tmp, p);
}

int aeth_volume_remove(const char *name)
{
    char dir[AETHER_PATH_MAX], p[AETHER_PATH_MAX], real[AETHER_NAME_MAX + 1];
    snprintf(dir, sizeof(dir), "%s/vol", aeth_rundir());
    if (!find_nocase(dir, name, real, sizeof(real)) || join(p, sizeof(p), dir, real) < 0)
        return errno = ENOENT, -1;
    return unlink(p);
}

int aeth_assign(const char *name, const char *hostdir, enum aeth_assign_mode mode)
{
    char dir[AETHER_PATH_MAX], p[AETHER_PATH_MAX], tmp[AETHER_PATH_MAX], real[AETHER_NAME_MAX + 1];
    char lines[16][AETHER_PATH_MAX];
    int n = 0, lockfd, rc = -1;

    if (!valid_name(name))
        return errno = EINVAL, -1;
    if (mode != ASSIGN_REMOVE && (!hostdir || hostdir[0] != '/'))
        return errno = EINVAL, -1;
    if (ensure_dir("assign", dir, sizeof(dir)) < 0)
        return -1;

    /* one writer at a time: every Assign takes the same lock */
    snprintf(tmp, sizeof(tmp), "%s/.lock", dir);
    lockfd = open(tmp, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lockfd < 0 || flock(lockfd, LOCK_EX) < 0)
        goto out;

    if (find_nocase(dir, name, real, sizeof(real)))
    {
        join(p, sizeof(p), dir, real);
        FILE *f = fopen(p, "r");
        if (f)
        {
            while (n < 16 && fgets(lines[n], AETHER_PATH_MAX, f))
            {
                lines[n][strcspn(lines[n], "\n")] = 0;
                if (lines[n][0])
                    n++;
            }
            fclose(f);
        }
        if (strcmp(real, name) && (mode == ASSIGN_SET))
            unlink(p);                 /* renamed case: the new spelling wins */
        else
            name = real;
    }

    switch (mode)
    {
    case ASSIGN_SET:
        n = 0;
        /* fall through */
    case ASSIGN_ADD:
        if (n == 16)
        {
            errno = ENOSPC;
            goto out;
        }
        snprintf(lines[n++], AETHER_PATH_MAX, "%s", hostdir);
        break;
    case ASSIGN_REMOVE_PATH:
    {
        int k = 0;
        for (int i = 0; i < n; i++)
            if (strcmp(lines[i], hostdir))
                memcpy(lines[k++], lines[i], AETHER_PATH_MAX);
        if (k == n)
        {
            errno = ENOENT;
            goto out;
        }
        n = k;
        break;
    }
    case ASSIGN_REMOVE:
        n = 0;
        break;
    }

    join(p, sizeof(p), dir, name);
    if (n == 0)
    {
        rc = (unlink(p) < 0 && errno != ENOENT) ? -1 : 0;
        goto out;
    }
    snprintf(tmp, sizeof(tmp), "%s.%d", p, (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f)
        goto out;
    for (int i = 0; i < n; i++)
        fprintf(f, "%s\n", lines[i]);
    if (fclose(f) != 0)
        goto out;
    rc = rename(tmp, p);
out:
    if (lockfd >= 0)
        close(lockfd);
    return rc;
}

int aeth_devices(aeth_device_cb cb, void *user)
{
    static const char *subs[2] = { "vol", "assign" };
    char dir[AETHER_PATH_MAX];

    for (int k = 0; k < 2; k++)
    {
        DIR *d;
        struct dirent *e;
        snprintf(dir, sizeof(dir), "%s/%s", aeth_rundir(), subs[k]);
        d = opendir(dir);
        if (!d)
            continue;
        while ((e = readdir(d)))
        {
            static char dirs[16][AETHER_PATH_MAX];
            int n;
            if (e->d_name[0] == '.' || strchr(e->d_name, '.'))
                continue;
            if (k == 0)
            {
                char p[AETHER_PATH_MAX];
                ssize_t l;
                join(p, sizeof(p), dir, e->d_name);
                l = readlink(p, dirs[0], AETHER_PATH_MAX - 1);
                if (l <= 0)
                    continue;
                dirs[0][l] = 0;
                n = 1;
            }
            else
                n = device_dirs(e->d_name, dirs, 16);
            for (int i = 0; i < n; i++)
                if (cb(k == 0 ? 'V' : 'A', e->d_name, dirs[i], user))
                {
                    closedir(d);
                    return 0;
                }
        }
        closedir(d);
    }
    return 0;
}
