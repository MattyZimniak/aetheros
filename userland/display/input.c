/*
 * AetherOS aether-display — input through libinput and xkbcommon.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 * libinput handles all pointing devices the way GNOME and KDE do: pointer acceleration, touchpad
 * tapping, tap-and-drag, two-finger scrolling, palm detection, TrackPoint, tablets. Devices come
 * from udev (hotplug included); without udev the /dev/input/event* nodes are opened directly.
 * xkbcommon turns keys into UTF-8 text with any XKB layout (default "pl", Polish programmer's).
 * Key repeat is ours (libinput does not repeat): a timerfd.
 *
 * Settings (all optional), read at start:
 *   ENV:Sys/keyboard.prefs   layout=pl  variant=  options=  model=  repeat_delay=400  repeat_rate=25
 *   ENV:Sys/pointer.prefs    tap=1  tap_drag=1  natural_scroll=0  accel=0.0  dwt=0  left_handed=0
 */
#define _GNU_SOURCE
#include "display.h"
#include <aether/dos.h>
#include <aether/intuition.h>

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <libinput.h>
#include <libudev.h>
#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/timerfd.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon.h>

static struct libinput *li;
static struct udev *udev;
static int use_udev;
static struct xkb_context *xkb;
static struct xkb_keymap *keymap;
static struct xkb_state *kstate;
static uint32_t qual;
static int screen_w = 1024, screen_h = 768;
static int repeat_fd = -1, repeat_key = -1, repeat_delay = 400, repeat_rate = 25;
static double frac_x, frac_y, scroll_acc;
static struct libinput_device *devices[64];   /* for applying new settings to all of them */

static struct
{
    int tap, tap_drag, natural, dwt, left_handed;
    double accel;
} ptr = { 1, 1, 0, 0, 0, 0.0 };

/* ------------------------------------------------------------------ settings */

static void prefs(const char *file, void (*cb)(const char *k, const char *v))
{
    char host[AETHER_PATH_MAX], line[256];
    if (aeth_resolve(file, ARF_EXISTING, host, sizeof(host)) < 0)
        return;
    FILE *f = fopen(host, "r");
    if (!f)
        return;
    while (fgets(line, sizeof(line), f))
    {
        line[strcspn(line, "\r\n#;")] = 0;
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = 0;
        char *k = line, *v = eq + 1;
        while (isspace((unsigned char)*k)) k++;
        while (isspace((unsigned char)*v)) v++;
        for (char *e = k + strlen(k); e > k && isspace((unsigned char)e[-1]); ) *--e = 0;
        for (char *e = v + strlen(v); e > v && isspace((unsigned char)e[-1]); ) *--e = 0;
        cb(k, v);
    }
    fclose(f);
}

static char kb_layout[64] = "pl", kb_variant[64], kb_options[128], kb_model[64] = "pc105";

static void kb_pref(const char *k, const char *v)
{
    if (!strcasecmp(k, "layout")) snprintf(kb_layout, sizeof(kb_layout), "%s", v);
    else if (!strcasecmp(k, "variant")) snprintf(kb_variant, sizeof(kb_variant), "%s", v);
    else if (!strcasecmp(k, "options")) snprintf(kb_options, sizeof(kb_options), "%s", v);
    else if (!strcasecmp(k, "model")) snprintf(kb_model, sizeof(kb_model), "%s", v);
    else if (!strcasecmp(k, "repeat_delay")) repeat_delay = atoi(v);
    else if (!strcasecmp(k, "repeat_rate")) repeat_rate = atoi(v);
}

static void ptr_pref(const char *k, const char *v)
{
    if (!strcasecmp(k, "tap")) ptr.tap = atoi(v);
    else if (!strcasecmp(k, "tap_drag")) ptr.tap_drag = atoi(v);
    else if (!strcasecmp(k, "natural_scroll")) ptr.natural = atoi(v);
    else if (!strcasecmp(k, "dwt")) ptr.dwt = atoi(v);
    else if (!strcasecmp(k, "left_handed")) ptr.left_handed = atoi(v);
    else if (!strcasecmp(k, "accel")) ptr.accel = atof(v);
}

/* ------------------------------------------------------------------ keyboard */

