/*
 * AetherOS libaether — graphics and PSF2 bitmap fonts (see include/aether/graphics.h).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/graphics.h>
#include <aether/dos.h>

#include "font_internal.h"

#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

/* ------------------------------------------------------------------ UTF-8 */

uint32_t aeth_utf8_next(const char **sp, const char *end)
{
    const unsigned char *s = (const unsigned char *)*sp;
    uint32_t c = *s++;
    int extra = 0;
    if (c >= 0xF0 && c < 0xF8) { c &= 0x07; extra = 3; }
    else if (c >= 0xE0) { c &= 0x0F; extra = 2; }
    else if (c >= 0xC0) { c &= 0x1F; extra = 1; }
    else if (c >= 0x80) { *sp = (const char *)s; return 0xFFFD; }
    while (extra-- > 0)
    {
        if ((const char *)s >= end || (*s & 0xC0) != 0x80)
        {
            *sp = (const char *)s;
            return 0xFFFD;
        }
        c = (c << 6) | (*s++ & 0x3F);
    }
    *sp = (const char *)s;
    return c;
}

/* ------------------------------------------------------------------ fonts */

struct psf2
{
    uint32_t magic, version, headersize, flags, length, charsize, height, width;
};

static int cmp_u32(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

static struct AFont *open_psf(const char *path);

static struct AFont *open_font_wh(const char *path, int wpixels, int pixels);

struct AFont *aeth_open_font_size(const char *path, int pixels)
{
    return open_font_wh(path, 0, pixels);
}

static struct AFont *open_font_wh(const char *path, int wpixels, int pixels)
{
    char host[AETHER_PATH_MAX];
    unsigned char magic[4] = { 0 };

    if (path[0] != '/')
    {
        if (aeth_resolve(path, ARF_EXISTING, host, sizeof(host)) < 0)
            return NULL;
        path = host;
    }
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return NULL;
    ssize_t got = read(fd, magic, 4);
    close(fd);
    if (got < 4)
        return NULL;
    int outline = !memcmp(magic, "\0\1\0\0", 4) || !memcmp(magic, "OTTO", 4) ||
                  !memcmp(magic, "true", 4) || !memcmp(magic, "ttcf", 4);
    if (!outline)
        return open_psf(path);
    struct AFont *f = calloc(1, sizeof(*f));
    if (font_ft_open_wh(f, path, wpixels, pixels > 0 ? pixels : 13) < 0)
    {
        free(f);
        return NULL;
    }
    return f;
}

/* "name/size" as Amiga font names (topaz.font/8); "name/WxH" stretches (Topaz 8×16, as the
 * Amiga's tall pixels showed it); the size is ignored for bitmap fonts */
struct AFont *aeth_open_font(const char *spec)
{
    char name[AETHER_PATH_MAX];
    int size = 0, wsize = 0;
    snprintf(name, sizeof(name), "%s", spec);
    char *slash = strrchr(name, '/');
    if (slash && slash[1])
    {
        int a = 0, b = 0;
        char tail;
        if (sscanf(slash + 1, "%dx%d%c", &a, &b, &tail) == 2 && a > 0 && b > 0)
        {
            wsize = a;
            size = b;
            *slash = 0;
        }
        else if (strspn(slash + 1, "0123456789") == strlen(slash + 1))
        {
            size = atoi(slash + 1);
            *slash = 0;
        }
    }
    return open_font_wh(name, wsize, size);
}

static struct AFont *open_psf(const char *path)
{
    struct stat st;
    int fd;

    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0 || fstat(fd, &st) < 0 || st.st_size < (off_t)sizeof(struct psf2))
    {
        if (fd >= 0)
            close(fd);
        return NULL;
    }
    unsigned char *m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (m == MAP_FAILED)
        return NULL;
    struct psf2 h;
    int psf1 = 0;
    memcpy(&h, m, sizeof(h));
    if (m[0] == 0x36 && m[1] == 0x04)
    {
        /* PSF1: 8 pixels wide, 256 or 512 glyphs, 16-bit Unicode table */
        psf1 = 1;
        h.headersize = 4;
        h.length = (m[2] & 0x01) ? 512 : 256;
        h.flags = (m[2] & 0x02) ? 1 : 0;
        h.charsize = m[3];
        h.height = m[3];
        h.width = 8;
        h.magic = 0x864ab572;
    }
    if (h.magic != 0x864ab572 || h.headersize + (size_t)h.length * h.charsize > (size_t)st.st_size)
    {
        munmap(m, (size_t)st.st_size);
        return NULL;
    }
    struct AFont *f = calloc(1, sizeof(*f));
    f->width = (int)h.width;
    f->height = (int)h.height;
    f->size = (int)h.height;
    f->baseline = (int)h.height - (int)h.height / 5;
    f->glyphs = h.length;
    f->bytes_per_glyph = h.charsize;
    f->bitmaps = m + h.headersize;
    f->mapping = m;
    f->mapsize = (size_t)st.st_size;

    /* Unicode table: per glyph, UTF-8 code points up to 0xFF (0xFE starts sequences, skipped) */
    if (h.flags & 1)
    {
        const unsigned char *p = m + h.headersize + (size_t)h.length * h.charsize, *end = m + st.st_size;
        uint32_t cap = 1024, n = 0;
        uint32_t *pairs = malloc(cap * 2 * sizeof(uint32_t));
        for (uint32_t g = 0; g < h.length && p + 1 < end && psf1; g++)
        {
            int seq = 0;
            for (;;)
            {
                uint16_t u = (uint16_t)(p[0] | (p[1] << 8));
                p += 2;
                if (u == 0xFFFF || p + 1 >= end)
                    break;
                if (u == 0xFFFE) { seq = 1; continue; }
                if (seq)
                    continue;
                if (n == cap)
                {
                    cap *= 2;
                    pairs = realloc(pairs, cap * 2 * sizeof(uint32_t));
                }
                pairs[n * 2] = u;
                pairs[n * 2 + 1] = g;
                n++;
            }
        }
        for (uint32_t g = 0; g < h.length && p < end && !psf1; g++)
        {
            int seq = 0;
            while (p < end && *p != 0xFF)
            {
                if (*p == 0xFE) { seq = 1; p++; continue; }
                const char *q = (const char *)p;
                uint32_t cp = aeth_utf8_next(&q, (const char *)end);
                p = (const unsigned char *)q;
                if (seq)
                    continue;
                if (n == cap)
                {
                    cap *= 2;
                    pairs = realloc(pairs, cap * 2 * sizeof(uint32_t));
                }
                pairs[n * 2] = cp;
                pairs[n * 2 + 1] = g;
                n++;
            }
            p++;
        }
        qsort(pairs, n, 2 * sizeof(uint32_t), cmp_u32);
        f->map_cp = malloc(n * sizeof(uint32_t));
        f->map_glyph = malloc(n * sizeof(uint32_t));
        for (uint32_t i = 0; i < n; i++)
        {
            f->map_cp[i] = pairs[i * 2];
            f->map_glyph[i] = pairs[i * 2 + 1];
        }
        f->map_len = n;
        free(pairs);
    }
    return f;
}

