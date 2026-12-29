/*
 * AetherOS aether-display — screen output: DRM/KMS (hardware pointer), fbdev, or memory (tests).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define _GNU_SOURCE
#include "display.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

static struct
{
    int fd;
    uint32_t crtc, conn, fb_id, handle;
    drmModeModeInfo mode;
    size_t size;
    /* pointer */
    uint32_t cur_handle;
    uint32_t *cur_map;
    size_t cur_size;
    int cur_ok, hotx, hoty;
} drm = { .fd = -1 };

static int fbfd = -1;
static size_t fb_size;

static int open_drm(struct output *o)
{
    drmModeRes *res;
    drmModeConnector *conn = NULL;
    char path[32];

    for (int card = 0; card < 4 && drm.fd < 0; card++)
    {
        snprintf(path, sizeof(path), "/dev/dri/card%d", card);
        drm.fd = open(path, O_RDWR | O_CLOEXEC);
        if (drm.fd < 0)
            continue;
        res = drmModeGetResources(drm.fd);
        if (!res)
        {
            close(drm.fd);
            drm.fd = -1;
            continue;
        }
        for (int i = 0; i < res->count_connectors && !conn; i++)
        {
            drmModeConnector *c = drmModeGetConnector(drm.fd, res->connectors[i]);
            if (c && c->connection == DRM_MODE_CONNECTED && c->count_modes > 0)
                conn = c;
            else if (c)
                drmModeFreeConnector(c);
        }
        if (!conn)
        {
            drmModeFreeResources(res);
            close(drm.fd);
            drm.fd = -1;
            continue;
        }
        /* the preferred mode, else the first */
        drm.mode = conn->modes[0];
        for (int i = 0; i < conn->count_modes; i++)
            if (conn->modes[i].type & DRM_MODE_TYPE_PREFERRED)
            {
                drm.mode = conn->modes[i];
                break;
            }
        drm.conn = conn->connector_id;
        /* a CRTC its encoder can drive */
        drmModeEncoder *enc = conn->encoder_id ? drmModeGetEncoder(drm.fd, conn->encoder_id) : NULL;
        if (enc && enc->crtc_id)
            drm.crtc = enc->crtc_id;
        else
        {
            for (int e = 0; e < conn->count_encoders && !drm.crtc; e++)
            {
                drmModeEncoder *en = drmModeGetEncoder(drm.fd, conn->encoders[e]);
                for (int c = 0; en && c < res->count_crtcs; c++)
                    if (en->possible_crtcs & (1u << c))
                    {
                        drm.crtc = res->crtcs[c];
                        break;
                    }
                if (en)
                    drmModeFreeEncoder(en);
            }
        }
        if (enc)
            drmModeFreeEncoder(enc);
        drmModeFreeConnector(conn);
        drmModeFreeResources(res);
    }
    if (drm.fd < 0 || !drm.crtc)
        return -1;

    struct drm_mode_create_dumb cd = { .width = drm.mode.hdisplay, .height = drm.mode.vdisplay, .bpp = 32 };
    if (drmIoctl(drm.fd, DRM_IOCTL_MODE_CREATE_DUMB, &cd))
        return -1;
    drm.handle = cd.handle;
    drm.size = cd.size;
    if (drmModeAddFB(drm.fd, cd.width, cd.height, 24, 32, cd.pitch, cd.handle, &drm.fb_id))
        return -1;
    struct drm_mode_map_dumb md = { .handle = cd.handle };
    if (drmIoctl(drm.fd, DRM_IOCTL_MODE_MAP_DUMB, &md))
        return -1;
    o->scan = mmap(NULL, cd.size, PROT_READ | PROT_WRITE, MAP_SHARED, drm.fd, (off_t)md.offset);
    if (o->scan == MAP_FAILED)
        return -1;
    o->width = cd.width;
    o->height = cd.height;
    o->scan_stride = (int)(cd.pitch / 4);
    memset(o->scan, 0, cd.size);
    if (drmModeSetCrtc(drm.fd, drm.crtc, drm.fb_id, 0, 0, &drm.conn, 1, &drm.mode))
    {
        fprintf(stderr, "aether-display: drmModeSetCrtc: %s\n", strerror(errno));
        return -1;
    }

    /* hardware pointer: a 64x64 ARGB buffer on the cursor plane */
    struct drm_mode_create_dumb cc = { .width = 64, .height = 64, .bpp = 32 };
    if (!drmIoctl(drm.fd, DRM_IOCTL_MODE_CREATE_DUMB, &cc))
    {
        struct drm_mode_map_dumb cm = { .handle = cc.handle };
        if (!drmIoctl(drm.fd, DRM_IOCTL_MODE_MAP_DUMB, &cm))
        {
            drm.cur_map = mmap(NULL, cc.size, PROT_READ | PROT_WRITE, MAP_SHARED, drm.fd, (off_t)cm.offset);
            if (drm.cur_map != MAP_FAILED)
            {
                drm.cur_handle = cc.handle;
                drm.cur_size = cc.size;
                memset(drm.cur_map, 0, cc.size);
                drm.cur_ok = drmModeSetCursor(drm.fd, drm.crtc, drm.cur_handle, 64, 64) == 0;
            }
        }
    }
    o->hw_cursor = drm.cur_ok;
    o->name = "drm";
    return 0;
}

