/* AetherOS — the Linux base in SYS:Linux (see aether/linuxbase.h). SPDX-License-Identifier: LicenseRef-LCL-1.5 */
#define _GNU_SOURCE
#include <aether/dos.h>
#include <aether/linuxbase.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/loop.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

const char *aeth_lb_mountpoint(void)
{
    static char mp[1024];
    snprintf(mp, sizeof(mp), "%s/linux", aeth_rundir());
    return mp;
}

static int ends_with(const char *s, const char *e)
{
    size_t a = strlen(s), b = strlen(e);
    return a >= b && !strcmp(s + a - b, e);
}

static int by_name_desc(const void *a, const void *b)
{
    return strcmp(((const struct aeth_lb_entry *)b)->name, ((const struct aeth_lb_entry *)a)->name);
}

/* the file backing the loop device mounted at the mount point, "" when none */
static void mounted_file(char *out, size_t len)
{
    out[0] = 0;
    struct stat st;
    if (stat(aeth_lb_mountpoint(), &st) < 0)
        return;
    char p[128];
    snprintf(p, sizeof(p), "/sys/dev/block/%u:%u/loop/backing_file", major(st.st_dev), minor(st.st_dev));
    FILE *f = fopen(p, "r");
    if (f)
    {
        if (fgets(out, (int)len, f))
            out[strcspn(out, "\n")] = 0;
        fclose(f);
    }
}

int aeth_lb_list(struct aeth_lb_entry *out, int max)
{
    char dir[1024];
    if (aeth_resolve(AETH_LB_DIR, ARF_EXISTING, dir, sizeof(dir)) < 0)
        return -1;
    DIR *d = opendir(dir);
    if (!d)
        return -1;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < max)
    {
        if (e->d_name[0] == '.' || !ends_with(e->d_name, ".sqfs"))
            continue;
        struct aeth_lb_entry *x = &out[n];
        memset(x, 0, sizeof(*x));
        snprintf(x->name, sizeof(x->name), "%s", e->d_name);
        snprintf(x->path, sizeof(x->path), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(x->path, &st) < 0)
            continue;
        x->size = st.st_size;
        x->mtime = st.st_mtime;
        char txt[1100];
        snprintf(txt, sizeof(txt), "%.*s.txt", (int)(strlen(x->path) - 5), x->path);
        FILE *f = fopen(txt, "r");
        if (f)
        {
            /* the package list: show how many there are */
            int lines = 0, c;
            while ((c = fgetc(f)) != EOF)
                lines += c == '\n';
            fclose(f);
            snprintf(x->info, sizeof(x->info), "%d pakietów", lines);
        }
        n++;
    }
    closedir(d);
    qsort(out, (size_t)n, sizeof(*out), by_name_desc);

    char act[256] = "", ap[1024], cur[1024];
    if (aeth_resolve(AETH_LB_ACTIVE, ARF_EXISTING, ap, sizeof(ap)) == 0)
    {
        FILE *f = fopen(ap, "r");
        if (f)
        {
            if (fgets(act, sizeof(act), f))
                act[strcspn(act, "\r\n")] = 0;
            fclose(f);
        }
    }
    mounted_file(cur, sizeof(cur));
    int chosen = -1;
    for (int i = 0; i < n; i++)
    {
        if (act[0] && !strcmp(out[i].name, act))
            chosen = i;
        out[i].mounted = cur[0] && !strcmp(cur, out[i].path);
    }
    if (chosen < 0 && n)
        chosen = 0;                 /* no choice (or it was deleted): the newest */
    if (chosen >= 0)
        out[chosen].active = 1;
    return n;
}

int aeth_lb_set_active(const char *name)
{
    char ap[1024];
    if (aeth_resolve(AETH_LB_ACTIVE, ARF_PARENT, ap, sizeof(ap)) < 0)
        return -ENOENT;
    if (!name)
        return unlink(ap) == 0 || errno == ENOENT ? 0 : -errno;
    if (strchr(name, '/'))
        return -EINVAL;
    char tmp[1100];
    snprintf(tmp, sizeof(tmp), "%s.new", ap);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return -errno;
    fprintf(f, "%s\n", name);
    if (fclose(f) || rename(tmp, ap))
        return -errno;
    return 0;
}

int aeth_lb_mount(const char *sqfs, const char *dir)
{
    int ffd = open(sqfs, O_RDONLY | O_CLOEXEC);
    if (ffd < 0)
        return -errno;
    int ctl = open("/dev/loop-control", O_RDWR | O_CLOEXEC);
    if (ctl < 0)
    {
        int e = -errno;
        close(ffd);
        return e;
    }
    int err = -EBUSY;
    for (int tries = 0; tries < 8; tries++)
    {
        int nr = ioctl(ctl, LOOP_CTL_GET_FREE);
        if (nr < 0)
        {
            err = -errno;
            break;
        }
        char dev[32];
        snprintf(dev, sizeof(dev), "/dev/loop%d", nr);
        int lfd = open(dev, O_RDONLY | O_CLOEXEC);
        if (lfd < 0 && errno == ENOENT)
        {
            /* no devtmpfs node yet: make it */
            mknod(dev, S_IFBLK | 0660, makedev(7, (unsigned)nr));
            lfd = open(dev, O_RDONLY | O_CLOEXEC);
        }
        if (lfd < 0)
        {
            err = -errno;
            break;
        }
        struct loop_config cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.fd = (unsigned)ffd;
        cfg.info.lo_flags = LO_FLAGS_READ_ONLY | LO_FLAGS_AUTOCLEAR;
        snprintf((char *)cfg.info.lo_file_name, sizeof(cfg.info.lo_file_name), "%s", sqfs);
        if (ioctl(lfd, LOOP_CONFIGURE, &cfg) < 0)
        {
            err = -errno;
            close(lfd);
            if (err == -EBUSY)
                continue;          /* someone took it meanwhile */
            break;
        }
        mkdir(dir, 0755);
        if (mount(dev, dir, "squashfs", MS_RDONLY | MS_NODEV | MS_NOSUID, NULL) < 0)
        {
            err = -errno;
            ioctl(lfd, LOOP_CLR_FD, 0);
        }
        else
            err = 0;
        close(lfd);                  /* AUTOCLEAR: the loop device goes with the unmount */
        break;
    }
    close(ctl);
    close(ffd);
    return err;
}

int aeth_lb_mount_active(void)
{
    struct aeth_lb_entry *e = calloc(64, sizeof(*e));
    if (!e)
        return -ENOMEM;
    int n = aeth_lb_list(e, 64), rc = -ENOENT;
    for (int i = 0; i < n; i++)
    {
        if (!e[i].active)
            continue;
        if (e[i].mounted)
        {
            rc = 0;
            break;
        }
        /* programs still running from the old base keep it busy: detach it, they go on */
        umount2(aeth_lb_mountpoint(), MNT_DETACH);
        rc = aeth_lb_mount(e[i].path, aeth_lb_mountpoint());
        break;
    }
    free(e);
    return rc;
}
