/*
 * AetherOS — Prefs test: Input changes the keyboard layout to English (US) with "Użyj"; the
 * display reloads it (AltGr+Z gives no ż then); back to Polish with "Zapisz" (ENVARC: too).
 * Font and Network open and close with "Anuluj".
 * SPDX-License-Identifier: GPL-3.0-or-later
 *   prefs_test PREFSDIR OUT_PREFIX     (aether-display mem:960x600 running, AETHER_RUN set)
 */
#define _GNU_SOURCE
#include <aether/dos.h>
#include <aether/gadtools.h>
#include "../lib/display_proto.h"

#include <linux/input-event-codes.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

int aeth_display_test(const struct dmsg *m);
static void send(struct dmsg m) { aeth_display_test(&m); usleep(20000); }
static void mouse(int x, int y, int b) { send((struct dmsg){ .type = DM_INJECT_MOUSE, .a = x, .b = y, .c = b }); }
static void click(int x, int y) { mouse(x, y, 0); mouse(x, y, 1); mouse(x, y, 0); }
static void key(int code, int down) { send((struct dmsg){ .type = DM_INJECT_KEY, .a = code, .b = down }); }
static void shot(const char *prefix, const char *name)
{
    struct dmsg m = { .type = DM_SCREENSHOT };
    snprintf(m.text, sizeof(m.text), "%s-%s.ppm", prefix, name);
    send(m);
    usleep(200000);
}

static int fails;
static void expect(const char *what, int ok)
{
    printf("%s: %s\n", what, ok ? "ok" : "BŁĄD");
    if (!ok) fails++;
}

static pid_t run(const char *dir, const char *name)
{
    char path[600];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    pid_t p = fork();
    if (p == 0)
    {
        execl(path, name, (char *)NULL);
        _exit(127);
    }
    usleep(700000);
    return p;
}

static int ended(pid_t p)
{
    int st;
    for (int i = 0; i < 40; i++)
    {
        if (waitpid(p, &st, WNOHANG) == p)
            return WIFEXITED(st) && WEXITSTATUS(st) == 0;
        usleep(50000);
    }
    kill(p, SIGKILL);
    return 0;
}

static int file_has(const char *apath, const char *text)
{
    char host[AETHER_PATH_MAX], buf[4096] = { 0 };
    if (aeth_resolve(apath, ARF_EXISTING, host, sizeof(host)) < 0)
        return 0;
    FILE *f = fopen(host, "r");
    if (!f)
        return 0;
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    buf[n] = 0;
    fclose(f);
    return strstr(buf, text) != NULL;
}

/* AltGr+Z into a window of ours: what text comes */
static void altgr_z(struct AWindow *w, char *out)
{
    out[0] = 0;
    click(w ? 400 : 0, 560);
    key(KEY_RIGHTALT, 1); key(KEY_Z, 1); key(KEY_Z, 0); key(KEY_RIGHTALT, 0);
    for (int i = 0; i < 20; i++)
    {
        struct AIntuiMessage *m = aeth_get_imsg();
        if (!m) { usleep(20000); continue; }
        if (m->Class == IDCMP_VANILLAKEY)
            snprintf(out, 8, "%s", m->Text);
    }
}

