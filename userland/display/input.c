/*
 * AetherOS aether-display — input from evdev: keyboard (Polish programmer's layout), mice and
 * TrackPoint (relative), touchpads (multitouch: the finger that moves drives the pointer, a short
 * tap clicks).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define _GNU_SOURCE
#include "display.h"
#include <aether/intuition.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define MAXDEV 32
#define SLOTS 5
#define BITS(n) (((n) + 8 * sizeof(long) - 1) / (8 * sizeof(long)))
#define TESTBIT(a, b) (((a)[(b) / (8 * sizeof(long))] >> ((b) % (8 * sizeof(long)))) & 1)

struct dev
{
    int  fd;
    char path[32];
    int  touchpad, mt;
    long scale_den;
    /* touchpad state */
    int  touching, slot;
    long x[SLOTS], y[SLOTS], px[SLOTS], py[SLOTS];
    int  on[SLOTS], was[SLOTS];
    long fx, fy;                 /* sub-pixel remainders */
    long travel;
    long t0_ms;
    long st_x, st_y, st_px, st_py; int st_have;   /* single-touch fallback */
    int  dx, dy;                 /* relative motion collected until SYN_REPORT */
};

static struct dev devs[MAXDEV];
static int ndevs;
static uint32_t qual;

/* US keys; [normal, shift] — key codes from linux/input-event-codes.h */
static const char *keys[][2] = {
    [KEY_1] = {"1","!"}, [KEY_2] = {"2","@"}, [KEY_3] = {"3","#"}, [KEY_4] = {"4","$"}, [KEY_5] = {"5","%"},
    [KEY_6] = {"6","^"}, [KEY_7] = {"7","&"}, [KEY_8] = {"8","*"}, [KEY_9] = {"9","("}, [KEY_0] = {"0",")"},
    [KEY_MINUS] = {"-","_"}, [KEY_EQUAL] = {"=","+"}, [KEY_TAB] = {"\t","\t"},
    [KEY_Q] = {"q","Q"}, [KEY_W] = {"w","W"}, [KEY_E] = {"e","E"}, [KEY_R] = {"r","R"}, [KEY_T] = {"t","T"},
    [KEY_Y] = {"y","Y"}, [KEY_U] = {"u","U"}, [KEY_I] = {"i","I"}, [KEY_O] = {"o","O"}, [KEY_P] = {"p","P"},
    [KEY_LEFTBRACE] = {"[","{"}, [KEY_RIGHTBRACE] = {"]","}"}, [KEY_ENTER] = {"\r","\r"},
    [KEY_A] = {"a","A"}, [KEY_S] = {"s","S"}, [KEY_D] = {"d","D"}, [KEY_F] = {"f","F"}, [KEY_G] = {"g","G"},
    [KEY_H] = {"h","H"}, [KEY_J] = {"j","J"}, [KEY_K] = {"k","K"}, [KEY_L] = {"l","L"},
    [KEY_SEMICOLON] = {";",":"}, [KEY_APOSTROPHE] = {"'","\""}, [KEY_GRAVE] = {"`","~"}, [KEY_BACKSLASH] = {"\\","|"},
    [KEY_Z] = {"z","Z"}, [KEY_X] = {"x","X"}, [KEY_C] = {"c","C"}, [KEY_V] = {"v","V"}, [KEY_B] = {"b","B"},
    [KEY_N] = {"n","N"}, [KEY_M] = {"m","M"}, [KEY_COMMA] = {",","<"}, [KEY_DOT] = {".",">"}, [KEY_SLASH] = {"/","?"},
    [KEY_SPACE] = {" "," "}, [KEY_BACKSPACE] = {"\b","\b"}, [KEY_ESC] = {"\x1b","\x1b"},
    [KEY_KP7] = {"7","7"}, [KEY_KP8] = {"8","8"}, [KEY_KP9] = {"9","9"}, [KEY_KPMINUS] = {"-","-"},
    [KEY_KP4] = {"4","4"}, [KEY_KP5] = {"5","5"}, [KEY_KP6] = {"6","6"}, [KEY_KPPLUS] = {"+","+"},
    [KEY_KP1] = {"1","1"}, [KEY_KP2] = {"2","2"}, [KEY_KP3] = {"3","3"}, [KEY_KP0] = {"0","0"},
    [KEY_KPDOT] = {".","."}, [KEY_KPENTER] = {"\r","\r"}, [KEY_KPSLASH] = {"/","/"}, [KEY_KPASTERISK] = {"*","*"},
    [KEY_DELETE] = {"\x7f","\x7f"},
};

