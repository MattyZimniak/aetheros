/*
 * AetherOS C:RunLinux — runs a Linux program (AppImage, a program of the Linux base, a binary on a
 * volume) in the Linux base (SYS:Linux, mounted by aether-init), isolated by bubblewrap: the
 * base is the program's / (read only), the Amiga volumes are at /aether, the home is
 * Work:Home/Linux, the windows come up through aether-wayland (Wayland, X11).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 *   RunLinux PROGRAM [ARGUMENTS...]
 *   RunLinux --root PROGRAM ...          as root in the base (LinuxBase uses it to build a base)
 *   RunLinux --keep PROGRAM ...          wait for the program (default: it runs on its own)
 *
 * AppImages run without FUSE: APPIMAGE_EXTRACT_AND_RUN unpacks them into T: first.
 */
#define _GNU_SOURCE
#include <aether/dos.h>
#include <aether/filetype.h>
#include <aether/linuxbase.h>

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static char BASE[4096];

static char *args[256];
static int nargs;

static void add(const char *a)
{
    if (nargs < 255)
        args[nargs++] = (char *)a;
}

static void env_from(const char *file)
{
    char line[512];
    FILE *f = fopen(file, "r");
    while (f && fgets(line, sizeof(line), f))
    {
        line[strcspn(line, "\r\n")] = 0;
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = 0;
        add("--setenv");
        add(strdup(line));
        add(strdup(eq + 1));
    }
    if (f)
        fclose(f);
}

static int is_appimage(const char *path)
{
    unsigned char h[11];
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    ssize_t n = read(fd, h, sizeof(h));
    close(fd);
    /* ELF, and "AI" with the type (1 or 2) at offset 8 */
    return n == 11 && !memcmp(h, "\x7f" "ELF", 4) && h[8] == 'A' && h[9] == 'I' && (h[10] == 1 || h[10] == 2);
}