static int open_fbdev(struct output *o)
{
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    fbfd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (fbfd < 0 || ioctl(fbfd, FBIOGET_VSCREENINFO, &v) || ioctl(fbfd, FBIOGET_FSCREENINFO, &f))
        return -1;
    if (v.bits_per_pixel != 32)
    {
        v.bits_per_pixel = 32;
        ioctl(fbfd, FBIOPUT_VSCREENINFO, &v);
        ioctl(fbfd, FBIOGET_VSCREENINFO, &v);
        ioctl(fbfd, FBIOGET_FSCREENINFO, &f);
        if (v.bits_per_pixel != 32)
            return -1;
    }
    fb_size = f.smem_len;
    o->scan = mmap(NULL, fb_size, PROT_READ | PROT_WRITE, MAP_SHARED, fbfd, 0);
    if (o->scan == MAP_FAILED)
        return -1;
    o->width = (int)v.xres;
    o->height = (int)v.yres;
    o->scan_stride = (int)(f.line_length / 4);
    o->hw_cursor = 0;
    o->name = "fbdev";
    return 0;
}

int out_open(struct output *o, const char *spec)
{
    memset(o, 0, sizeof(*o));
    if (spec && !strncmp(spec, "mem:", 4))
    {
        int w = 1280, h = 800;
        sscanf(spec + 4, "%dx%d", &w, &h);
        o->width = w;
        o->height = h;
        o->scan_stride = w;
        o->scan = calloc((size_t)w * h, 4);
        o->name = "mem";
        return o->scan ? 0 : -1;
    }
    if ((!spec || !strcmp(spec, "drm")) && open_drm(o) == 0)
        return 0;
    if ((!spec || !strcmp(spec, "fbdev")) && open_fbdev(o) == 0)
        return 0;
    return -1;
}

void out_flush(struct output *o, const uint32_t *shadow, int x, int y, int w, int h)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > o->width) w = o->width - x;
    if (y + h > o->height) h = o->height - y;
    if (w <= 0 || h <= 0 || shadow == o->scan)
        return;
    for (int r = 0; r < h; r++)
        memcpy(o->scan + (size_t)(y + r) * o->scan_stride + x, shadow + (size_t)(y + r) * o->width + x, (size_t)w * 4);
    if (drm.fd >= 0)
    {
        /* drivers that need to be told (virtual GPUs, PSR panels) */
        drmModeClip clip = { (unsigned short)x, (unsigned short)y, (unsigned short)(x + w), (unsigned short)(y + h) };
        drmModeDirtyFB(drm.fd, drm.fb_id, &clip, 1);
    }
}

void out_cursor_image(struct output *o, const uint32_t *argb, int w, int h, int hotx, int hoty)
{
    if (!drm.cur_ok)
        return;
    memset(drm.cur_map, 0, drm.cur_size);
    for (int y = 0; y < h && y < 64; y++)
        memcpy(drm.cur_map + y * 64, argb + y * w, (size_t)(w < 64 ? w : 64) * 4);
    drm.hotx = hotx;
    drm.hoty = hoty;
    drmModeSetCursor(drm.fd, drm.crtc, drm.cur_handle, 64, 64);
}

void out_cursor_move(struct output *o, int x, int y)
{
    if (drm.cur_ok)
        drmModeMoveCursor(drm.fd, drm.crtc, x - drm.hotx, y - drm.hoty);
}

void out_resume(struct output *o)
{
    if (drm.fd >= 0)
    {
        drmModeSetCrtc(drm.fd, drm.crtc, drm.fb_id, 0, 0, &drm.conn, 1, &drm.mode);
        if (drm.cur_ok)
            drmModeSetCursor(drm.fd, drm.crtc, drm.cur_handle, 64, 64);
    }
}

void out_close(struct output *o)
{
    if (drm.fd >= 0)
    {
        drmModeSetCursor(drm.fd, drm.crtc, 0, 0, 0);
        close(drm.fd);
        drm.fd = -1;
    }
    if (fbfd >= 0)
    {
        munmap(o->scan, fb_size);
        close(fbfd);
        fbfd = -1;
    }
}