/* Polish letters on AltGr (right Alt): [normal, shift] */
static const char *altgr[][2] = {
    [KEY_A] = {"ą","Ą"}, [KEY_C] = {"ć","Ć"}, [KEY_E] = {"ę","Ę"}, [KEY_L] = {"ł","Ł"}, [KEY_N] = {"ń","Ń"},
    [KEY_O] = {"ó","Ó"}, [KEY_S] = {"ś","Ś"}, [KEY_X] = {"ź","Ź"}, [KEY_Z] = {"ż","Ż"},
};

static void open_dev(const char *path)
{
    unsigned long evbits[BITS(EV_MAX + 1)] = { 0 }, absbits[BITS(ABS_MAX + 1)] = { 0 }, keybits[BITS(KEY_MAX + 1)] = { 0 };
    int fd;

    for (int i = 0; i < ndevs; i++)
        if (!strcmp(devs[i].path, path))
            return;
    if (ndevs == MAXDEV)
        return;
    fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return;
    ioctl(fd, EVIOCGBIT(0, sizeof(evbits)), evbits);
    ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keybits)), keybits);
    ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(absbits)), absbits);

    struct dev *d = &devs[ndevs];
    memset(d, 0, sizeof(*d));
    d->fd = fd;
    snprintf(d->path, sizeof(d->path), "%s", path);
    int has_keys = TESTBIT(evbits, EV_KEY) && TESTBIT(keybits, KEY_A);
    int has_rel = TESTBIT(evbits, EV_REL);
    int has_btn = TESTBIT(evbits, EV_KEY) && (TESTBIT(keybits, BTN_LEFT) || TESTBIT(keybits, BTN_TOUCH));
    if (TESTBIT(evbits, EV_ABS) && TESTBIT(absbits, ABS_X) && TESTBIT(keybits, BTN_TOUCH) && !has_rel)
    {
        struct input_absinfo ax;
        d->touchpad = 1;
        if (TESTBIT(absbits, ABS_MT_POSITION_X) && !ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &ax))
        {
            struct input_absinfo sl;
            d->mt = 1;
            if (!ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &sl))
                d->slot = sl.value;
        }
        else
            ioctl(fd, EVIOCGABS(ABS_X), &ax);
        d->scale_den = ax.maximum > ax.minimum ? ax.maximum - ax.minimum : 1000;
    }
    if (!has_keys && !has_rel && !has_btn && !d->touchpad)
    {
        close(fd);
        return;
    }
    ndevs++;
}

void in_rescan(void)
{
    DIR *dir = opendir("/dev/input");
    struct dirent *e;
    if (!dir)
        return;
    while ((e = readdir(dir)))
        if (!strncmp(e->d_name, "event", 5))
        {
            char p[300];
            snprintf(p, sizeof(p), "/dev/input/%s", e->d_name);
            open_dev(p);
        }
    closedir(dir);
}

int in_open(void)
{
    in_rescan();
    return ndevs;
}

int in_fds(int *fds, int max)
{
    int n = 0;
    for (int i = 0; i < ndevs && n < max; i++)
        if (devs[i].fd >= 0)
            fds[n++] = devs[i].fd;
    return n;
}

