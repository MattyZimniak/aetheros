/*
 * AetherOS SYS:Prefs/Time — the time zone, the date and time, the time from the internet (NTP):
 * ENV:Sys/time.prefs (zone=Europe/Warsaw, ntp=1). The zone is in use at once for every program
 * (/etc/localtime points to it); aether-init sets the time from the internet at each start when
 * ntp=1.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#include "prefsui.h"
#include <aether/dos.h>
#include <aether/timeprefs.h>

#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#define MAXZ 512

static char *regions[64], *cities[MAXZ];
static int nregions, ncities;
static AWidget *g_region, *g_city, *g_date, *g_time, *g_ntp, *g_now, *g_sync, *g_zone;
static char zonedir[AETHER_PATH_MAX];
static int date_edited, time_edited;

enum { G_REGION = 1, G_CITY, G_DATE, G_TIME, G_NTP, G_SYNC };

static int cmp(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }

static void list_dir(const char *dir, char **out, int *n, int max, int dirs)
{
    for (int i = 0; i < *n; i++)
        free(out[i]);
    *n = 0;
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d)) && *n < max)
    {
        if (e->d_name[0] == '.' || !strcmp(e->d_name, "posix") || !strcmp(e->d_name, "right") ||
            strchr(e->d_name, '.'))
            continue;
        char p[AETHER_PATH_MAX + 300];
        snprintf(p, sizeof(p), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) < 0)
            continue;
        /* regions: the big directories; their files are the cities (a few levels: America/Argentina) */
        if (dirs ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode))
            out[(*n)++] = strdup(e->d_name);
        else if (!dirs && S_ISDIR(st.st_mode))
        {
            /* a sub-region: its cities as "Argentina/Cordoba" */
            DIR *d2 = opendir(p);
            struct dirent *e2;
            while (d2 && (e2 = readdir(d2)) && *n < max)
                if (e2->d_name[0] != '.')
                {
                    char nm[600];
                    snprintf(nm, sizeof(nm), "%s/%s", e->d_name, e2->d_name);
                    out[(*n)++] = strdup(nm);
                }
            if (d2)
                closedir(d2);
        }
    }
    if (d)
        closedir(d);
    qsort(out, (size_t)*n, sizeof(char *), cmp);
}

static void show_cities(void)
{
    long r = aw_get(g_region);
    char dir[AETHER_PATH_MAX + 100];
    if (r < 0 || r >= nregions)
        return;
    snprintf(dir, sizeof(dir), "%s/%s", zonedir, regions[r]);
    list_dir(dir, cities, &ncities, MAXZ, 0);
    aw_set_items(g_city, (const char **)cities, ncities);
}

static void current_zone(char *out, size_t size)
{
    long r = aw_get(g_region), c = aw_get(g_city);
    if (r >= 0 && r < nregions && c >= 0 && c < ncities)
        snprintf(out, size, "%s/%s", regions[r], cities[c]);
    else
        out[0] = 0;
}

static void show_now(void)
{
    char b[100];
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(b, sizeof(b), "%d-%m-%Y  %H:%M:%S  %Z", &tm);
    aw_set_text(g_now, b);
    if (!date_edited && !aw_has_focus(g_date))
    {
        strftime(b, sizeof(b), "%d-%m-%Y", &tm);
        aw_set_text(g_date, b);
    }
    if (!time_edited && !aw_has_focus(g_time))
    {
        strftime(b, sizeof(b), "%H:%M:%S", &tm);
        aw_set_text(g_time, b);
    }
}

static void select_zone(const char *zone)
{
    char reg[100];
    snprintf(reg, sizeof(reg), "%s", zone);
    char *slash = strchr(reg, '/');
    if (!slash)
        return;
    *slash = 0;
    for (int i = 0; i < nregions; i++)
        if (!strcmp(regions[i], reg))
        {
            aw_set(g_region, i);
            show_cities();
            for (int k = 0; k < ncities; k++)
                if (!strcmp(cities[k], slash + 1))
                    aw_set(g_city, k);
        }
    aw_set_text(g_zone, zone);
}

static void to_widgets(struct prefsui *ui, struct aeth_prefs *p)
{
    select_zone(aeth_prefs_get(p, "zone", "Europe/Warsaw"));
    aw_set(g_ntp, aeth_prefs_int(p, "ntp", 1));
    date_edited = time_edited = 0;
    /* the fields from the clock, even the one with the cursor */
    char b[40];
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(b, sizeof(b), "%d-%m-%Y", &tm);
    aw_set_text(g_date, b);
    strftime(b, sizeof(b), "%H:%M:%S", &tm);
    aw_set_text(g_time, b);
    show_now();
}

static void from_widgets(struct prefsui *ui, struct aeth_prefs *p)
{
    char zone[300];
    current_zone(zone, sizeof(zone));
    if (zone[0])
        aeth_prefs_set(p, "zone", zone);
    aeth_prefs_setint(p, "ntp", aw_get(g_ntp));
    if (!p->comment)
        p->comment = strdup("; AetherOS: strefa czasowa i czas z internetu (Prefs/Time)");
}

