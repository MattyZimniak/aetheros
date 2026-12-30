/*
 * AetherOS aether-init — process 1.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 * Mounts what Linux needs, finds the AetherOS partitions and makes them Amiga volumes
 * (libaether: SYS:, Work:, RAM:, the standard assigns), and runs what makes a laptop a
 * computer without a desktop: power and reset keys, brightness, volume, lid and sleep,
 * battery state, Wi-Fi (wpa_supplicant) and DHCP. Then it starts S:Startup-Sequence in
 * the AetherOS Shell, reaps finished processes and powers off when asked.
 *
 * Grew out of the AROS-era process 1 (aros-src/arch/all-linux/bootstrap/aetheros_pid1.c).
 */

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <linux/fb.h>
#include <net/if.h>
#include <sys/socket.h>
#include <sys/inotify.h>
#include <sys/wait.h>
#include <linux/input.h>
#include <poll.h>
#include <linux/kd.h>
#include <sys/ioctl.h>
#include <sys/klog.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <termios.h>
#include <time.h>

#include <aether/dos.h>
#include <aether/timeprefs.h>
#include <aether/linuxbase.h>

#define SYSMNT "/aether"                 /* volumes are mounted under it: /aether/SYS, /aether/Work */
#define ESPMNT SYSMNT "/ESP"            /* EFI partition: Kickstart, logs, Wi-Fi networks; no volume */
#define RUNDIR "/run/aether"
#define ENVDIR SYSMNT "/RAM/Env"        /* ENV: = RAM:Env, as on the Amiga */
static char logdir[300] = RUNDIR;       /* logs: ESP:AetherOS once the EFI partition is mounted */