static uint32_t qual_bit(int code)
{
    switch (code)
    {
    case KEY_LEFTSHIFT:  return IEQUALIFIER_LSHIFT;
    case KEY_RIGHTSHIFT: return IEQUALIFIER_RSHIFT;
    case KEY_LEFTCTRL: case KEY_RIGHTCTRL: return IEQUALIFIER_CONTROL;
    case KEY_LEFTALT:    return IEQUALIFIER_LALT;
    case KEY_RIGHTALT:   return IEQUALIFIER_RALT;
    case KEY_LEFTMETA:   return IEQUALIFIER_LCOMMAND;
    case KEY_RIGHTMETA: case KEY_COMPOSE: return IEQUALIFIER_RCOMMAND;
    }
    return 0;
}

static void key_text(int code, char *out)
{
    int shift = (qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
    const char *s = NULL;
    out[0] = 0;
    if ((qual & IEQUALIFIER_CAPSLOCK) && code < (int)(sizeof(keys) / sizeof(keys[0])) && keys[code][0] &&
        keys[code][0][0] >= 'a' && keys[code][0][0] <= 'z' && !keys[code][0][1])
        shift = !shift;
    if ((qual & IEQUALIFIER_RALT) && code < (int)(sizeof(altgr) / sizeof(altgr[0])) && altgr[code][0])
        s = altgr[code][shift];
    else if (code < (int)(sizeof(keys) / sizeof(keys[0])) && keys[code][0])
        s = keys[code][shift];
    if (!s)
        return;
    if ((qual & IEQUALIFIER_CONTROL) && s[0] && !s[1])
    {
        char c = s[0];
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c >= '@' && c <= '_')
        {
            out[0] = (char)(c - '@');      /* Ctrl+C = 3 ... */
            out[1] = 0;
            return;
        }
    }
    snprintf(out, 8, "%s", s);
}