static int keymap_open(void)
{
    struct xkb_rule_names names = { .rules = "evdev", .model = kb_model, .layout = kb_layout,
                                    .variant = kb_variant[0] ? kb_variant : NULL,
                                    .options = kb_options[0] ? kb_options : NULL };
    /* the XKB data: SYS:Devs/Keymaps/xkb in AetherOS, else the usual Linux place */
    char host[AETHER_PATH_MAX];
    int ours = aeth_resolve("DEVS:Keymaps/xkb", ARF_EXISTING, host, sizeof(host)) == 0;
    xkb = xkb_context_new(ours ? XKB_CONTEXT_NO_DEFAULT_INCLUDES : XKB_CONTEXT_NO_FLAGS);
    if (!xkb)
        return -1;
    if (ours)
        xkb_context_include_path_append(xkb, host);
    keymap = xkb_keymap_new_from_names(xkb, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    if (!keymap)
    {
        fprintf(stderr, "aether-display: układ klawiatury %s niedostępny, używam us\n", kb_layout);
        struct xkb_rule_names us = { .rules = "evdev", .layout = "us" };
        keymap = xkb_keymap_new_from_names(xkb, &us, XKB_KEYMAP_COMPILE_NO_FLAGS);
    }
    if (!keymap)
        return -1;
    kstate = xkb_state_new(keymap);
    return kstate ? 0 : -1;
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

static void key_text(int code, char *out, size_t size)
{
    out[0] = 0;
    if (!kstate)
        return;
    /* xkbcommon applies Shift, AltGr, CapsLock and the Control transformation (Ctrl+C = 3) */
    int n = xkb_state_key_get_utf8(kstate, (xkb_keycode_t)code + 8, out, size);
    if (n <= 0 || (unsigned char)out[0] == 0)
    {
        out[0] = 0;
        return;
    }
    /* the Amiga console's codes */
    if (code == KEY_BACKSPACE)
        snprintf(out, size, "\b");
    else if (code == KEY_ENTER || code == KEY_KPENTER)
        snprintf(out, size, "\r");
}

static void update_leds(struct libinput_device *dev)
{
    if (!kstate)
        return;
    enum libinput_led leds = 0;
    if (xkb_state_led_name_is_active(kstate, XKB_LED_NAME_CAPS) > 0) leds |= LIBINPUT_LED_CAPS_LOCK;
    if (xkb_state_led_name_is_active(kstate, XKB_LED_NAME_NUM) > 0) leds |= LIBINPUT_LED_NUM_LOCK;
    if (xkb_state_led_name_is_active(kstate, XKB_LED_NAME_SCROLL) > 0) leds |= LIBINPUT_LED_SCROLL_LOCK;
    libinput_device_led_update(dev, leds);
}

static void repeat_arm(int code)
{
    struct itimerspec it = { 0 };
    if (code >= 0 && repeat_rate > 0 && keymap && xkb_keymap_key_repeats(keymap, (xkb_keycode_t)code + 8))
    {
        it.it_value.tv_sec = repeat_delay / 1000;
        it.it_value.tv_nsec = (long)(repeat_delay % 1000) * 1000000L;
        long iv = 1000000000L / repeat_rate;
        it.it_interval.tv_sec = iv / 1000000000L;
        it.it_interval.tv_nsec = iv % 1000000000L;
        repeat_key = code;
    }
    else
        repeat_key = -1;
    if (repeat_fd >= 0)
        timerfd_settime(repeat_fd, 0, &it, NULL);
}

/* ------------------------------------------------------------------ devices */

static int open_restricted(const char *path, int flags, void *data)
{
    int fd = open(path, flags | O_CLOEXEC);
    return fd < 0 ? -errno : fd;
}

static void close_restricted(int fd, void *data)
{
    close(fd);
}

static const struct libinput_interface iface = { open_restricted, close_restricted };

static void configure(struct libinput_device *d)
{
    if (libinput_device_config_tap_get_finger_count(d) > 0)
    {
        libinput_device_config_tap_set_enabled(d, ptr.tap ? LIBINPUT_CONFIG_TAP_ENABLED : LIBINPUT_CONFIG_TAP_DISABLED);
        libinput_device_config_tap_set_drag_enabled(d, ptr.tap_drag ? LIBINPUT_CONFIG_DRAG_ENABLED : LIBINPUT_CONFIG_DRAG_DISABLED);
    }
    if (libinput_device_config_scroll_has_natural_scroll(d))
        libinput_device_config_scroll_set_natural_scroll_enabled(d, ptr.natural);
    /* off by default: with it on, the touchpad stops while a key is held (the "resistance") */
    if (libinput_device_config_dwt_is_available(d))
        libinput_device_config_dwt_set_enabled(d, ptr.dwt ? LIBINPUT_CONFIG_DWT_ENABLED : LIBINPUT_CONFIG_DWT_DISABLED);
    if (libinput_device_config_accel_is_available(d))
        libinput_device_config_accel_set_speed(d, ptr.accel);
    if (libinput_device_config_left_handed_is_available(d))
        libinput_device_config_left_handed_set(d, ptr.left_handed);
    if (libinput_device_has_capability(d, LIBINPUT_DEVICE_CAP_KEYBOARD))
        update_leds(d);
}

int in_open(void)
{
    prefs("ENV:Sys/keyboard.prefs", kb_pref);
    prefs("ENV:Sys/pointer.prefs", ptr_pref);
    keymap_open();
    repeat_fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);

    udev = udev_new();
    struct stat st;
    /* udev is running (its database is there): devices and hotplug from it */
    use_udev = udev && stat("/run/udev/data", &st) == 0;
    if (use_udev)
    {
        li = libinput_udev_create_context(&iface, NULL, udev);
        if (li && libinput_udev_assign_seat(li, "seat0") < 0)
        {
            libinput_unref(li);
            li = NULL;
        }
    }
    if (!li)
    {
        use_udev = 0;
        li = libinput_path_create_context(&iface, NULL);
        in_rescan();
    }
    fprintf(stderr, "aether-display: wejście przez libinput (%s), klawiatura %s%s%s\n",
            use_udev ? "udev" : "/dev/input", kb_layout, kb_variant[0] ? " " : "", kb_variant);
    if (li)
    {
        /* the devices present now: their DEVICE_ADDED events are queued already, and the fd will
         * not wake poll for them */
        struct input_event_out tmp[64];
        in_read(libinput_get_fd(li), tmp, 64);
    }
    return li ? 1 : 0;
}

/* without udev: the event nodes by hand (a USB mouse plugged in later appears on the next scan) */
static char added[64][32];

void in_rescan(void)
{
    if (!li || use_udev)
        return;
    DIR *d = opendir("/dev/input");
    struct dirent *e;
    while (d && (e = readdir(d)))
    {
        if (strncmp(e->d_name, "event", 5))
            continue;
        int seen = 0, free_slot = -1;
        for (int i = 0; i < 64; i++)
        {
            if (!strcmp(added[i], e->d_name)) seen = 1;
            if (!added[i][0] && free_slot < 0) free_slot = i;
        }
        if (seen || free_slot < 0)
            continue;
        char path[300];
        snprintf(path, sizeof(path), "/dev/input/%s", e->d_name);
        if (libinput_path_add_device(li, path))
            snprintf(added[free_slot], sizeof(added[0]), "%s", e->d_name);
    }
    if (d)
        closedir(d);
}

void in_set_screen(int w, int h)
{
    screen_w = w;
    screen_h = h;
}

int in_fds(int *fds, int max)
{
    int n = 0;
    if (li && n < max) fds[n++] = libinput_get_fd(li);
    if (repeat_fd >= 0 && n < max) fds[n++] = repeat_fd;
    return n;
}

/* ------------------------------------------------------------------ events */

static struct input_event_out *add(struct input_event_out *out, int *n, int max, int type)
{
    if (*n >= max)
        return NULL;
    struct input_event_out *o = &out[(*n)++];
    memset(o, 0, sizeof(*o));
    o->type = type;
    return o;
}

static void keyboard(struct libinput_event_keyboard *k, struct libinput_device *dev,
                     struct input_event_out *out, int *n, int max)
{
    int code = (int)libinput_event_keyboard_get_key(k);
    int down = libinput_event_keyboard_get_key_state(k) == LIBINPUT_KEY_STATE_PRESSED;
    /* the seat count: a key held on two keyboards is one key */
    uint32_t seat = libinput_event_keyboard_get_seat_key_count(k);
    if ((down && seat != 1) || (!down && seat != 0))
        return;
    struct input_event_out *o = add(out, n, max, IN_KEY);
    if (!o)
        return;
    if (down)
        key_text(code, o->text, sizeof(o->text));
    if (kstate)
        xkb_state_update_key(kstate, (xkb_keycode_t)code + 8, down ? XKB_KEY_DOWN : XKB_KEY_UP);
    uint32_t b = qual_bit(code);
    if (b)
        qual = down ? (qual | b) : (qual & ~b);
    if (kstate && xkb_state_mod_name_is_active(kstate, XKB_MOD_NAME_CAPS, XKB_STATE_MODS_LOCKED) > 0)
        qual |= IEQUALIFIER_CAPSLOCK;
    else
        qual &= ~IEQUALIFIER_CAPSLOCK;
    o->code = code;
    o->down = down;
    o->qual = qual;
    if (getenv("AETHER_DEBUG"))
        fprintf(stderr, "aether-display: klawisz %d %s qual %04x tekst \"%s\"\n", code, down ? "wciśnięty" : "puszczony",
                qual, o->text);
    if (code == KEY_CAPSLOCK || code == KEY_NUMLOCK || code == KEY_SCROLLLOCK)
        update_leds(dev);
    if (down)
        repeat_arm(code);
    else if (code == repeat_key)
        repeat_arm(-1);
}

static int button_index(uint32_t b)
{
    switch (b)
    {
    case BTN_LEFT: return 0;
    case BTN_RIGHT: return 1;
    case BTN_MIDDLE: return 2;
    }
    return -1;
}

int in_read(int fd, struct input_event_out *out, int max)
{
    int n = 0;
    if (fd == repeat_fd)
    {
        uint64_t times;
        if (read(repeat_fd, &times, sizeof(times)) != sizeof(times) || repeat_key < 0)
            return 0;
        for (uint64_t i = 0; i < times && i < 8; i++)
        {
            struct input_event_out *o = add(out, &n, max, IN_KEY);
            if (!o)
                break;
            o->code = repeat_key;
            o->down = 1;
            o->qual = qual | IEQUALIFIER_REPEAT;
            key_text(repeat_key, o->text, sizeof(o->text));
        }
        return n;
    }
    if (!li || fd != libinput_get_fd(li))
        return 0;
    libinput_dispatch(li);
    struct libinput_event *e;
    while ((e = libinput_get_event(li)))
    {
        struct input_event_out *o;
        switch (libinput_event_get_type(e))
        {
        case LIBINPUT_EVENT_DEVICE_ADDED:
        {
            struct libinput_device *d = libinput_event_get_device(e);
            fprintf(stderr, "aether-display: wejście %s%s%s%s\n", libinput_device_get_name(d),
                    libinput_device_has_capability(d, LIBINPUT_DEVICE_CAP_KEYBOARD) ? " [klawiatura]" : "",
                    libinput_device_has_capability(d, LIBINPUT_DEVICE_CAP_POINTER) ? " [wskaźnik]" : "",
                    libinput_device_config_tap_get_finger_count(d) > 0 ? " [touchpad]" : "");
            configure(d);
            for (int k = 0; k < 64; k++)
                if (!devices[k])
                {
                    devices[k] = libinput_device_ref(d);
                    break;
                }
            break;
        }
        case LIBINPUT_EVENT_DEVICE_REMOVED:
        {
            struct libinput_device *d = libinput_event_get_device(e);
            for (int k = 0; k < 64; k++)
                if (devices[k] == d)
                {
                    libinput_device_unref(d);
                    devices[k] = NULL;
                }
            break;
        }
        case LIBINPUT_EVENT_KEYBOARD_KEY:
            keyboard(libinput_event_get_keyboard_event(e), libinput_event_get_device(e), out, &n, max);
            break;
        case LIBINPUT_EVENT_POINTER_MOTION:
        {
            struct libinput_event_pointer *p = libinput_event_get_pointer_event(e);
            frac_x += libinput_event_pointer_get_dx(p);
            frac_y += libinput_event_pointer_get_dy(p);
            int dx = (int)frac_x, dy = (int)frac_y;
            frac_x -= dx;
            frac_y -= dy;
            if ((dx || dy) && (o = add(out, &n, max, IN_MOTION)))
            {
                o->dx = dx;
                o->dy = dy;
                o->qual = qual;
            }
            break;
        }
        case LIBINPUT_EVENT_POINTER_MOTION_ABSOLUTE:
        {
            /* QEMU's tablet, touchscreens in pointer mode */
            struct libinput_event_pointer *p = libinput_event_get_pointer_event(e);
            if ((o = add(out, &n, max, IN_ABS)))
            {
                o->dx = (int)libinput_event_pointer_get_absolute_x_transformed(p, (uint32_t)screen_w);
                o->dy = (int)libinput_event_pointer_get_absolute_y_transformed(p, (uint32_t)screen_h);
                o->qual = qual;
            }
            break;
        }
        case LIBINPUT_EVENT_POINTER_BUTTON:
        {
            struct libinput_event_pointer *p = libinput_event_get_pointer_event(e);
            int b = button_index(libinput_event_pointer_get_button(p));
            if (b >= 0 && (o = add(out, &n, max, IN_BUTTON)))
            {
                o->code = b;
                o->down = libinput_event_pointer_get_button_state(p) == LIBINPUT_BUTTON_STATE_PRESSED;
                o->qual = qual;
            }
            break;
        }
        case LIBINPUT_EVENT_POINTER_SCROLL_WHEEL:
        case LIBINPUT_EVENT_POINTER_SCROLL_FINGER:
        case LIBINPUT_EVENT_POINTER_SCROLL_CONTINUOUS:
        {
            struct libinput_event_pointer *p = libinput_event_get_pointer_event(e);
            enum libinput_event_type t = libinput_event_get_type(e);
            if (!libinput_event_pointer_has_axis(p, LIBINPUT_POINTER_AXIS_SCROLL_VERTICAL))
                break;
            if (t == LIBINPUT_EVENT_POINTER_SCROLL_WHEEL)
                scroll_acc += libinput_event_pointer_get_scroll_value_v120(p, LIBINPUT_POINTER_AXIS_SCROLL_VERTICAL) / 120.0;
            else
                scroll_acc += libinput_event_pointer_get_scroll_value(p, LIBINPUT_POINTER_AXIS_SCROLL_VERTICAL) / 15.0;
            int steps = (int)scroll_acc;
            scroll_acc -= steps;
            if (steps && (o = add(out, &n, max, IN_SCROLL)))
            {
                o->dy = steps;
                o->qual = qual;
            }
            break;
        }
        default:
            break;
        }
        libinput_event_destroy(e);
    }
    return n;
}

void in_suspend(int on)
{
    if (!li)
        return;
    if (on)
        libinput_suspend(li);
    else
        libinput_resume(li);
}

/* test mode: a key through the same keymap path as a real keyboard */
void in_test_key(int code, int down, char *text, size_t size, uint32_t *q)
{
    text[0] = 0;
    if (down)
        key_text(code, text, size);
    if (kstate)
        xkb_state_update_key(kstate, (xkb_keycode_t)code + 8, down ? XKB_KEY_DOWN : XKB_KEY_UP);
    uint32_t b = qual_bit(code);
    if (b)
        qual = down ? (qual | b) : (qual & ~b);
    *q = qual;
}

/* Prefs/Input saved: the keymap again, the repeat, every device's settings */
void in_reload(void)
{
    kb_variant[0] = 0;
    kb_options[0] = 0;
    prefs("ENV:Sys/keyboard.prefs", kb_pref);
    prefs("ENV:Sys/pointer.prefs", ptr_pref);
    struct xkb_state *old_state = kstate;
    struct xkb_keymap *old_map = keymap;
    struct xkb_context *old_ctx = xkb;
    kstate = NULL;
    keymap = NULL;
    xkb = NULL;
    if (keymap_open() < 0)
    {
        /* keep what worked */
        if (kstate) xkb_state_unref(kstate);
        if (keymap) xkb_keymap_unref(keymap);
        if (xkb) xkb_context_unref(xkb);
        kstate = old_state;
        keymap = old_map;
        xkb = old_ctx;
    }
    else
    {
        if (old_state) xkb_state_unref(old_state);
        if (old_map) xkb_keymap_unref(old_map);
        if (old_ctx) xkb_context_unref(old_ctx);
    }
    repeat_arm(-1);
    for (int k = 0; k < 64; k++)
        if (devices[k])
            configure(devices[k]);
    fprintf(stderr, "aether-display: nowe ustawienia wejścia (klawiatura %s%s%s)\n", kb_layout,
            kb_variant[0] ? " " : "", kb_variant);
}