void aeth_close_font(struct AFont *f)
{
    if (!f)
        return;
    if (f->outline)
    {
        font_ft_close(f);
        free(f);
        return;
    }
    munmap(f->mapping, f->mapsize);
    free(f->map_cp);
    free(f->map_glyph);
    free(f);
}

/* ENV:Sys/font.prefs: lines "system=topaz_unicode_ks13_regular.ttf/16", "screen=DejaVuSans.ttf/13"; names
 * without a volume are in FONTS: */
static struct AFont *prefs_font(const char *key, const char *fallback)
{
    char line[512], spec[600];
    struct AFont *f = NULL;
    char host[AETHER_PATH_MAX];
    FILE *fp = aeth_resolve("ENV:Sys/font.prefs", ARF_EXISTING, host, sizeof(host)) == 0 ? fopen(host, "r") : NULL;
    size_t kl = strlen(key);
    while (fp && !f && fgets(line, sizeof(line), fp))
    {
        line[strcspn(line, "\r\n")] = 0;
        if (strncasecmp(line, key, kl) || line[kl] != '=')
            continue;
        const char *v = line + kl + 1;
        while (isspace((unsigned char)*v))
            v++;
        if (strchr(v, ':') || v[0] == '/')
            snprintf(spec, sizeof(spec), "%s", v);
        else
            snprintf(spec, sizeof(spec), "FONTS:%s", v);
        f = aeth_open_font(spec);
    }
    if (fp)
        fclose(fp);
    if (!f)
        f = aeth_open_font(fallback);
    if (!f)
        f = aeth_open_font("FONTS:default.psf");
    return f;
}

struct AFont *aeth_default_font(void)
{
    static struct AFont *def;
    if (!def)
        def = prefs_font("system", "FONTS:topaz_unicode_ks13_regular.ttf/16");
    return def;
}

struct AFont *aeth_screen_font(void)
{
    static struct AFont *def;
    if (!def)
        def = prefs_font("screen", "FONTS:topaz_unicode_ks13_regular.ttf/16");
    return def;
}

static int glyph_of(struct AFont *f, uint32_t cp)
{
    if (f->outline)
        return -1;
    if (!f->map_len)
        return cp < f->glyphs ? (int)cp : -1;
    uint32_t lo = 0, hi = f->map_len;
    while (lo < hi)
    {
        uint32_t mid = (lo + hi) / 2;
        if (f->map_cp[mid] < cp) lo = mid + 1; else hi = mid;
    }
    if (lo < f->map_len && f->map_cp[lo] == cp)
        return (int)f->map_glyph[lo];
    return -1;
}

/* ------------------------------------------------------------------ drawing */

void aeth_init_rastport(struct ARastPort *rp, uint32_t *pixels, int w, int h, int stride)
{
    memset(rp, 0, sizeof(*rp));
    rp->pixels = pixels;
    rp->width = w;
    rp->height = h;
    rp->stride = stride;
    rp->cx1 = w;
    rp->cy1 = h;
    rp->apen = PEN_TEXT;
    rp->bpen = PEN_BACKGROUND;
    rp->font = aeth_default_font();
}