int in_read(int fd, struct input_event_out *out, int max)
{
    struct dev *d = NULL;
    struct input_event ev[64];
    int n = 0;
    for (int i = 0; i < ndevs; i++)
        if (devs[i].fd == fd)
            d = &devs[i];
    if (!d)
        return 0;
    ssize_t r = read(fd, ev, sizeof(ev));
    if (r <= 0)
    {
        if (r == 0 || (errno != EAGAIN && errno != EINTR))
        {
            close(fd);            /* unplugged */
            d->fd = -1;
            d->path[0] = 0;
        }
        return 0;
    }
    for (size_t k = 0; k < (size_t)r / sizeof(ev[0]) && n < max; k++)
    {
        struct input_event *e = &ev[k];
        long ms = e->time.tv_sec * 1000 + e->time.tv_usec / 1000;
        if (e->type == EV_KEY)
        {
            if (e->code == BTN_LEFT || e->code == BTN_RIGHT || e->code == BTN_MIDDLE)
            {
                struct input_event_out *o = &out[n++];
                memset(o, 0, sizeof(*o));
                o->type = IN_BUTTON;
                o->code = e->code == BTN_LEFT ? 0 : e->code == BTN_RIGHT ? 1 : 2;
                o->down = e->value != 0;
                o->qual = qual;
                continue;
            }
            if (e->code == BTN_TOUCH && d->touchpad)
            {
                if (e->value)
                {
                    d->touching = 1;
                    d->t0_ms = ms;
                    d->travel = 0;
                    d->fx = d->fy = 0;
                    d->st_have = 0;
                }
                else
                {
                    d->touching = 0;
                    if (ms - d->t0_ms < 180 && d->travel < 12 && n + 2 <= max)
                    {
                        /* a tap: a left click */
                        for (int down = 1; down >= 0; down--)
                        {
                            struct input_event_out *o = &out[n++];
                            memset(o, 0, sizeof(*o));
                            o->type = IN_BUTTON;
                            o->code = 0;
                            o->down = down;
                            o->qual = qual;
                        }
                    }
                }
                continue;
            }
            if (e->code >= BTN_MISC)
                continue;
            uint32_t qb = qual_bit(e->code);
            if (qb)
            {
                if (e->value) qual |= qb; else qual &= ~qb;
            }
            if (e->code == KEY_CAPSLOCK && e->value == 1)
                qual ^= IEQUALIFIER_CAPSLOCK;
            struct input_event_out *o = &out[n++];
            memset(o, 0, sizeof(*o));
            o->type = IN_KEY;
            o->code = e->code;
            o->down = e->value != 0;        /* 2 = repeat: down again */
            o->qual = qual;
            if (o->down && !qb)
                key_text(e->code, o->text);
            continue;
        }
        if (e->type == EV_REL)
        {
            if (e->code == REL_X) d->dx += e->value;
            else if (e->code == REL_Y) d->dy += e->value;
            continue;
        }
        if (e->type == EV_ABS && d->touchpad)
        {
            if (d->mt)
            {
                if (e->code == ABS_MT_SLOT) d->slot = e->value;
                else if (d->slot >= 0 && d->slot < SLOTS)
                {
                    if (e->code == ABS_MT_TRACKING_ID)
                    {
                        d->on[d->slot] = e->value >= 0;
                        if (e->value >= 0) d->was[d->slot] = 0;
                    }
                    else if (e->code == ABS_MT_POSITION_X) d->x[d->slot] = e->value;
                    else if (e->code == ABS_MT_POSITION_Y) d->y[d->slot] = e->value;
                }
            }
            else
            {
                if (e->code == ABS_X) { d->st_x = e->value; d->st_have |= 1; }
                else if (e->code == ABS_Y) { d->st_y = e->value; d->st_have |= 2; }
            }
            continue;
        }
        if (e->type == EV_SYN && e->code == SYN_REPORT)
        {
            long ddx = 0, ddy = 0, jump = d->scale_den / 6;
            int moved = 0;
            if (d->touchpad && d->mt)
            {
                /* the finger that moved most since the last frame drives the pointer */
                long best = 0;
                for (int s = 0; s < SLOTS; s++)
                    if (d->on[s] && d->was[s])
                    {
                        long mx = d->x[s] - d->px[s], my = d->y[s] - d->py[s];
                        long dist = labs(mx) + labs(my);
                        if (dist > best && dist < jump) { best = dist; ddx = mx; ddy = my; moved = 1; }
                    }
                for (int s = 0; s < SLOTS; s++)
                {
                    d->px[s] = d->x[s];
                    d->py[s] = d->y[s];
                    d->was[s] = d->on[s];
                }
            }
            else if (d->touchpad)
            {
                if (d->st_have == 3 && d->touching)
                {
                    if (d->st_px || d->st_py)
                    {
                        ddx = d->st_x - d->st_px;
                        ddy = d->st_y - d->st_py;
                        moved = labs(ddx) + labs(ddy) < jump;
                    }
                    d->st_px = d->st_x;
                    d->st_py = d->st_y;
                }
                if (!d->touching)
                    d->st_px = d->st_py = 0;
            }
            if (d->touchpad && moved && d->touching)
            {
                /* the full pad width is about 1600 pixels */
                long sx = ddx * 1600 + d->fx, sy = ddy * 1600 + d->fy;
                d->fx = sx % d->scale_den;
                d->fy = sy % d->scale_den;
                d->dx += (int)(sx / d->scale_den);
                d->dy += (int)(sy / d->scale_den);
                d->travel += labs(sx / d->scale_den) + labs(sy / d->scale_den);
            }
            if ((d->dx || d->dy) && n < max)
            {
                struct input_event_out *o = &out[n++];
                memset(o, 0, sizeof(*o));
                o->type = IN_MOTION;
                o->dx = d->dx;
                o->dy = d->dy;
                o->qual = qual;
                d->dx = d->dy = 0;
            }
        }
    }
    return n;
}