int main(int argc, char **argv)
{
    if (argc < 3 || aeth_intuition_open() < 0)
        return 1;
    int sw, sh;
    aeth_screen_size(&sw, &sh);
    struct AFont *f = aeth_screen_font();
    int top = f->height + 6, std = f->height + 6;
    /* a window at the bottom to receive keys */
    struct AWindow *kw = aeth_open_window(300, 540, 300, 30, "Klawisze", WFLG_DRAGBAR, IDCMP_VANILLAKEY | IDCMP_MOUSEBUTTONS);
    char t[8];
    altgr_z(kw, t);
    expect("przed zmianą: AltGr+Z = ż", !strcmp(t, "ż"));

    /* Input: 560x420 in the middle; the layout cycle at 170,26 inside */
    pid_t p = run(argv[1], "Input");
    int ox = (sw - 560) / 2 + 4, oy = (sh - 420) / 2 + top;
    shot(argv[2], "1-input");
    click(ox + 170 + 30, oy + 26 + std / 2);
    click(ox + 170 + 30, oy + 26 + std / 2);
    /* "Użyj": the middle button at the bottom */
    click(ox + 280, oy + 420 - std - 8 + std / 2);
    expect("Input: Użyj zamyka okno", ended(p));
    expect("ENV:Sys/keyboard.prefs: layout=us", file_has("ENV:Sys/keyboard.prefs", "layout=us"));
    usleep(300000);
    altgr_z(kw, t);
    expect("po zmianie na us: AltGr+Z = z", !strcmp(t, "z"));

    /* back to Polish, saved */
    p = run(argv[1], "Input");
    for (int i = 0; i < 10; i++)          /* us -> ... -> pl: 12 layouts, 10 more steps */
        click(ox + 170 + 30, oy + 26 + std / 2);
    click(ox + 10 + 50, oy + 420 - std - 8 + std / 2);
    expect("Input: Zapisz", ended(p));
    expect("ENVARC:Sys/keyboard.prefs: layout=pl", file_has("ENVARC:Sys/keyboard.prefs", "layout=pl"));
    usleep(300000);
    altgr_z(kw, t);
    expect("znowu pl: AltGr+Z = ż", !strcmp(t, "ż"));

    const char *others[] = { "Font", "Network" };
    for (int k = 0; k < 2; k++)
    {
        char path[600];
        snprintf(path, sizeof(path), "%s/%s", argv[1], others[k]);
        if (access(path, X_OK))
            continue;
        p = run(argv[1], others[k]);
        char nm[64];
        snprintf(nm, sizeof(nm), "%d-%s", k + 2, others[k]);
        shot(argv[2], nm);
        /* Anuluj: the right button; the window size from the program's own numbers */
        int w = k == 0 ? 560 : 600, h = k == 0 ? 400 : 460;
        int x0 = (sw - w) / 2 + 4, y0 = (sh - h) / 2 + top;
        click(x0 + w - 60, y0 + h - std - 8 + std / 2);
        char what[80];
        snprintf(what, sizeof(what), "%s: Anuluj", others[k]);
        expect(what, ended(p));
    }
    /* Network: a list of networks as aether-init writes it; pick one, a password, Zapisz */
    {
        char host[AETHER_PATH_MAX];
        if (aeth_resolve("ENV:", ARF_EXISTING, host, sizeof(host)) == 0)
        {
            strncat(host, "/AetherOS-WiFi", sizeof(host) - strlen(host) - 1);
            FILE *wf = fopen(host, "w");
            fprintf(wf, "STATUS\tDISCONNECTED\t\nNET\t-48\tWPA\tDom Kowalskich\nNET\t-70\tOPEN\tKawiarnia\n");
            fclose(wf);
        }
        p = run(argv[1], "Network");
        int w = 600, h = 460, x0 = (sw - w) / 2 + 4, y0 = (sh - h) / 2 + top;
        int rowh = f->height + 2;
        /* the first network in the list */
        click(x0 + 60, y0 + std + 38 + 2 + rowh / 2);
        /* the password field is active now: type a test password, then Zapisz */
        const char *pw = "testowe-haslo-1";
        for (const char *c = pw; *c; c++)
        {
            struct dmsg m = { .type = DM_INJECT_KEY, .a = KEY_A, .b = 1 };
            m.text[0] = *c;
            send(m);
            m.b = 0;
            m.text[0] = 0;
            send(m);
        }
        shot(argv[2], "4-network-haslo");
        click(x0 + 60, y0 + h - std - 8 + std / 2);
        expect("Network: Zapisz", ended(p));
        char wp[AETHER_PATH_MAX];
        struct stat st;
        int ok = aeth_resolve("ENVARC:Sys/Wireless.prefs", ARF_EXISTING, wp, sizeof(wp)) == 0 && stat(wp, &st) == 0 &&
                 (st.st_mode & 0777) == 0600;
        expect("Wireless.prefs tylko dla właściciela (0600)", ok);
        /* "Dom Kowalskich" in hex */
        expect("Wireless.prefs: sieć i hasło", file_has("ENVARC:Sys/Wireless.prefs", "ssid=446f6d204b6f77616c736b696368") &&
                                               file_has("ENVARC:Sys/Wireless.prefs", "psk=\"testowe-haslo-1\""));
        expect("ENV:Sys/Wireless.prefs też", file_has("ENV:Sys/Wireless.prefs", "key_mgmt=WPA-PSK"));
    }
    aeth_close_window(kw);
    return fails ? 3 : 0;
}