int main(int argc, char **argv)
{
    int root = 0, keep = 0, i = 1;
    /* SYS:System/Xwayland is a link to RunLinux: aether-wayland's Xwayland comes from the base,
       with the descriptors it was given (WAYLAND_SOCKET, -wm, -displayfd) */
    const char *me = strrchr(argv[0], '/');
    me = me ? me + 1 : argv[0];
    if (!strcmp(me, "Xwayland"))
    {
        static char *xargv[64];
        int n = 0;
        xargv[n++] = argv[0];
        xargv[n++] = "--keep";
        xargv[n++] = "/usr/bin/Xwayland";
        for (int k = 1; k < argc && n < 63; k++)
            xargv[n++] = argv[k];
        xargv[n] = NULL;
        argv = xargv;
        argc = n;
    }
    for (; i < argc && argv[i][0] == '-' && argv[i][1] == '-'; i++)
    {
        if (!strcmp(argv[i], "--root")) root = 1;
        else if (!strcmp(argv[i], "--keep")) keep = 1;
        else break;
    }
    if (i >= argc)
    {
        fprintf(stderr, "Użycie: RunLinux [--root] [--keep] PROGRAM [ARGUMENTY...]\n");
        return RETURN_ERROR;
    }
    struct stat st;
    char probe[AETHER_PATH_MAX + 8];
    snprintf(BASE, sizeof(BASE), "%s", aeth_lb_mountpoint());
    snprintf(probe, sizeof(probe), "%s/usr", BASE);
    if (stat(probe, &st) < 0)
    {
        fprintf(stderr, "RunLinux: brak bazy Linuksa (SYS:Linux, zob. SYS:Utilities/LinuxBase)\n");
        return RETURN_FAIL;
    }
    /* the program: an Amiga path, a Linux path or a name on the base's PATH */
    char prog[AETHER_PATH_MAX];
    const char *p = argv[i];
    if (strchr(p, ':') && aeth_resolve(p, ARF_EXISTING, prog, sizeof(prog)) == 0)
        p = prog;
    int appimage = p[0] == '/' && is_appimage(p);
    if (appimage && access(p, X_OK))
    {
        /* an AppImage only needs its execute bit to run */
        if (stat(p, &st) == 0)
            chmod(p, st.st_mode | S_IXUSR);
    }

    char bwrap[AETHER_PATH_MAX];
    if (aeth_resolve("SYS:System/bwrap", ARF_EXISTING, bwrap, sizeof(bwrap)) < 0)
        snprintf(bwrap, sizeof(bwrap), "/usr/bin/bwrap");

    /* the home of Linux programs: Work:Home/Linux */
    char home[AETHER_PATH_MAX];
    if (aeth_resolve("Work:", ARF_EXISTING, home, sizeof(home)) == 0)
    {
        strncat(home, "/Home", sizeof(home) - strlen(home) - 1);
        mkdir(home, 0755);
        strncat(home, "/Linux", sizeof(home) - strlen(home) - 1);
        mkdir(home, 0755);
    }
    else
        snprintf(home, sizeof(home), "/tmp/home");
    mkdir(home, 0755);

    char run[AETHER_PATH_MAX];
    snprintf(run, sizeof(run), "%s", aeth_rundir());

    add(bwrap);
    add("--ro-bind"); add(BASE); add("/");
    add("--dev-bind"); add("/dev"); add("/dev");
    add("--proc"); add("/proc");
    add("--ro-bind"); add("/sys"); add("/sys");
    add("--tmpfs"); add("/run");                             /* the base is read only */
    add("--bind"); add("/tmp"); add("/tmp");
    add("--bind"); add("/aether"); add("/aether");          /* SYS:, Work:, RAM: */
    add("--bind"); add(run); add("/run/aether");             /* resolv.conf, localtime, wayland */
    add("--bind"); add(home); add("/home/amiga");
    /* DNS: the base's /etc/resolv.conf points here */
    if (access("/etc/resolv.conf", R_OK) == 0)
    {
        add("--ro-bind"); add("/etc/resolv.conf"); add("/run/aether/resolv.conf");
    }
    if (!root)
    {
        add("--unshare-user");
        add("--uid"); add("1000");
        add("--gid"); add("1000");
        add("--setenv"); add("HOME"); add("/home/amiga");
        add("--setenv"); add("USER"); add("amiga");
    }
    else
    {
        add("--setenv"); add("HOME"); add("/root");
    }
    add("--setenv"); add("PATH"); add("/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin");
    add("--setenv"); add("LANG"); add("pl_PL.UTF-8");
    add("--setenv"); add("XDG_SESSION_TYPE"); add("wayland");
    add("--setenv"); add("GDK_BACKEND"); add("wayland,x11");
    add("--setenv"); add("QT_QPA_PLATFORM"); add("wayland;xcb");
    add("--setenv"); add("MOZ_ENABLE_WAYLAND"); add("1");
    add("--setenv"); add("SDL_VIDEODRIVER"); add("wayland,x11");
    add("--setenv"); add("XDG_CURRENT_DESKTOP"); add("AetherOS");
    /* GTK 3/4 and libadwaita without their own title bar: the window frame is AetherOS's
       (GTK-NoCSD in the base; it switches itself off in AppImages that bring their own GTK) */
    snprintf(probe, sizeof(probe), "%s/usr/lib/x86_64-linux-gnu/libgtk-nocsd.so.0", BASE);
    if (!getenv("AETHER_CSD") && access(probe, R_OK) == 0)
    {
        add("--setenv"); add("LD_PRELOAD"); add("/usr/lib/x86_64-linux-gnu/libgtk-nocsd.so.0");
    }
    add("--setenv"); add("XDG_DATA_DIRS"); add("/usr/local/share:/usr/share");
    /* where aether-wayland is: WAYLAND_DISPLAY, XDG_RUNTIME_DIR, DISPLAY */
    char info[AETHER_PATH_MAX + 16];
    snprintf(info, sizeof(info), "%s/wayland", run);
    env_from(info);
    if (appimage)
    {
        /* without FUSE: unpacked into T: (RAM:T) */
        add("--setenv"); add("APPIMAGE_EXTRACT_AND_RUN"); add("1");
        add("--setenv"); add("APPIMAGE"); add(p);
        add("--setenv"); add("TMPDIR"); add("/tmp");
    }
    char cwd[AETHER_PATH_MAX];
    if (getcwd(cwd, sizeof(cwd)) && !strncmp(cwd, "/aether/", 8))
    {
        add("--chdir"); add(strdup(cwd));
    }
    else
    {
        add("--chdir"); add("/home/amiga");
    }
    add("--");
    add(p);
    for (int k = i + 1; k < argc; k++)
        add(argv[k]);
    args[nargs] = NULL;

    signal(SIGCHLD, SIG_DFL);
    if (keep)
    {
        execv(bwrap, args);
        fprintf(stderr, "RunLinux: %s: %s\n", bwrap, strerror(errno));
        return RETURN_FAIL;
    }
    /* on its own: the Shell gets its prompt back, as with Run */
    pid_t pid = fork();
    if (pid == 0)
    {
        setsid();
        execv(bwrap, args);
        _exit(127);
    }
    return pid > 0 ? RETURN_OK : RETURN_FAIL;
}
