/*
 * AetherOS SYS:Prefs/Network — Wi-Fi: the networks around (ENV:AetherOS-WiFi, written by aether-init
 * from wpa_supplicant), the connection, the IP address; the name and password of a network.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The networks are kept as wpa_supplicant blocks in Sys/Wireless.prefs, readable only by root
 * (0600). "Zapisz" keeps them in ENVARC: (on the disk), "Użyj" only in ENV: (in RAM: gone when the
 * computer is switched off). aether-init sees the file change and wpa_supplicant connects.
 * The password is typed here by the user; it is never shown, logged, or put on a command line.
 */
#include "prefsui.h"
#include <aether/dos.h>

#include <ctype.h>
#include <strings.h>

#define MAXNET 64

struct saved { char ssid[100]; char psk[128]; int sec; };   /* sec: 0 WPA-PSK, 1 SAE, 2 open */

static struct saved saved[MAXNET];
static int nsaved;
static char *list_labels[MAXNET];
static char list_ssid[MAXNET][100];
static int nlist;
static struct AGadget *g_list, *g_ssid, *g_pass, *g_sec, *g_show, *g_status, *g_ip, *g_forget, *g_saved;
static char *saved_labels[MAXNET];

static const char *sec_names[] = { "WPA/WPA2 (hasło)", "WPA3 (SAE)", "Otwarta" };

enum { G_LIST = 1, G_SSID, G_PASS, G_SEC, G_SHOW, G_STATUS, G_IP, G_FORGET, G_SAVED };

/* ------------------------------------------------------------------ Wireless.prefs */

static void unquote(const char *v, char *out, size_t size)
{
    if (*v == '"')
    {
        v++;
        snprintf(out, size, "%s", v);
        char *q = strrchr(out, '"');
        if (q)
            *q = 0;
        return;
    }
    /* hex (ssid=4d6f6a61) */
    size_t o = 0;
    for (; isxdigit((unsigned char)v[0]) && isxdigit((unsigned char)v[1]) && o + 1 < size; v += 2)
    {
        char b[3] = { v[0], v[1], 0 };
        out[o++] = (char)strtol(b, NULL, 16);
    }
    out[o] = 0;
}

static void load_saved(void)
{
    char host[AETHER_PATH_MAX], line[512];
    nsaved = 0;
    FILE *f = NULL;
    if (aeth_resolve("ENV:Sys/Wireless.prefs", ARF_EXISTING, host, sizeof(host)) == 0)
        f = fopen(host, "r");
    if (!f && aeth_resolve("ENVARC:Sys/Wireless.prefs", ARF_EXISTING, host, sizeof(host)) == 0)
        f = fopen(host, "r");
    struct saved cur = { 0 };
    int in = 0;
    while (f && fgets(line, sizeof(line), f))
    {
        char *s = line;
        while (isspace((unsigned char)*s))
            s++;
        s[strcspn(s, "\r\n")] = 0;
        if (!strncmp(s, "network={", 9))
        {
            memset(&cur, 0, sizeof(cur));
            in = 1;
        }
        else if (in && *s == '}')
        {
            if (cur.ssid[0] && nsaved < MAXNET)
                saved[nsaved++] = cur;
            in = 0;
        }
        else if (in && !strncmp(s, "ssid=", 5))
            unquote(s + 5, cur.ssid, sizeof(cur.ssid));
        else if (in && !strncmp(s, "psk=", 4))
            unquote(s + 4, cur.psk, sizeof(cur.psk));
        else if (in && !strncmp(s, "sae_password=", 13))
        {
            unquote(s + 13, cur.psk, sizeof(cur.psk));
            cur.sec = 1;
        }
        else if (in && !strcmp(s, "key_mgmt=NONE"))
            cur.sec = 2;
    }
    if (f)
        fclose(f);
    memset(line, 0, sizeof(line));
}

static int save_saved(int archive)
{
    /* the SSID as hex: any name works without quoting rules */
    size_t cap = 512 + (size_t)nsaved * 512, len = 0;
    char *t = calloc(1, cap);
    len += (size_t)snprintf(t + len, cap - len, "# AetherOS: sieci Wi-Fi (Prefs/Network). Hasła: tylko root.\n");
    for (int i = 0; i < nsaved; i++)
    {
        char hex[220] = { 0 };
        for (size_t k = 0; saved[i].ssid[k] && k < 100; k++)
            snprintf(hex + 2 * k, 3, "%02x", (unsigned char)saved[i].ssid[k]);
        len += (size_t)snprintf(t + len, cap - len, "\nnetwork={\n\tssid=%s\n\tscan_ssid=1\n\tpriority=%d\n", hex, nsaved - i);
        if (saved[i].sec == 0)
            len += (size_t)snprintf(t + len, cap - len, "\tkey_mgmt=WPA-PSK\n\tpsk=\"%s\"\n", saved[i].psk);
        else if (saved[i].sec == 1)
            len += (size_t)snprintf(t + len, cap - len, "\tkey_mgmt=SAE\n\tieee80211w=2\n\tsae_password=\"%s\"\n", saved[i].psk);
        else
            len += (size_t)snprintf(t + len, cap - len, "\tkey_mgmt=NONE\n");
        len += (size_t)snprintf(t + len, cap - len, "}\n");
    }
    int rc = aeth_prefs_write_raw("Wireless.prefs", t, archive, 1);
    if (rc == 0 && !archive)
    {
        /* "Użyj": what is saved stays as it was; ENV: holds the new list */
    }
    memset(t, 0, cap);
    free(t);
    return rc;
}