static void say(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("[aether-init] ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

static void mnt(const char *src, const char *dst, const char *type, unsigned long fl, const char *data)
{
    mkdir(dst, 0755);
    if (mount(src, dst, type, fl, data) && errno != EBUSY)
        say("mount %s on %s: %s", type, dst, strerror(errno));
}

static void load_modules(void)
{
    FILE *f = fopen("/etc/aetheros/modules", "r");
    char line[512];
    if (!f)
        return;
    while (fgets(line, sizeof(line), f))
    {
        line[strcspn(line, "\r\n")] = 0;
        if (!line[0] || line[0] == '#')
            continue;
        int fd = open(line, O_RDONLY | O_CLOEXEC);
        if (fd < 0)
        {
            say("brak modułu %s", line);
            continue;
        }
        if (syscall(SYS_finit_module, fd, "", 0) && errno != EEXIST)
            say("moduł %s: %s", line, strerror(errno));
        close(fd);
    }
    fclose(f);
}

/* Wartość parametru jądra (np. aetheros.root=) z /proc/cmdline */
static int cmdline_arg(const char *key, char *out, size_t len)
{
    char buf[2048];
    FILE *f = fopen("/proc/cmdline", "r");
    size_t n;
    if (!f)
        return 0;
    n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    for (char *t = strtok(buf, " \n"); t; t = strtok(NULL, " \n"))
        if (!strncmp(t, key, strlen(key)) && t[strlen(key)] == '=')
        {
            snprintf(out, len, "%s", t + strlen(key) + 1);
            return 1;
        }
    return 0;
}


/* Partycja EFI z Kickstartem: FAT32 z etykietą AETHEROS (bez udev szukamy jej sami) */
static int find_esp(char *out, size_t len)
{
    DIR *d = opendir("/sys/class/block");
    struct dirent *e;
    int found = 0;
    if (!d)
        return 0;
    while (!found && (e = readdir(d)))
    {
        char path[300];
        unsigned char bs[90];
        if (e->d_name[0] == '.' || !strncmp(e->d_name, "loop", 4) || !strncmp(e->d_name, "ram", 3))
            continue;
        snprintf(path, sizeof(path), "/dev/%s", e->d_name);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            continue;
        if (pread(fd, bs, sizeof(bs), 0) == (ssize_t)sizeof(bs) &&
            !memcmp(bs + 0x52, "FAT32", 5) && !memcmp(bs + 0x47, "AETHEROS   ", 11))
        {
            snprintf(out, len, "%s", path);
            found = 1;
        }
        close(fd);
    }
    closedir(d);
    return found;
}

static int read_sys(const char *dev, const char *file, char *out, size_t len)
{
    char path[300];
    snprintf(path, sizeof(path), "/sys/class/block/%s/%s", dev, file);
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    int n = fread(out, 1, len - 1, f);
    fclose(f);
    out[n > 0 ? n : 0] = 0;
    return n > 0;
}

static void write_sysctl(const char *path, const char *val)
{
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd >= 0)
    {
        if (write(fd, val, strlen(val)) < 0)
            say("%s: %s", path, strerror(errno));
        close(fd);
    }
}

static void mount_esp(void)
{
    char dev[256] = "";
    for (int i = 0; i < 100 && !find_esp(dev, sizeof(dev)); i++)
    {
        struct timespec ts = { 0, 100 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
    if (!dev[0])
    {
        say("nie znaleziono partycji EFI z etykietą AETHEROS");
        return;
    }
    mkdir(ESPMNT, 0755);
    if (mount(dev, ESPMNT, "vfat", MS_NOATIME | MS_NOSUID | MS_NODEV | MS_NOEXEC, "umask=077,shortname=mixed"))
    {
        say("nie mogę zamontować partycji EFI %s: %s", dev, strerror(errno));
        return;
    }
    mkdir(ESPMNT "/AetherOS", 0700);
    snprintf(logdir, sizeof(logdir), ESPMNT "/AetherOS");
}

/*
 * AetherOS partitions are GPT partitions named AETHEROS_<NAME> holding ext4:
 * AETHEROS_SYS is the system (volume "System", assign SYS:), AETHEROS_WORK the
 * user's (volume "Work"); any other AETHEROS_<NAME> becomes volume <Name>.
 * aetheros.root=/dev/... overrides where SYS: comes from (tests, QEMU).
 */
struct vol { char part[40]; char name[32]; char mnt[64]; };
static struct vol vols[16];
static int nvols;

static void volume_name(const char *part, char *out, size_t len)
{
    if (!strcmp(part, "SYS"))
        snprintf(out, len, "System");
    else
    {
        /* WORK -> Work, GAMES -> Games */
        snprintf(out, len, "%s", part);
        for (char *c = out + 1; *c; c++)
            if (*c >= 'A' && *c <= 'Z')
                *c += 32;
    }
}

static int mount_volume(const char *dev, const char *part)
{
    struct vol *v;
    if (nvols == (int)(sizeof(vols) / sizeof(vols[0])))
        return -1;
    v = &vols[nvols];
    snprintf(v->part, sizeof(v->part), "%s", part);
    volume_name(part, v->name, sizeof(v->name));
    snprintf(v->mnt, sizeof(v->mnt), SYSMNT "/%s", strcmp(part, "SYS") ? v->name : "SYS");
    mkdir(v->mnt, 0755);
    if (mount(dev, v->mnt, "ext4", MS_NOATIME, NULL))
    {
        say("nie mogę zamontować %s (%s) jako ext4: %s", part, dev, strerror(errno));
        return -1;
    }
    say("wolumin %s: %s na %s", v->name, dev, v->mnt);
    nvols++;
    return 0;
}

static void mount_volumes(void)
{
    char dev[256];
    int have_sys = 0;

    if (cmdline_arg("aetheros.root", dev, sizeof(dev)))
    {
        for (int i = 0; i < 100 && access(dev, F_OK); i++)
        {
            struct timespec ts = { 0, 100 * 1000 * 1000 };
            nanosleep(&ts, NULL);
        }
        have_sys = !mount_volume(dev, "SYS");
    }
    /* the disk shows up a moment after its driver loads (USB: a few seconds) */
    for (int tries = 0; tries < 100; tries++)
    {
        DIR *d = opendir("/sys/class/block");
        struct dirent *e;
        int seen_sys = have_sys;
        if (d)
        {
            while ((e = readdir(d)))
            {
                char uevent[1024], part[40];
                char *p;
                int n = 0, known = 0;
                if (e->d_name[0] == '.' || !read_sys(e->d_name, "uevent", uevent, sizeof(uevent)))
                    continue;
                p = strstr(uevent, "PARTNAME=AETHEROS_");
                if (!p)
                    continue;
                p += strlen("PARTNAME=AETHEROS_");
                while (n < (int)sizeof(part) - 1 && p[n] && p[n] != '\n')
                {
                    part[n] = p[n];
                    n++;
                }
                part[n] = 0;
                if (!n)
                    continue;
                if (!strcmp(part, "SYS"))
                    seen_sys = 1;
                for (int i = 0; i < nvols; i++)
                    known |= !strcmp(vols[i].part, part);
                if (known || (have_sys && !strcmp(part, "SYS")))
                    continue;
                snprintf(dev, sizeof(dev), "/dev/%s", e->d_name);
                mount_volume(dev, part);
            }
            closedir(d);
        }
        if (seen_sys)
            break;
        struct timespec ts = { 0, 100 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
}

/* The Linux base for Linux programs (the .sqfs files in SYS:Linux): the chosen one at RUNDIR/linux */
static void mount_linux_base(void)
{
    int rc = aeth_lb_mount_active();
    if (rc == 0)
        say("baza Linuksa: %s", aeth_lb_mountpoint());
    else if (rc != -ENOENT)
        say("baza Linuksa: nie mogę zamontować: %s", strerror(-rc));
}

/* Volumes and the standard assigns, as an Amiga sets them up at boot */
static void amiga_devices(void)
{
    static const char *sysdirs[][2] = {
        { "C", "C" }, { "S", "S" }, { "L", "L" }, { "LIBS", "Libs" }, { "DEVS", "Devs" },
        { "FONTS", "Fonts" }, { "LOCALE", "Locale" }, { "ENVARC", "Prefs/Env-Archive" },
    };
    char path[300];

    setenv("AETHER_RUN", RUNDIR, 1);
    mkdir(RUNDIR, 0755);
    mnt("tmpfs", SYSMNT "/RAM", "tmpfs", MS_NOSUID | MS_NODEV, "mode=1777");
    mkdir(SYSMNT "/RAM/T", 01777);
    mkdir(ENVDIR, 0755);
    for (int i = 0; i < nvols; i++)
        aeth_volume_add(vols[i].name, vols[i].mnt);
    aeth_volume_add("Ram Disk", SYSMNT "/RAM");
    aeth_assign("RAM", SYSMNT "/RAM", ASSIGN_SET);
    aeth_assign("T", SYSMNT "/RAM/T", ASSIGN_SET);
    aeth_assign("ENV", ENVDIR, ASSIGN_SET);
    if (access(SYSMNT "/SYS", F_OK) == 0)
    {
        aeth_assign("SYS", SYSMNT "/SYS", ASSIGN_SET);
        for (size_t i = 0; i < sizeof(sysdirs) / sizeof(sysdirs[0]); i++)
        {
            snprintf(path, sizeof(path), SYSMNT "/SYS/%s", sysdirs[i][1]);
            if (access(path, F_OK) == 0)
                aeth_assign(sysdirs[i][0], path, ASSIGN_SET);
        }
    }
}

/* Urządzenia wejścia (np. mysz PS/2, touchpad przez SMBus) rejestrują się chwilę po załadowaniu
   sterownika: czekamy, aż ich liczba przestanie rosnąć, zanim wystartuje ekran. */
static int count_input(void)
{
    DIR *d = opendir("/dev/input");
    struct dirent *e;
    int n = 0;
    if (!d)
        return 0;
    while ((e = readdir(d)))
        if (!strncmp(e->d_name, "event", 5))
            n++;
    closedir(d);
    return n;
}

static void settle_input(void)
{
    int last = -1, stable = 0;
    for (int i = 0; i < 60 && stable < 15; i++)     /* do 6 s, stabilnie przez 1,5 s (touchpad przez SMBus zgłasza się później) */
    {
        int n = count_input();
        stable = (n == last) ? stable + 1 : 0;
        last = n;
        struct timespec ts = { 0, 100 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
    say("urządzenia wejścia: %d", last);
}

/* udev: device names and properties (libinput needs them), hotplug, firmware. The initramfs
 * carries systemd-udevd with a short set of rules; without it, aether-display opens the
 * input devices itself. */
static void run_wait(char *const argv[])
{
    pid_t pid = fork();
    if (pid == 0)
    {
        execv(argv[0], argv);
        _exit(127);
    }
    int st;
    if (pid > 0)
        waitpid(pid, &st, 0);
}

static void start_udev(void)
{
    if (access("/usr/lib/systemd/systemd-udevd", X_OK))
        return;
    char *d[] = { "/usr/lib/systemd/systemd-udevd", "--daemon", "--resolve-names=never", NULL };
    char *t1[] = { "/usr/bin/udevadm", "trigger", "--type=subsystems", "--action=add", NULL };
    char *t2[] = { "/usr/bin/udevadm", "trigger", "--type=devices", "--action=add", NULL };
    char *s[] = { "/usr/bin/udevadm", "settle", "--timeout=8", NULL };
    run_wait(d);
    run_wait(t1);
    run_wait(t2);
    run_wait(s);
    say("udev gotowy");
}

static void start_log(void)
{
    char path[340];
    snprintf(path, sizeof(path), "%s/aetheros-boot.log", logdir);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        return;
    int len = klogctl(10 /* SYSLOG_ACTION_SIZE_BUFFER */, NULL, 0);
    if (len > 0)
    {
        char *buf = malloc(len);
        if (buf)
        {
            int n = klogctl(3 /* SYSLOG_ACTION_READ_ALL */, buf, len);
            if (n > 0 && write(fd, buf, n) < 0) { }
            free(buf);
        }
    }
    dup2(fd, 1);
    dup2(fd, 2);
    close(fd);
    setvbuf(stdout, NULL, _IOLBF, 0);
}

static void unmount_all(void)
{
    umount2(RUNDIR "/linux", MNT_DETACH);          /* the base's file is on SYS: */
    for (int i = nvols - 1; i >= 0; i--)
        umount2(vols[i].mnt, MNT_DETACH);
    umount2(SYSMNT "/RAM", MNT_DETACH);
    umount2(ESPMNT, MNT_DETACH);
}


/*
 * Klawisze systemowe, obsługiwane w procesie 1 (działają także, gdy ekran albo program się zawiesi —
 * jak reset na Amidze). Osobny mały proces czyta urządzenia wejścia bez wyłączności:
 *   - przycisk zasilania (KEY_POWER): wyłączenie komputera,
 *   - Ctrl + lewa Amiga + prawa Amiga: restart. Lewa Amiga = lewy klawisz Windows; prawa Amiga = prawy
 *     Windows, a na klawiaturach bez niego (ThinkPad X280) klawisz Menu albo PrtSc między prawym Alt
 *     i prawym Ctrl,
 *   - Ctrl + Alt + Delete: restart (zwyczaj z PC).
 * Przed wyłączeniem i restartem: sync i odmontowanie woluminów. Docelowo Workbench dostanie żądanie
 * zamknięcia z potwierdzeniem.
 */
#define KEYBIT(arr, k) (((arr)[(k) / (8 * sizeof(long))] >> ((k) % (8 * sizeof(long)))) & 1)

static void system_stop(int cmd)
{
    sync();
    usleep(200000);   /* programy dostają chwilę na zapis */
    sync();
    unmount_all();
    sync();
    reboot(cmd);
}

/*
 * Klawisze laptopa (X280: Fn+F5/F6 jasność, F1–F3 głośność, Fn+4 i pokrywa — uśpienie). Linux sam
 * ich nie obsługuje bez pulpitu, więc robi to ten sam proces, co reset i przycisk zasilania.
 */
static void backlight_step(int up)
{
    DIR *d = opendir("/sys/class/backlight");
    struct dirent *e;
    char path[300], buf[32];
    if (!d)
        return;
    while ((e = readdir(d)))
    {
        long cur, max, step;
        FILE *f;
        if (e->d_name[0] == '.')
            continue;
        snprintf(path, sizeof(path), "/sys/class/backlight/%s/max_brightness", e->d_name);
        if (!(f = fopen(path, "r")))
            continue;
        max = fgets(buf, sizeof(buf), f) ? atol(buf) : 0;
        fclose(f);
        snprintf(path, sizeof(path), "/sys/class/backlight/%s/brightness", e->d_name);
        if (max <= 0 || !(f = fopen(path, "r+")))
            continue;
        cur = fgets(buf, sizeof(buf), f) ? atol(buf) : 0;
        step = max / 20 ? max / 20 : 1;                         /* 5% */
        cur += up ? step : -step;
        if (cur < step)
            cur = step;                                         /* nie gasimy ekranu do zera */
        if (cur > max)
            cur = max;
        rewind(f);
        fprintf(f, "%ld\n", cur);
        fclose(f);
        break;                                                  /* pierwsze podświetlenie wystarczy */
    }
    closedir(d);
}

/* głośność wyjścia „Master” karty 0 (krok 5%) albo wyciszenie; przez libasound, jak unmute_sound() */
static void volume_change(int delta, int toggle_mute)
{
    void *h = dlopen("libasound.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!h)
        return;
#define SYM(r, name, args) r (*name) args = dlsym(h, #name)
    SYM(int, snd_mixer_open, (void **, int));
    SYM(int, snd_mixer_attach, (void *, const char *));
    SYM(int, snd_mixer_selem_register, (void *, void *, void *));
    SYM(int, snd_mixer_load, (void *));
    SYM(int, snd_mixer_close, (void *));
    SYM(void *, snd_mixer_first_elem, (void *));
    SYM(void *, snd_mixer_elem_next, (void *));
    SYM(const char *, snd_mixer_selem_get_name, (void *));
    SYM(int, snd_mixer_selem_has_playback_volume, (void *));
    SYM(int, snd_mixer_selem_has_playback_switch, (void *));
    SYM(int, snd_mixer_selem_get_playback_volume_range, (void *, long *, long *));
    SYM(int, snd_mixer_selem_get_playback_volume, (void *, int, long *));
    SYM(int, snd_mixer_selem_set_playback_volume_all, (void *, long));
    SYM(int, snd_mixer_selem_get_playback_switch, (void *, int, int *));
    SYM(int, snd_mixer_selem_set_playback_switch_all, (void *, int));
#undef SYM
    void *mix = NULL;
    if (!snd_mixer_open || !snd_mixer_attach || !snd_mixer_selem_register || !snd_mixer_load ||
        !snd_mixer_close || !snd_mixer_first_elem || !snd_mixer_elem_next || !snd_mixer_selem_get_name ||
        !snd_mixer_selem_has_playback_volume || !snd_mixer_selem_has_playback_switch ||
        !snd_mixer_selem_get_playback_volume_range || !snd_mixer_selem_get_playback_volume ||
        !snd_mixer_selem_set_playback_volume_all || !snd_mixer_selem_get_playback_switch ||
        !snd_mixer_selem_set_playback_switch_all || snd_mixer_open(&mix, 0) < 0)
        goto out;
    if (snd_mixer_attach(mix, "default") >= 0 && snd_mixer_selem_register(mix, NULL, NULL) >= 0 &&
        snd_mixer_load(mix) >= 0)
    {
        void *master = NULL, *e;
        for (e = snd_mixer_first_elem(mix); e; e = snd_mixer_elem_next(e))
        {
            const char *name = snd_mixer_selem_get_name(e);
            if (name && !strcmp(name, "Master"))
                master = e;
            else if (!master && snd_mixer_selem_has_playback_volume(e) && name && !strstr(name, "Mic"))
                master = e;
        }
        if (master && toggle_mute && snd_mixer_selem_has_playback_switch(master))
        {
            int on = 1;
            snd_mixer_selem_get_playback_switch(master, 0, &on);
            snd_mixer_selem_set_playback_switch_all(master, !on);
        }
        else if (master && snd_mixer_selem_has_playback_volume(master))
        {
            long lo, hi, cur = 0;
            if (snd_mixer_selem_get_playback_volume_range(master, &lo, &hi) >= 0 && hi > lo)
            {
                long step = (hi - lo) / 20 ? (hi - lo) / 20 : 1;
                snd_mixer_selem_get_playback_volume(master, 0, &cur);
                cur += delta > 0 ? step : -step;
                if (cur < lo)
                    cur = lo;
                if (cur > hi)
                    cur = hi;
                snd_mixer_selem_set_playback_volume_all(master, cur);
                say("głośność: %ld%%", (cur - lo) * 100 / (hi - lo));
                if (delta > 0 && snd_mixer_selem_has_playback_switch(master))
                    snd_mixer_selem_set_playback_switch_all(master, 1);   /* głośniej = bez wyciszenia */
            }
        }
    }
    snd_mixer_close(mix);
out:
    dlclose(h);
}

/*
 * Bateria: stan dla paska tytułu Workbencha (ENV:AetherOS-Battery), co 15 s. Kilka baterii = średnia
 * ważona pojemnością; „AC”, gdy zasilacz jest podłączony. Bez baterii pliku nie ma.
 */
static long read_long(const char *dir, const char *name)
{
    char path[300], buf[32];
    FILE *f;
    snprintf(path, sizeof(path), "/sys/class/power_supply/%s/%s", dir, name);
    if (!(f = fopen(path, "r")))
        return -1;
    long v = fgets(buf, sizeof(buf), f) ? atol(buf) : -1;
    fclose(f);
    return v;
}

static void battery_update(void)
{
    DIR *d = opendir("/sys/class/power_supply");
    struct dirent *e;
    long now = 0, full = 0, capsum = 0, n = 0;
    int ac = 0;
    if (!d)
        return;
    while ((e = readdir(d)))
    {
        char path[300], type[32] = "";
        FILE *f;
        if (e->d_name[0] == '.')
            continue;
        snprintf(path, sizeof(path), "/sys/class/power_supply/%s/type", e->d_name);
        if ((f = fopen(path, "r")))
        {
            if (!fgets(type, sizeof(type), f))
                type[0] = 0;
            fclose(f);
        }
        if (!strncmp(type, "Mains", 5) && read_long(e->d_name, "online") == 1)
            ac = 1;
        if (strncmp(type, "Battery", 7))
            continue;
        long cap = read_long(e->d_name, "capacity");
        long en = read_long(e->d_name, "energy_now"), ef = read_long(e->d_name, "energy_full");
        if (en < 0 || ef <= 0)
        {
            en = read_long(e->d_name, "charge_now");
            ef = read_long(e->d_name, "charge_full");
        }
        if (en >= 0 && ef > 0)
        {
            now += en;
            full += ef;
        }
        else if (cap >= 0)
        {
            capsum += cap;
            n++;
        }
    }
    closedir(d);

    const char *file = ENVDIR "/AetherOS-Battery";
    long pct = full > 0 ? (now * 100 + full / 2) / full : (n ? capsum / n : -1);
    if (pct < 0)
    {
        unlink(file);
        return;
    }
    if (pct > 100)
        pct = 100;
    FILE *f = fopen(ENVDIR "/AetherOS-Battery.new", "w");
    if (!f)
        return;
    fprintf(f, "Battery %ld%%%s\n", pct, ac ? " AC" : "");
    fclose(f);
    rename(ENVDIR "/AetherOS-Battery.new", file);
}

static void suspend_now(void)
{
    char state[16] = "mem";
    /* aetheros.sleep=freeze: uśpienie bez firmware (s2idle), gdy S3 na danym sprzęcie zawodzi */
    /* aetheros.sleep=off: pokrywa i Fn+4 nic nie robią */
    cmdline_arg("aetheros.sleep", state, sizeof(state));
    if (!strcmp(state, "off"))
        return;
    sync();
    write_sysctl("/sys/power/state", state);   /* wraca dopiero po wybudzeniu */
    say("wybudzenie");
    /* aether-display sets the mode again and redraws (this runs in the keys watcher: the pid from
     * the file aether-display writes) */
    FILE *pf = fopen(RUNDIR "/display.pid", "r");
    int dpid = 0;
    if (pf)
    {
        if (fscanf(pf, "%d", &dpid) != 1)
            dpid = 0;
        fclose(pf);
    }
    if (dpid > 1)
        kill(dpid, SIGUSR1);
}

static void system_keys_watcher(void)
{
    struct pollfd fds[32];
    unsigned char down[KEY_MAX + 1] = { 0 };
    int n = 0;
    pid_t pid = fork();
    if (pid != 0)
        return;

    prctl(PR_SET_NAME, "aetheros-keys");
    for (int i = 0; i < 32 && n < 32; i++)
    {
        char path[32];
        unsigned long keys[KEY_MAX / (8 * sizeof(long)) + 1] = { 0 };
        unsigned long sw[SW_MAX / (8 * sizeof(long)) + 1] = { 0 };
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            continue;
        int keyok = ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys) >= 0;
        int swok = ioctl(fd, EVIOCGBIT(EV_SW, sizeof(sw)), sw) >= 0;
        if ((keyok && (KEYBIT(keys, KEY_POWER) || KEYBIT(keys, KEY_LEFTCTRL) || KEYBIT(keys, KEY_BRIGHTNESSUP) ||
                       KEYBIT(keys, KEY_VOLUMEUP) || KEYBIT(keys, KEY_SLEEP))) ||
            (swok && KEYBIT(sw, SW_LID)))
        {
            fds[n].fd = fd;
            fds[n].events = POLLIN;
            n++;
        }
        else
            close(fd);
    }
    time_t last = 0;
    for (;;)
    {
        time_t t = time(NULL);
        if (t - last >= 15)
        {
            battery_update();
            last = t;
        }
        if (poll(fds, n, 15000) <= 0)
            continue;
        for (int i = 0; i < n; i++)
        {
            struct input_event ev[16];
            ssize_t r;
            if (!(fds[i].revents & POLLIN))
                continue;
            r = read(fds[i].fd, ev, sizeof(ev));
            for (int k = 0; k < (int)(r / (ssize_t)sizeof(ev[0])); k++)
            {
                if (ev[k].type == EV_SW && ev[k].code == SW_LID && ev[k].value == 1)
                {
                    suspend_now();      /* zamknięta pokrywa */
                    continue;
                }
                if (ev[k].type != EV_KEY || ev[k].code > KEY_MAX)
                    continue;
                down[ev[k].code] = ev[k].value != 0;
                if (ev[k].value == 0)
                    continue;

                /* przytrzymanie (powtarzanie) zmienia jasność i głośność dalej */
                switch (ev[k].code)
                {
                case KEY_BRIGHTNESSUP:   backlight_step(1);    continue;
                case KEY_BRIGHTNESSDOWN: backlight_step(0);    continue;
                case KEY_VOLUMEUP:       volume_change(1, 0);  continue;
                case KEY_VOLUMEDOWN:     volume_change(-1, 0); continue;
                }
                if (ev[k].value != 1)
                    continue;
                if (ev[k].code == KEY_MUTE)
                {
                    volume_change(0, 1);
                    continue;
                }
                if (ev[k].code == KEY_SLEEP || ev[k].code == KEY_SUSPEND)
                {
                    suspend_now();
                    continue;
                }

                int ctrl = down[KEY_LEFTCTRL] || down[KEY_RIGHTCTRL];
                int lamiga = down[KEY_LEFTMETA];
                int ramiga = down[KEY_RIGHTMETA] || down[KEY_COMPOSE] || down[KEY_SYSRQ];
                int alt = down[KEY_LEFTALT] || down[KEY_RIGHTALT];

                if (ev[k].code == KEY_POWER)
                    system_stop(RB_POWER_OFF);
                else if ((ctrl && lamiga && ramiga) || (ctrl && alt && down[KEY_DELETE]))
                    system_stop(RB_AUTOBOOT);
            }
        }
    }
}

/*
 * Dźwięk: sterownik HD Audio rejestruje kartę dopiero po sprawdzeniu kodeków, w tle — czekamy na nią
 * do 3 s, gdy sterownik dźwięku jest załadowany. Karty trafiają do dziennika startu.
 */
/*
 * Sieć: stos TCP/IP Linuksa. Proces 1 włącza interfejsy i na każdym uruchamia klienta DHCP (busybox
 * udhcpc w tle, ponawia sam, więc Wi-Fi dostaje adres po połączeniu). DNS: /etc/resolv.conf od udhcpc.
 */
static int net_is_wireless(const char *name)
{
    char path[300];
    struct stat st;
    snprintf(path, sizeof(path), "/sys/class/net/%s/wireless", name);
    return !stat(path, &st);
}

/*
 * Wi-Fi: sieci i hasła wpisuje użytkownik w Prefs/Network, które zapisują je w ENVARC:Sys/Wireless.prefs
 * (i ESP:AetherOS) w formacie wpa_supplicant. Proces 1 nie przechowuje haseł: przy każdej zmianie tego pliku
 * składa z niego konfigurację w /run (tmpfs, tylko root, znika po wyłączeniu) i każe wpa_supplicant ją
 * przeczytać. Adres IP daje DHCP (udhcpc), stos TCP/IP to Linux.
 */
#define WPA_CONF RUNDIR "/wpa_supplicant.conf"
#define ENVARC_SYS SYSMNT "/SYS/Prefs/Env-Archive/Sys"

static void wpa_write_conf(void)
{
    char src[300], buf[4096];
    FILE *in, *out;
    size_t r;
    int fd;

    mkdir(RUNDIR, 0755);
    fd = open(WPA_CONF ".new", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0 || !(out = fdopen(fd, "w")))
        return;
    fputs("ctrl_interface=/run/wpa_supplicant\nupdate_config=0\n\n", out);
    /* ENV: (Prefs/Network "Użyj": only until switched off, in RAM), then ENVARC: ("Zapisz"),
     * then the ESP (images from the AROS time) */
    snprintf(src, sizeof(src), ENVDIR "/Sys/Wireless.prefs");
    in = fopen(src, "r");
    if (!in)
    {
        snprintf(src, sizeof(src), ENVARC_SYS "/Wireless.prefs");
        in = fopen(src, "r");
    }
    if (!in)
    {
        snprintf(src, sizeof(src), ESPMNT "/AetherOS/Wireless.prefs");
        in = fopen(src, "r");
    }
    if (in)
    {
        while ((r = fread(buf, 1, sizeof(buf), in)) > 0)
            fwrite(buf, 1, r, out);
        fclose(in);
    }
    fclose(out);
    rename(WPA_CONF ".new", WPA_CONF);
}

/*
 * Lista sieci dla Prefs/Network (EMU:AetherOS-WiFi). Pytamy wpa_supplicant przez jego gniazdo sterujące
 * (STATUS, SCAN, SCAN_RESULTS) i zapisujemy wynik zwykłym tekstem, bez haseł:
 *   STATUS<tab>stan<tab>ssid          np. COMPLETED, SCANNING, DISCONNECTED
 *   NET<tab>sygnał_dBm<tab>WPA|WEP|OPEN<tab>ssid   (każda nazwa raz, najsilniejszy nadajnik)
 */
#define WIFI_LIST ENVDIR "/AetherOS-WiFi"

static int wpa_cmd(const char *ifname, const char *cmd, char *reply, size_t len)
{
    struct sockaddr_un local = { .sun_family = AF_UNIX }, dest = { .sun_family = AF_UNIX };
    struct pollfd pf;
    int sd, n = -1;

    sd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (sd < 0)
        return -1;
    snprintf(local.sun_path, sizeof(local.sun_path), RUNDIR "/wpa_ctrl_%d", (int)getpid());
    unlink(local.sun_path);
    snprintf(dest.sun_path, sizeof(dest.sun_path), "/run/wpa_supplicant/%s", ifname);
    if (!bind(sd, (struct sockaddr *)&local, sizeof(local)) &&
        !connect(sd, (struct sockaddr *)&dest, sizeof(dest)) &&
        send(sd, cmd, strlen(cmd), 0) >= 0)
    {
        pf.fd = sd;
        pf.events = POLLIN;
        if (poll(&pf, 1, 3000) > 0)
        {
            n = recv(sd, reply, len - 1, 0);
            if (n >= 0)
                reply[n] = 0;
        }
    }
    close(sd);
    unlink(local.sun_path);
    return n;
}

struct wifi_net { int signal; char sec[5]; char ssid[100]; };

static void wifi_update_list(const char *ifname, int scan)
{
    static char reply[16384];
    static struct wifi_net nets[64];
    char state[32] = "UNKNOWN", cur[100] = "";
    int count = 0;
    FILE *f;

    if (wpa_cmd(ifname, "STATUS", reply, sizeof(reply)) > 0)
    {
        for (char *l = strtok(reply, "\n"); l; l = strtok(NULL, "\n"))
        {
            if (!strncmp(l, "wpa_state=", 10))
                snprintf(state, sizeof(state), "%s", l + 10);
            else if (!strncmp(l, "ssid=", 5))
                snprintf(cur, sizeof(cur), "%s", l + 5);
        }
    }
    if (scan)
        wpa_cmd(ifname, "SCAN", reply, sizeof(reply));   /* FAIL-BUSY, gdy już skanuje: bez znaczenia */
    if (wpa_cmd(ifname, "SCAN_RESULTS", reply, sizeof(reply)) > 0)
    {
        /* bssid / frequency / signal level / flags / ssid; pierwszy wiersz to nagłówek */
        char *save = NULL;
        for (char *l = strtok_r(reply, "\n", &save); l; l = strtok_r(NULL, "\n", &save))
        {
            char *col[5];
            int c = 0;
            col[c++] = l;
            for (char *q = l; *q && c < 5; q++)
                if (*q == '\t')
                {
                    *q = 0;
                    col[c++] = q + 1;
                }
            if (c < 5 || !strncmp(col[0], "bssid", 5) || !col[4][0])
                continue;
            int sig = atoi(col[2]);
            const char *sec = (strstr(col[3], "WPA") || strstr(col[3], "RSN") || strstr(col[3], "SAE")) ? "WPA"
                            : strstr(col[3], "WEP") ? "WEP" : "OPEN";
            int k;
            for (k = 0; k < count; k++)
                if (!strcmp(nets[k].ssid, col[4]))
                    break;
            if (k == count)
            {
                if (count == 64)
                    continue;
                count++;
                nets[k].signal = -1000;
            }
            if (sig > nets[k].signal)
            {
                nets[k].signal = sig;
                snprintf(nets[k].sec, sizeof(nets[k].sec), "%s", sec);
                snprintf(nets[k].ssid, sizeof(nets[k].ssid), "%s", col[4]);
            }
        }
    }
    /* najsilniejsze na górze */
    for (int i = 1; i < count; i++)
        for (int j = i; j > 0 && nets[j].signal > nets[j - 1].signal; j--)
        {
            struct wifi_net t = nets[j];
            nets[j] = nets[j - 1];
            nets[j - 1] = t;
        }
    f = fopen(WIFI_LIST ".new", "w");
    if (!f)
        return;
    fprintf(f, "STATUS\t%s\t%s\n", state, cur);
    for (int i = 0; i < count; i++)
        fprintf(f, "NET\t%d\t%s\t%s\n", nets[i].signal, nets[i].sec, nets[i].ssid);
    fclose(f);
    rename(WIFI_LIST ".new", WIFI_LIST);
}

/* jeden proces na wszystkie interfejsy Wi-Fi: uruchamia wpa_supplicant i odświeża go po zmianie ustawień */
static void wifi_supervisor(char ifaces[][IFNAMSIZ], int count)
{
    pid_t wpa;
    int in;

    if (!count || access("/usr/sbin/wpa_supplicant", X_OK))
        return;
    if (fork() != 0)
        return;
    prctl(PR_SET_NAME, "aetheros-wifi");
    wpa_write_conf();

    wpa = fork();
    if (wpa == 0)
    {
        /* dziennik obok dziennika startu (bez -d: hasła i klucze się w nim nie pojawiają) */
        static char logf[340];
        snprintf(logf, sizeof(logf), "%s/aetheros-wifi.log", logdir);
        char *argv[8 + 8 * 8] = { "/usr/sbin/wpa_supplicant", "-t", "-f", logf, NULL };
        int a = 4;
        for (int i = 0; i < count && i < 8; i++)
        {
            if (i)
                argv[a++] = "-N";
            argv[a++] = "-D";
            argv[a++] = "nl80211";
            argv[a++] = "-c";
            argv[a++] = WPA_CONF;
            argv[a++] = "-i";
            argv[a++] = ifaces[i];
        }
        argv[a] = NULL;
        execv(argv[0], argv);
        _exit(127);
    }
    if (wpa < 0)
        _exit(1);
    say("Wi-Fi: wpa_supplicant (%d interfejs(y)), sieci z ENVARC:Sys/Wireless.prefs", count);

    /* Prefs/Network zapisuje zwykły plik: wystarczy obserwować katalogi */
    in = inotify_init1(IN_CLOEXEC);
    if (in >= 0)
    {
        inotify_add_watch(in, ESPMNT "/AetherOS", IN_CLOSE_WRITE | IN_MOVED_TO | IN_DELETE);
        inotify_add_watch(in, ENVARC_SYS, IN_CLOSE_WRITE | IN_MOVED_TO | IN_DELETE);
        mkdir(ENVDIR "/Sys", 0755);
        inotify_add_watch(in, ENVDIR "/Sys", IN_CLOSE_WRITE | IN_MOVED_TO | IN_DELETE);
    }
    /* co 5 s stan i lista sieci; nowe skanowanie co 30 s, a bez połączenia co 10 s */
    for (unsigned tick = 0;; tick++)
    {
        char ev[4096];
        ssize_t got;
        struct pollfd pf = { .fd = in, .events = POLLIN };
        int connected = 0;

        if (poll(&pf, in >= 0 ? 1 : 0, 5000) <= 0)
        {
            FILE *f = fopen(WIFI_LIST, "r");
            if (f)
            {
                char l[64];
                connected = fgets(l, sizeof(l), f) && strstr(l, "\tCOMPLETED\t");
                fclose(f);
            }
            wifi_update_list(ifaces[0], connected ? !(tick % 6) : !(tick % 2));
            continue;
        }
        got = read(in, ev, sizeof(ev));
        if (got <= 0)
            continue;
        for (char *p = ev; p < ev + got;)
        {
            struct inotify_event *ie = (struct inotify_event *)p;
            if (!ie->len && !ie->wd)
                break;
            if (ie->len && !strcasecmp(ie->name, "Wireless.prefs"))
            {
                wpa_write_conf();
                kill(wpa, SIGHUP);
                say("Wi-Fi: nowe ustawienia sieci");
                break;
            }
            p += sizeof(*ie) + ie->len;
        }
    }
}

static void start_dhcp(const char *ifname)
{
    if (access("/bin/busybox", X_OK))
    {
        say("brak /bin/busybox: bez DHCP na %s", ifname);
        return;
    }
    pid_t pid = fork();
    if (pid == 0)
    {
        /* -b: w tle, gdy nie ma odpowiedzi; -t 0 -A 5: próbuj w nieskończoność co 5 s */
        execl("/bin/busybox", "udhcpc", "-i", ifname, "-s", "/etc/aether/udhcpc.script",
              "-b", "-t", "0", "-A", "5", "-S", (char *)NULL);
        _exit(127);
    }
}

/* time: the zone from ENV:Sys/time.prefs (Europe/Warsaw when none), and with ntp=1 the time from the
 * internet once the network has an address (a child process, so the start does not wait) */
static void setup_time(void)
{
    char zone[100] = "Europe/Warsaw", line[200];
    int ntp = 1;
    FILE *f = fopen(ENVDIR "/Sys/time.prefs", "r");
    while (f && fgets(line, sizeof(line), f))
    {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "zone=", 5) && line[5])
            snprintf(zone, sizeof(zone), "%s", line + 5);
        else if (!strncmp(line, "ntp=", 4))
            ntp = atoi(line + 4);
    }
    if (f)
        fclose(f);
    if (aeth_set_zone(zone) < 0)
        say("strefa czasowa %s: brak w LOCALE:zoneinfo", zone);
    else
        say("strefa czasowa: %s", zone);
    if (!ntp || fork() != 0)
        return;
    prctl(PR_SET_NAME, "aetheros-ntp");
    /* up to two minutes for an address (DHCP, Wi-Fi) */
    for (int i = 0; i < 24; i++)
    {
        double off;
        if (access(ENVDIR "/AetherOS-IP", F_OK) == 0 && aeth_ntp(NULL, 1, &off) == 0)
        {
            say("czas z internetu (zegar różnił się o %.1f s)", off);
            _exit(0);
        }
        sleep(5);
    }
    _exit(0);
}

static void setup_network(void)
{
    char wifi_if[8][IFNAMSIZ];
    int nwifi = 0;
    char names[16][IFNAMSIZ];
    int n = 0, sd;
    DIR *d;
    struct dirent *e;

    /* sterowniki kart sieciowych zgłaszają interfejs chwilę po załadowaniu (Wi-Fi: po wczytaniu firmware) */
    for (int i = 0; i < 20; i++)
    {
        int cnt = 0;
        d = opendir("/sys/class/net");
        if (d)
        {
            while ((e = readdir(d)))
                if (e->d_name[0] != '.' && strcmp(e->d_name, "lo"))
                    cnt++;
            closedir(d);
        }
        if (cnt)
            break;
        struct timespec ts = { 0, 100 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }

    d = opendir("/sys/class/net");
    if (!d)
        return;
    while ((e = readdir(d)) && n < 16)
        if (e->d_name[0] != '.' && strlen(e->d_name) < IFNAMSIZ)
            snprintf(names[n++], IFNAMSIZ, "%.15s", e->d_name);
    closedir(d);

    sd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (sd < 0)
        return;
    for (int i = 0; i < n; i++)
    {
        struct ifreq ifr;
        int wifi = net_is_wireless(names[i]);

        memset(&ifr, 0, sizeof(ifr));
        snprintf(ifr.ifr_name, IFNAMSIZ, "%s", names[i]);
        if (!ioctl(sd, SIOCGIFFLAGS, &ifr))
        {
            ifr.ifr_flags |= IFF_UP;
            if (ioctl(sd, SIOCSIFFLAGS, &ifr))
                say("sieć %s: %s", names[i], strerror(errno));
        }
        if (!strcmp(names[i], "lo"))
            continue;
        say("sieć: %s%s", names[i], wifi ? " (Wi-Fi)" : "");
        if (wifi && nwifi < 8)
            snprintf(wifi_if[nwifi++], IFNAMSIZ, "%s", names[i]);
        start_dhcp(names[i]);
    }
    close(sd);
    wifi_supervisor(wifi_if, nwifi);
}

/*
 * Bez alsactl/PipeWire wyjścia karty bywają po starcie wyciszone. Jak „alsactl init”: włączamy przełączniki
 * odtwarzania i ustawiamy głośność wyjść na 80% (AHI zmienia potem tylko „Master”). Mikrofony bez zmian.
 */
static void unmute_sound(void)
{
    void *h = dlopen("libasound.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!h)
        return;
#define SYM(r, name, args) r (*name) args = dlsym(h, #name)
    SYM(int, snd_mixer_open, (void **, int));
    SYM(int, snd_mixer_attach, (void *, const char *));
    SYM(int, snd_mixer_selem_register, (void *, void *, void *));
    SYM(int, snd_mixer_load, (void *));
    SYM(int, snd_mixer_close, (void *));
    SYM(void *, snd_mixer_first_elem, (void *));
    SYM(void *, snd_mixer_elem_next, (void *));
    SYM(const char *, snd_mixer_selem_get_name, (void *));
    SYM(int, snd_mixer_selem_has_playback_switch, (void *));
    SYM(int, snd_mixer_selem_has_playback_volume, (void *));
    SYM(int, snd_mixer_selem_set_playback_switch_all, (void *, int));
    SYM(int, snd_mixer_selem_get_playback_volume_range, (void *, long *, long *));
    SYM(int, snd_mixer_selem_set_playback_volume_all, (void *, long));
#undef SYM
    void *mix = NULL;
    if (!snd_mixer_open || !snd_mixer_attach || !snd_mixer_selem_register || !snd_mixer_load ||
        !snd_mixer_close || !snd_mixer_first_elem || !snd_mixer_elem_next || !snd_mixer_selem_get_name ||
        !snd_mixer_selem_has_playback_switch || !snd_mixer_selem_has_playback_volume ||
        !snd_mixer_selem_set_playback_switch_all || !snd_mixer_selem_get_playback_volume_range ||
        !snd_mixer_selem_set_playback_volume_all || snd_mixer_open(&mix, 0) < 0)
        goto out;
    if (snd_mixer_attach(mix, "default") < 0 || snd_mixer_selem_register(mix, NULL, NULL) < 0 ||
        snd_mixer_load(mix) < 0)
    {
        snd_mixer_close(mix);
        goto out;
    }
    for (void *e = snd_mixer_first_elem(mix); e; e = snd_mixer_elem_next(e))
    {
        const char *name = snd_mixer_selem_get_name(e);
        long lo, hi;
        if (!name || strstr(name, "Mic") || strstr(name, "Capture") || strstr(name, "Beep"))
            continue;
        if (snd_mixer_selem_has_playback_switch(e))
            snd_mixer_selem_set_playback_switch_all(e, 1);
        if (snd_mixer_selem_has_playback_volume(e) &&
            snd_mixer_selem_get_playback_volume_range(e, &lo, &hi) >= 0 && hi > lo)
            snd_mixer_selem_set_playback_volume_all(e, lo + (hi - lo) * 8 / 10);
    }
    snd_mixer_close(mix);
out:
    dlclose(h);
}

static void settle_sound(void)
{
    struct stat st;
    char line[256];
    int n = 0;
    FILE *f;

    if (stat("/sys/module/snd_hda_intel", &st) && stat("/sys/module/snd_sof", &st))
        return;
    for (int i = 0; i < 30 && stat("/dev/snd/controlC0", &st); i++)
    {
        struct timespec ts = { 0, 100 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
    f = fopen("/proc/asound/cards", "r");
    if (f)
    {
        while (fgets(line, sizeof(line), f))
            if (line[0] == ' ' && line[1] >= '0' && line[1] <= '9')
            {
                line[strcspn(line, "\n")] = 0;
                say("dźwięk:%s", line);
                n++;
            }
        fclose(f);
    }
    if (!n)
        say("dźwięk: brak karty");
    else
        unmute_sound();
}

/* Run a program of SYS: with the console as its terminal (Ctrl+C reaches it) */
static pid_t start_on_console(const char *path, char *const argv[])
{
    pid_t pid = fork();
    if (pid != 0)
        return pid;
    setsid();
    int fd = open("/dev/console", O_RDWR);
    if (fd >= 0)
    {
        ioctl(fd, TIOCSCTTY, 1);
        struct termios tio;
        if (tcgetattr(fd, &tio) == 0)
        {
            tio.c_iflag |= IUTF8;             /* line editing by UTF-8 characters */
            tcsetattr(fd, TCSANOW, &tio);
        }
        dup2(fd, 0);
        dup2(fd, 1);
        dup2(fd, 2);
        if (fd > 2)
            close(fd);
    }
    signal(SIGINT, SIG_DFL);
    if (chdir(SYSMNT "/SYS"))
        _exit(1);
    setenv("PATH", SYSMNT "/SYS/C:/bin", 1);
    setenv("HOME", SYSMNT "/SYS", 1);
    setenv("TERM", "linux", 1);
    setenv("LANG", "C.UTF-8", 1);
    execv(path, argv);
    _exit(127);
}

/* ---- the screen (N2): aether-display, then the Initial CLI in a Console window */
static pid_t display = -1;

static pid_t spawn_detached(const char *path, char *const argv[])
{
    pid_t pid = fork();
    if (pid != 0)
        return pid;
    setsid();
    int fd = open("/dev/null", O_RDWR);
    if (fd >= 0)
    {
        dup2(fd, 0);
        if (fd > 2)
            close(fd);
    }
    signal(SIGINT, SIG_DFL);
    if (chdir(SYSMNT "/SYS"))
        _exit(1);
    setenv("PATH", SYSMNT "/SYS/C:/bin", 1);
    setenv("HOME", SYSMNT "/SYS", 1);
    setenv("LANG", "C.UTF-8", 1);
    execv(path, argv);
    _exit(127);
}

static int start_display(void)
{
    static char *dv[] = { "aether-display", NULL };
    char sock[] = RUNDIR "/display";
    if (access(SYSMNT "/SYS/System/aether-display", X_OK) || cmdline_arg("aetheros.text", (char[8]){0}, 8))
        return -1;
    unlink(sock);
    if (cmdline_arg("aetheros.debug", (char[8]){0}, 8))
        setenv("AETHER_DEBUG", "1", 1);
    display = spawn_detached(SYSMNT "/SYS/System/aether-display", dv);
    for (int i = 0; i < 50; i++)
    {
        struct stat st;
        if (stat(sock, &st) == 0)
        {
            say("aether-display gotowy");
            return 0;
        }
        int ws;
        if (waitpid(display, &ws, WNOHANG) == display)
            break;
        struct timespec ts = { 0, 100 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
    say("aether-display nie wystartował, zostaje konsola tekstowa");
    kill(display, SIGKILL);
    display = -1;
    return -1;
}

/* aether-wayland: Linux programs in AetherOS windows; every program started from here knows where
 * it is (WAYLAND_DISPLAY, XDG_RUNTIME_DIR) */
static pid_t wayland = -1;

static void start_wayland(void)
{
    static char *wv[] = { "aether-wayland", NULL };
    if (access(SYSMNT "/SYS/System/aether-wayland", X_OK))
        return;
    mkdir(RUNDIR "/xdg", 0700);
    setenv("XDG_RUNTIME_DIR", RUNDIR "/xdg", 1);
    setenv("WAYLAND_DISPLAY", "wayland-0", 1);
    setenv("DISPLAY", ":0", 1);              /* Xwayland's: /tmp is new at each start, :0 is free */
    wayland = spawn_detached(SYSMNT "/SYS/System/aether-wayland", wv);
}

/* the Workbench, started by LoadWB (its parent ends, so it is ours to reap) */
static int workbench_pid(void)
{
    FILE *f = fopen(RUNDIR "/workbench.pid", "r");
    int pid = 0;
    if (f)
    {
        if (fscanf(f, "%d", &pid) != 1)
            pid = 0;
        fclose(f);
    }
    return pid > 1 && kill(pid, 0) == 0 ? pid : 0;
}

/* the Initial CLI: a Console window with the Shell; first the Startup-Sequence, then interactive */
static pid_t start_window_shell(int startup_sequence)
{
    static char *first[] = { "Console", "WINDOW=CON:0/24/720/360/AetherOS Shell", "C:Shell", "FROM", "S:Startup-Sequence", NULL };
    static char *next[] = { "Console", "WINDOW=CON:0/24/720/360/AetherOS Shell", "C:Shell", NULL };
    if (access(SYSMNT "/SYS/System/Console", X_OK))
        return -1;
    return spawn_detached(SYSMNT "/SYS/System/Console", startup_sequence ? first : next);
}

/* S:Startup-Sequence in the AetherOS Shell */
static pid_t start_startup(void)
{
    static char *sh[] = { "Shell", "S:Startup-Sequence", NULL };
    static char *as[] = { "Assign", NULL };
    if (!access(SYSMNT "/SYS/C/Shell", X_OK))
        return start_on_console(SYSMNT "/SYS/C/Shell", sh);
    if (!access(SYSMNT "/SYS/C/Assign", X_OK))
        return start_on_console(SYSMNT "/SYS/C/Assign", as);
    say("brak C:Shell i C:Assign na SYS:");
    return -1;
}

/* After the Startup-Sequence: a Shell on the console, started again when it ends (until N2 brings windows) */
static pid_t start_console_shell(void)
{
    static char *sh[] = { "Shell", NULL };
    if (access(SYSMNT "/SYS/C/Shell", X_OK))
        return -1;
    return start_on_console(SYSMNT "/SYS/C/Shell", sh);
}

/*
 * The initramfs is the kernel's rootfs, which pivot_root cannot move away from — and bubblewrap
 * (C:RunLinux) needs pivot_root. So the first thing process 1 does is the usual switch_root: the
 * system goes onto a tmpfs (the initramfs copy is freed by busybox) and init starts again from there.
 */
static void move_to_tmpfs(void)
{
    if (getenv("AETHER_TMPFS_ROOT"))
        return;
    if (mkdir("/.root", 0755) && errno != EEXIST)
        return;
    if (mount("tmpfs", "/.root", "tmpfs", 0, "mode=0755"))
        return;
    char *argv[64];
    int n = 0;
    argv[n++] = "/bin/busybox";
    argv[n++] = "cp";
    argv[n++] = "-a";
    DIR *d = opendir("/");
    struct dirent *e;
    static char names[60][64];
    while (d && (e = readdir(d)) && n < 60)
    {
        const char *x = e->d_name;
        if (!strcmp(x, ".") || !strcmp(x, "..") || !strcmp(x, ".root") || !strcmp(x, "dev") || !strcmp(x, "proc") ||
            !strcmp(x, "sys") || !strcmp(x, "run") || !strcmp(x, "tmp"))
            continue;
        snprintf(names[n], sizeof(names[n]), "/%s", x);
        argv[n] = names[n];
        n++;
    }
    if (d)
        closedir(d);
    argv[n++] = "/.root/";
    argv[n] = NULL;
    pid_t pid = fork();
    if (pid == 0)
    {
        execv(argv[0], argv);
        _exit(127);
    }
    int st = 1;
    if (pid < 0 || waitpid(pid, &st, 0) < 0 || st)
    {
        umount2("/.root", MNT_DETACH);
        return;
    }
    static const char *dirs[] = { "dev", "proc", "sys", "run", "tmp" };
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++)
    {
        char p[32];
        snprintf(p, sizeof(p), "/.root/%s", dirs[i]);
        mkdir(p, strcmp(dirs[i], "tmp") ? 0755 : 01777);
    }
    setenv("AETHER_TMPFS_ROOT", "1", 1);
    execl("/bin/busybox", "switch_root", "/.root", "/init", (char *)NULL);
    umount2("/.root", MNT_DETACH);     /* it did not go: carry on from the initramfs */
}

int main(int argc, char **argv)
{
    struct sigaction sa;
    pid_t startup;

    (void)argc;
    (void)argv;
    if (getpid() != 1)
    {
        fprintf(stderr, "aether-init: to jest proces 1 AetherOS, nie uruchamia się go ręcznie\n");
        return 1;
    }
    move_to_tmpfs();

    mnt("proc", "/proc", "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL);
    mnt("sysfs", "/sys", "sysfs", MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL);
    mnt("devtmpfs", "/dev", "devtmpfs", MS_NOSUID, "mode=0755");
    mnt("devpts", "/dev/pts", "devpts", MS_NOSUID | MS_NOEXEC, "gid=5,mode=620");
    mnt("tmpfs", "/run", "tmpfs", MS_NOSUID | MS_NODEV, "mode=0755");
    mnt("tmpfs", "/tmp", "tmpfs", MS_NOSUID | MS_NODEV, "mode=1777");

    /* konsola jądra jako stdin/stdout/stderr, gdy jądro ich nie dało */
    if (fcntl(2, F_GETFD) < 0)
    {
        int fd = open("/dev/console", O_RDWR);
        if (fd >= 0) { dup2(fd, 0); dup2(fd, 1); dup2(fd, 2); if (fd > 2) close(fd); }
    }

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = SIG_DFL;
    sigaction(SIGCHLD, &sa, NULL);

    load_modules();
    start_udev();
    mount_esp();
    if (!cmdline_arg("aetheros.nolog", (char[8]){0}, 8))
        start_log();
    write_sysctl("/proc/sys/vm/dirty_expire_centisecs", "500");
    mount_volumes();
    amiga_devices();
    mount_linux_base();
    /* ENVARC: -> ENV:, as the Amiga Startup-Sequence does first; the screen reads its settings there */
    {
        char *cp[] = { SYSMNT "/SYS/C/Copy", "ENVARC:", "ENV:", "ALL", "QUIET", NULL };
        if (!access(cp[0], X_OK))
            run_wait(cp);
        /* the Wi-Fi passwords stay readable only by root, in RAM: too */
        chmod(ENVDIR "/Sys/Wireless.prefs", 0600);
    }
    /* LIBS: holds the shared libraries of SYS:System programs (display, fonts, input) */
    setenv("LD_LIBRARY_PATH", SYSMNT "/SYS/Libs", 1);
    setenv("LANG", "C.UTF-8", 1);
    settle_input();
    system_keys_watcher();
    settle_sound();
    setup_network();
    setup_time();

    say("start S:Startup-Sequence");
    pid_t console = -1;
    int windowed = start_display() == 0;
    if (windowed)
        start_wayland();
    if (windowed)
    {
        startup = -1;
        console = start_window_shell(1);
        if (console < 0)
            windowed = 0;
    }
    if (!windowed)
        startup = start_startup();

    /* proces 1 sprząta zakończone procesy; koniec startu nie wyłącza komputera — robi to klawisz zasilania */
    for (;;)
    {
        int st;
        pid_t pid = waitpid(-1, &st, 0);
        if (pid < 0 && errno == ECHILD)
        {
            pause();
            continue;
        }
            if (pid == wayland && wayland > 0)
        {
            say("aether-wayland zakończony, start ponownie");
            sleep(1);
            start_wayland();
        }
        else if (pid == display && display > 0)
        {
            say("aether-display zakończony (%d), start ponownie", WIFEXITED(st) ? WEXITSTATUS(st) : -1);
            sleep(1);
            if (start_display() == 0)
            {
                if (console > 0)
                    kill(console, SIGTERM);
            }
            else
                display = -1;
        }
        else if (pid == startup)
        {
            say("Startup-Sequence zakończona (%d)", WIFEXITED(st) ? WEXITSTATUS(st) : -1);
            startup = -1;
            console = start_console_shell();
        }
        else if (pid == console)
        {
            /* EndCLI: with the Workbench on screen that is all (Shells come from its menu);
             * without it a new Shell, never a dead screen */
            console = -1;
            if (display > 0 && workbench_pid())
                continue;
            sleep(1);
            console = display > 0 ? start_window_shell(0) : start_console_shell();
        }
        else if (display > 0 && console < 0 && !workbench_pid())
        {
            /* the Workbench ended (Quit) and no Shell is open: a Shell window */
            say("Workbench zakończony, okno Shella");
            console = start_window_shell(0);
        }
    }
}