void aeth_set_clip(struct ARastPort *rp, int x0, int y0, int x1, int y1)
{
    rp->cx0 = x0 < 0 ? 0 : x0;
    rp->cy0 = y0 < 0 ? 0 : y0;
    rp->cx1 = x1 > rp->width ? rp->width : x1;
    rp->cy1 = y1 > rp->height ? rp->height : y1;
}

static inline void put(struct ARastPort *rp, int x, int y, uint32_t c)
{
    if (x >= rp->cx0 && y >= rp->cy0 && x < rp->cx1 && y < rp->cy1)
        rp->pixels[(size_t)y * rp->stride + x] = c;
}

void aeth_write_pixel(struct ARastPort *rp, int x, int y)
{
    put(rp, x, y, rp->apen);
}

void aeth_rect_fill(struct ARastPort *rp, int x0, int y0, int x1, int y1)
{
    if (x0 < rp->cx0) x0 = rp->cx0;
    if (y0 < rp->cy0) y0 = rp->cy0;
    if (x1 >= rp->cx1) x1 = rp->cx1 - 1;
    if (y1 >= rp->cy1) y1 = rp->cy1 - 1;
    for (int y = y0; y <= y1; y++)
    {
        uint32_t *row = rp->pixels + (size_t)y * rp->stride;
        for (int x = x0; x <= x1; x++)
            row[x] = rp->apen;
    }
}

void aeth_draw(struct ARastPort *rp, int x1, int y1)
{
    int x0 = rp->x, y0 = rp->y;
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;)
    {
        put(rp, x0, y0, rp->apen);
        if (x0 == x1 && y0 == y1)
            break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
    rp->x = x1;
    rp->y = y1;
}

void aeth_bevel(struct ARastPort *rp, int x, int y, int w, int h, int recessed)
{
    uint32_t save = rp->apen;
    rp->apen = recessed ? PEN_SHADOW : PEN_SHINE;
    aeth_move(rp, x, y + h - 1); aeth_draw(rp, x, y); aeth_draw(rp, x + w - 1, y);
    rp->apen = recessed ? PEN_SHINE : PEN_SHADOW;
    aeth_draw(rp, x + w - 1, y + h - 1); aeth_draw(rp, x + 1, y + h - 1);
    rp->apen = save;
}

int aeth_text_length(struct AFont *f, const char *s, int n)
{
    if (n < 0)
        n = (int)strlen(s);
    if (f && f->outline)
        return font_ft_length(f, s, n);
    const char *end = s + n;
    int count = 0;
    while (s < end)
    {
        aeth_utf8_next(&s, end);
        count++;
    }
    return count * (f ? f->width : 8);
}

void aeth_text(struct ARastPort *rp, const char *s, int n)
{
    struct AFont *f = rp->font;
    if (n < 0)
        n = (int)strlen(s);
    if (f && f->outline)
    {
        font_ft_text(rp, s, n);
        return;
    }
    const char *end = s + n;
    int top = rp->y - (f ? f->baseline : 7);

    while (s < end)
    {
        uint32_t cp = aeth_utf8_next(&s, end);
        if (!f)
        {
            /* no font: a box per character, so something shows */
            uint32_t save = rp->apen;
            for (int i = 0; i < 6; i++) { put(rp, rp->x + i, top + 1, save); put(rp, rp->x + i, top + 7, save); }
            rp->x += 8;
            continue;
        }
        int g = glyph_of(f, cp);
        if (g < 0)
            g = glyph_of(f, '?');
        const unsigned char *bm = g >= 0 ? f->bitmaps + (size_t)g * f->bytes_per_glyph : NULL;
        int rowbytes = (f->width + 7) / 8;
        for (int yy = 0; yy < f->height; yy++)
            for (int xx = 0; xx < f->width; xx++)
            {
                int on = bm && (bm[yy * rowbytes + xx / 8] & (0x80 >> (xx % 8)));
                if (on)
                    put(rp, rp->x + xx, top + yy, rp->apen);
                else if (rp->jam2)
                    put(rp, rp->x + xx, top + yy, rp->bpen);
            }
        rp->x += f->width;
    }
}

void aeth_blit(struct ARastPort *dst, int dx, int dy, const uint32_t *src, int sstride, int sx, int sy, int w, int h)
{
    /* clip against the destination */
    if (dx < dst->cx0) { sx += dst->cx0 - dx; w -= dst->cx0 - dx; dx = dst->cx0; }
    if (dy < dst->cy0) { sy += dst->cy0 - dy; h -= dst->cy0 - dy; dy = dst->cy0; }
    if (dx + w > dst->cx1) w = dst->cx1 - dx;
    if (dy + h > dst->cy1) h = dst->cy1 - dy;
    if (w <= 0 || h <= 0)
        return;
    for (int y = 0; y < h; y++)
        memcpy(dst->pixels + (size_t)(dy + y) * dst->stride + dx, src + (size_t)(sy + y) * sstride + sx,
               (size_t)w * sizeof(uint32_t));
}