/* ------------------------------------------------------------------ the networks around */

static void read_list(struct prefsui *ui)
{
    char host[AETHER_PATH_MAX], line[256];
    char state[40] = "", cur[100] = "";
    static char status[200], ip[64];
    for (int i = 0; i < nlist; i++)
        free(list_labels[i]);
    nlist = 0;
    FILE *f = NULL;
    if (aeth_resolve("ENV:AetherOS-WiFi", ARF_EXISTING, host, sizeof(host)) == 0)
        f = fopen(host, "r");
    while (f && fgets(line, sizeof(line), f))
    {
        line[strcspn(line, "\r\n")] = 0;
        char *a = strtok(line, "\t"), *b = strtok(NULL, "\t"), *c = strtok(NULL, "\t"), *d = strtok(NULL, "\t");
        if (a && !strcmp(a, "STATUS"))
        {
            snprintf(state, sizeof(state), "%s", b ? b : "");
            snprintf(cur, sizeof(cur), "%s", c ? c : "");
        }
        else if (a && !strcmp(a, "NET") && d && nlist < MAXNET)
        {
            int dbm = atoi(b);
            int bars = dbm >= -55 ? 4 : dbm >= -67 ? 3 : dbm >= -75 ? 2 : 1;
            char lab[200];
            snprintf(lab, sizeof(lab), "%s  %s%s%s", bars == 4 ? "▂▄▆█" : bars == 3 ? "▂▄▆ " : bars == 2 ? "▂▄  " : "▂   ",
                     d, strcmp(c, "OPEN") ? "  (" : "", strcmp(c, "OPEN") ? c : "");
            if (strcmp(c, "OPEN"))
                strncat(lab, ")", sizeof(lab) - strlen(lab) - 1);
            list_labels[nlist] = strdup(lab);
            snprintf(list_ssid[nlist], sizeof(list_ssid[0]), "%s", d);
            nlist++;
        }
    }
    if (f)
        fclose(f);
    if (!state[0])
        snprintf(status, sizeof(status), "Brak karty Wi-Fi albo sieć nie działa");
    else if (!strcmp(state, "COMPLETED"))
        snprintf(status, sizeof(status), "Połączono: %s", cur);
    else if (!strcmp(state, "SCANNING"))
        snprintf(status, sizeof(status), "Szukam sieci…");
    else if (!strcmp(state, "DISCONNECTED") || !strcmp(state, "INACTIVE"))
        snprintf(status, sizeof(status), "Nie połączono");
    else
        snprintf(status, sizeof(status), "Łączenie (%s)…", state);
    ip[0] = 0;
    if (aeth_resolve("ENV:AetherOS-IP", ARF_EXISTING, host, sizeof(host)) == 0 && (f = fopen(host, "r")))
    {
        if (fgets(ip, sizeof(ip), f))
            ip[strcspn(ip, "\r\n")] = 0;
        fclose(f);
    }
    ag_set_labels(g_list, (const char **)list_labels, nlist);
    ag_set_text(ui->gl, g_status, status);
    ag_set_text(ui->gl, g_ip, ip[0] ? ip : "—");
    ag_draw(ui->gl, g_list);
}

static void show_saved(struct prefsui *ui)
{
    for (int i = 0; i < nsaved; i++)
        saved_labels[i] = saved[i].ssid;
    ag_set_labels(g_saved, (const char **)saved_labels, nsaved);
    ag_draw(ui->gl, g_saved);
}

/* ------------------------------------------------------------------ the window */

static void to_gadgets(struct prefsui *ui, struct aeth_prefs *p)
{
    load_saved();
    show_saved(ui);
    read_list(ui);
}

static void from_gadgets(struct prefsui *ui, struct aeth_prefs *p)
{
}