static int save(struct prefsui *ui, struct aeth_prefs *p, int archive)
{
    int rc = aeth_prefs_save(p, "time.prefs", archive, 0);
    const char *zone = aeth_prefs_get(p, "zone", "");
    if (zone[0] && aeth_set_zone(zone) < 0)
        ag_easy_request("Time", "Nie mogę ustawić tej strefy czasowej.", "OK");
    /* a date or time typed in (Return or not): the clock, in the zone chosen */
    {
        char b[40];
        time_t now = time(NULL);
        struct tm nt;
        localtime_r(&now, &nt);
        strftime(b, sizeof(b), "%d-%m-%Y", &nt);
        if (strcmp(b, aw_get_text(g_date)))
            date_edited = 1;
        if (aw_has_focus(g_time))
            time_edited = 1;
    }
    if (date_edited || time_edited)
    {
        struct tm tm = { 0 };
        int d, mo, y, h = 0, mi = 0, s = 0;
        if (sscanf(aw_get_text(g_date), "%d-%d-%d", &d, &mo, &y) == 3 &&
            sscanf(aw_get_text(g_time), "%d:%d:%d", &h, &mi, &s) >= 2)
        {
            tm.tm_mday = d; tm.tm_mon = mo - 1; tm.tm_year = y - 1900;
            tm.tm_hour = h; tm.tm_min = mi; tm.tm_sec = s; tm.tm_isdst = -1;
            time_t t = mktime(&tm);
            if (t == (time_t)-1 || aeth_set_clock(t) < 0)
                ag_easy_request("Time", "Nie mogę ustawić zegara.", "OK");
        }
        else
        {
            ag_easy_request("Time", "Data: DD-MM-RRRR, godzina: GG:MM:SS.", "OK");
            return 1;
        }
    }
    return rc;
}

static void defaults(struct aeth_prefs *p)
{
    aeth_prefs_set(p, "zone", "Europe/Warsaw");
    aeth_prefs_setint(p, "ntp", 1);
}

static void changed(struct prefsui *ui, AWEvent *ev)
{
    char zone[300];
    switch (ev->id)
    {
    case G_REGION:
        show_cities();
        aw_set(g_city, -1);
        break;
    case G_CITY:
        current_zone(zone, sizeof(zone));
        aw_set_text(g_zone, zone);
        break;
    case G_DATE: date_edited = 1; break;
    case G_TIME: time_edited = 1; break;
    case G_SYNC:
    {
        double off = 0;
        char msg[200];
        if (aeth_ntp(NULL, 1, &off) == 0)
        {
            snprintf(msg, sizeof(msg), "Czas pobrany z pool.ntp.org.\nZegar różnił się o %.2f s.", off);
            date_edited = time_edited = 0;
        }
        else
            snprintf(msg, sizeof(msg), "Nie udało się połączyć z serwerem czasu.\nCzy jest połączenie z internetem?");
        ag_easy_request("Time", msg, "OK");
        show_now();
        aw_window_redraw(ui->win);
        break;
    }
    }
}

static void idle(struct prefsui *ui)
{
    show_now();
}

int main(void)
{
    struct prefsui ui = { 0 };
    ui.name = "time.prefs";
    ui.to_widgets = to_widgets;
    ui.from_widgets = from_widgets;
    ui.save = save;
    ui.defaults = defaults;
    ui.changed = changed;
    ui.idle = idle;
    if (aeth_resolve("LOCALE:zoneinfo", ARF_EXISTING, zonedir, sizeof(zonedir)) < 0)
        snprintf(zonedir, sizeof(zonedir), "/usr/share/zoneinfo");
    list_dir(zonedir, regions, &nregions, 64, 1);
    g_region = aw_id(aw_list((const char **)regions, nregions, 8), G_REGION);
    g_city = aw_id(aw_list(NULL, 0, 8), G_CITY);
    g_zone = aw_text("");
    g_now = aw_min_size(aw_text(""), 260, 0);
    g_date = aw_id(aw_string("", 12), G_DATE);
    g_time = aw_id(aw_string("", 10), G_TIME);
    g_ntp = aw_id(aw_checkbox("Czas z internetu przy każdym starcie (NTP)", 1), G_NTP);
    g_sync = aw_button("Pobierz czas teraz", G_SYNC);
    AWidget *content = aw_vgroup(0,
        aw_labeled("Teraz", g_now),
        aw_group_title(aw_vgroup(0,
            aw_hgroup(0, aw_min_size(g_region, 140, 0), aw_min_size(g_city, 220, 0), NULL),
            aw_labeled("Strefa", g_zone), NULL), "Strefa czasowa"),
        aw_group_title(aw_vgroup(0,
            aw_labeled("Data", aw_hgroup(0, g_date, aw_labeled("Godzina", g_time), NULL)),
            g_ntp,
            aw_hgroup(0, g_sync, aw_space(), NULL),
            NULL), "Zegar"),
        NULL);
    if (prefs_open(&ui, "Time", content) < 0)
        return 20;
    return prefs_run(&ui);
}