static int store(struct prefsui *ui, struct aeth_prefs *p, int archive)
{
    const char *ssid = ag_text(g_ssid), *pass = ag_text(g_pass);
    if (ssid[0])
    {
        int sec = (int)g_sec->value;
        size_t pl = strlen(pass);
        if (sec != 2 && (pl < 8 || pl > 63))
        {
            ag_easy_request("Network", "Hasło sieci WPA ma od 8 do 63 znaków.", "OK");
            return 1;
        }
        if (strchr(pass, '"') || strchr(pass, '\\'))
        {
            ag_easy_request("Network", "Hasło nie może zawierać znaków \" ani \\.", "OK");
            return 1;
        }
        /* the new or changed network goes first: the highest priority */
        int k;
        for (k = 0; k < nsaved && strcmp(saved[k].ssid, ssid); k++)
            ;
        if (k == nsaved && nsaved < MAXNET)
            nsaved++;
        if (k == MAXNET)
            k = MAXNET - 1;
        memmove(&saved[1], &saved[0], (size_t)k * sizeof(saved[0]));
        memset(&saved[0], 0, sizeof(saved[0]));
        snprintf(saved[0].ssid, sizeof(saved[0].ssid), "%s", ssid);
        if (sec != 2)
            snprintf(saved[0].psk, sizeof(saved[0].psk), "%s", pass);
        saved[0].sec = sec;
    }
    int rc = save_saved(archive);
    /* the password does not stay in this program's memory */
    ag_set_text(ui->gl, g_pass, "");
    memset(saved, 0, sizeof(saved));
    return rc;
}

static void gadget(struct prefsui *ui, struct AGadEvent *ev)
{
    if (ev->id == G_LIST && ev->value >= 0 && ev->value < nlist)
    {
        ag_set_text(ui->gl, g_ssid, list_ssid[ev->value]);
        ag_activate(ui->gl, g_pass);
    }
    else if (ev->id == G_SAVED && ev->value >= 0 && ev->value < nsaved)
    {
        ag_set_text(ui->gl, g_ssid, saved[ev->value].ssid);
        g_sec->value = saved[ev->value].sec;
        ag_draw(ui->gl, g_sec);
    }
    else if (ev->id == G_SHOW)
    {
        g_pass->secret = !g_show->value;
        ag_draw(ui->gl, g_pass);
    }
    else if (ev->id == G_FORGET && g_saved->value >= 0 && g_saved->value < nsaved)
    {
        char msg[200];
        snprintf(msg, sizeof(msg), "Zapomnieć sieć „%s” i jej hasło?", saved[g_saved->value].ssid);
        if (ag_easy_request("Network", msg, "Zapomnij|Anuluj") == 1)
        {
            int k = (int)g_saved->value;
            memmove(&saved[k], &saved[k + 1], (size_t)(nsaved - k - 1) * sizeof(saved[0]));
            nsaved--;
            g_saved->value = 0;
            /* forgetting is kept at once, on the disk too */
            save_saved(1);
            load_saved();
            show_saved(ui);
        }
    }
}

static void idle(struct prefsui *ui)
{
    read_list(ui);
}

int main(void)
{
    struct prefsui ui = { 0 };
    ui.name = "network.prefs";
    ui.to_gadgets = to_gadgets;
    ui.from_gadgets = from_gadgets;
    ui.save = store;
    ui.gadget = gadget;
    ui.idle = idle;
    if (prefs_open(&ui, "Network", 600, 460) < 0)
        return 20;
    struct AGadList *gl = ui.gl;
    int h = ui.h, rowh = gl->font->height + 2;

    g_status = ag_add(gl, TEXT_KIND, 110, 10, 300, 0, "Stan", G_STATUS);
    g_ip = ag_add(gl, TEXT_KIND, 470, 10, 120, 0, "IP", G_IP);

    prefs_group(&ui, 8, h + 26, 584, 6 * rowh + 24, "Sieci w pobliżu");
    g_list = ag_add(gl, LISTVIEW_KIND, 16, h + 38, 568, 6 * rowh + 4, "", G_LIST);

    int y = h + 38 + 6 * rowh + 26;
    prefs_group(&ui, 8, y, 584, 3 * (h + 8) + 14, "Połączenie");
    g_ssid = ag_add(gl, STRING_KIND, 110, y + 12, 260, 0, "Sieć", G_SSID);
    g_ssid->maxchars = 32 * 4;
    g_pass = ag_add(gl, STRING_KIND, 110, y + 12 + h + 8, 260, 0, "Hasło", G_PASS);
    g_pass->secret = 1;
    g_pass->maxchars = 63;
    g_show = ag_add(gl, CHECKBOX_KIND, 380, y + 12 + h + 8, 0, 0, "Pokaż", G_SHOW);
    g_sec = ag_add(gl, CYCLE_KIND, 110, y + 12 + 2 * (h + 8), 260, 0, "Ochrona", G_SEC);
    ag_set_labels(g_sec, sec_names, 3);

    int y2 = y + 3 * (h + 8) + 34;
    int lh = ui.win->Height - h - 24 - y2;
    if (lh < rowh * 2 + 4)
        lh = rowh * 2 + 4;
    g_saved = ag_add(gl, LISTVIEW_KIND, 110, y2, 260, lh, "", G_SAVED);
    g_forget = ag_add(gl, BUTTON_KIND, 380, y2, 120, 0, "Zapomnij", G_FORGET);
    struct ARastPort *rp = &ui.win->rp;
    rp->font = gl->font;
    rp->apen = PEN_TEXT;
    rp->jam2 = 0;
    aeth_move(rp, 16, y2 + 3 + gl->font->baseline);
    aeth_text(rp, "Zapisane", -1);
    return prefs_run(&ui);
}
