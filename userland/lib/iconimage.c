/* AetherOS libaether — icon pictures, DualPNG (see aether/iconimage.h). SPDX-License-Identifier: LicenseRef-LCL-1.5 */
#define _GNU_SOURCE
#include <aether/amigaicon.h>
#include <aether/appimage.h>
#include <aether/graphics.h>
#include <aether/iconimage.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#endif
#include "../third_party/stb/stb_image.h"

#define GLOW 3          /* room round the picture for the selected image's glow */

void aeth_icon_free(struct aeth_iconimg *ic)
{
    free(ic->img[0]);
    free(ic->img[1]);
    memset(ic, 0, sizeof(*ic));
}

/* RGBA (sw×sh) → ARGB scaled to dw×dh by area averaging with premultiplied alpha, at (ox, oy) in a
 * tw-wide canvas */
static void scale_into(const unsigned char *src, int sw, int sh, uint32_t *dst, int tw, int ox, int oy, int dw, int dh)
{
    for (int y = 0; y < dh; y++)
    {
        int y0 = y * sh / dh, y1 = (y + 1) * sh / dh;
        if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < dw; x++)
        {
            int x0 = x * sw / dw, x1 = (x + 1) * sw / dw;
            if (x1 <= x0) x1 = x0 + 1;
            unsigned long r = 0, g = 0, b = 0, a = 0, n = 0;
            for (int yy = y0; yy < y1 && yy < sh; yy++)
                for (int xx = x0; xx < x1 && xx < sw; xx++)
                {
                    const unsigned char *p = src + ((size_t)yy * (size_t)sw + (size_t)xx) * 4;
                    r += (unsigned long)p[0] * p[3];
                    g += (unsigned long)p[1] * p[3];
                    b += (unsigned long)p[2] * p[3];
                    a += p[3];
                    n++;
                }
            uint32_t px = 0;
            if (a)
                px = (uint32_t)(a / n) << 24 | (uint32_t)(r / a) << 16 | (uint32_t)(g / a) << 8 | (uint32_t)(b / a);
            dst[(size_t)(oy + y) * (size_t)tw + (size_t)(ox + x)] = px;
        }
    }
}

/* The selected look made from the normal image, as 3.2's GlowIcons behave: the picture darkened by
 * about 30 %, ringed by a glow — in AetherOS's colours a line of ember, then safelight, fading. */
static const uint32_t glow_rgb[GLOW + 1] = { 0, 0xE05D44, 0xC84630, 0x8A2E20 };
static const uint32_t glow_a[GLOW + 1] = { 0, 255, 220, 110 };

static uint32_t *make_selected(const uint32_t *img, int w, int h)
{
    uint32_t *s = malloc((size_t)w * (size_t)h * 4);
    if (!s)
        return NULL;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
        {
            uint32_t p = img[y * w + x], a = p >> 24;
            /* the nearest opaque pixel within GLOW (a round glow, not a square one) */
            int best = GLOW + 1;
            for (int dy = -GLOW; dy <= GLOW; dy++)
                for (int dx = -GLOW; dx <= GLOW; dx++)
                {
                    int xx = x + dx, yy = y + dy;
                    if (xx < 0 || yy < 0 || xx >= w || yy >= h || (img[yy * w + xx] >> 24) < 128)
                        continue;
                    int d2 = dx * dx + dy * dy, d = d2 <= 1 ? 1 : d2 <= 5 ? 2 : d2 <= 10 ? 3 : GLOW + 1;
                    if (d < best)
                        best = d;
                }
            uint32_t ga = best <= GLOW ? glow_a[best] : 0, gc = best <= GLOW ? glow_rgb[best] : 0;
            uint32_t gr = (gc >> 16) & 255, gg = (gc >> 8) & 255, gb = gc & 255;
            /* darker by about 30 %, so that the glow stands out */
            uint32_t r = ((p >> 16) & 255) * 7 / 10, g = ((p >> 8) & 255) * 7 / 10, b = (p & 255) * 7 / 10;
            /* the picture over the glow */
            uint32_t oa = a + ga * (255 - a) / 255;
            if (!oa)
            {
                s[y * w + x] = 0;
                continue;
            }
            uint32_t orr = (r * a + gr * ga * (255 - a) / 255) / oa;
            uint32_t og = (g * a + gg * ga * (255 - a) / 255) / oa;
            uint32_t ob = (b * a + gb * ga * (255 - a) / 255) / oa;
            s[y * w + x] = oa << 24 | (orr > 255 ? 255 : orr) << 16 | (og > 255 ? 255 : og) << 8 | (ob > 255 ? 255 : ob);
        }
    return s;
}

/* decode one picture into a box_w×box_h canvas (centred, GLOW pixels of room) */
static uint32_t *decode_fit(const unsigned char *data, size_t len, int box_w, int box_h)
{
    int sw, sh, n;
    unsigned char *rgba = stbi_load_from_memory(data, (int)len, &sw, &sh, &n, 4);
    if (!rgba)
        return NULL;
    int aw = box_w - 2 * GLOW, ah = box_h - 2 * GLOW, dw = sw, dh = sh;
    if (dw > aw || dh > ah)
    {
        /* down to fit, keeping the shape */
        if ((long)sw * ah > (long)sh * aw)
        {
            dw = aw;
            dh = (int)((long)sh * aw / sw);
        }
        else
        {
            dh = ah;
            dw = (int)((long)sw * ah / sh);
        }
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
    }
    uint32_t *c = calloc((size_t)box_w * (size_t)box_h, 4);
    if (c)
        scale_into(rgba, sw, sh, c, box_w, (box_w - dw) / 2, (box_h - dh) / 2, dw, dh);
    stbi_image_free(rgba);
    return c;
}

int aeth_icon_from_data(const unsigned char *data, size_t len, int box_w, int box_h, struct aeth_iconimg *out)
{
    memset(out, 0, sizeof(*out));
    out->img[0] = decode_fit(data, len, box_w, box_h);
    if (!out->img[0])
        return -1;
    out->w = box_w;
    out->h = box_h;
    out->img[1] = make_selected(out->img[0], box_w, box_h);
    if (!out->img[1])
    {
        aeth_icon_free(out);
        return -1;
    }
    return 0;
}

static const unsigned char png_sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };

/* the length of the PNG at d (to the end of its IEND chunk), 0 if it is not a whole PNG */
static size_t png_length(const unsigned char *d, size_t n)
{
    if (n < 8 || memcmp(d, png_sig, 8))
        return 0;
    size_t p = 8;
    while (p + 12 <= n)
    {
        size_t len = (size_t)d[p] << 24 | (size_t)d[p + 1] << 16 | (size_t)d[p + 2] << 8 | d[p + 3];
        if (len > n - p - 12)
            return 0;
        int iend = !memcmp(d + p + 4, "IEND", 4);
        p += 12 + len;
        if (iend)
            return p;
    }
    return 0;
}

/* an Amiga picture into a box_w×box_h canvas: centred; scaled down (nearest pixel, as icons are
 * drawn crisp) only when bigger than the box */
static uint32_t *fit_amiga(const struct aeth_icon_image *im, int box_w, int box_h)
{
    uint32_t *c = calloc((size_t)box_w * (size_t)box_h, 4);
    if (!c)
        return NULL;
    int dw = im->w, dh = im->h;
    if (dw > box_w || dh > box_h)
    {
        if ((long)im->w * box_h > (long)im->h * box_w)
        {
            dw = box_w;
            dh = (int)((long)im->h * box_w / im->w);
        }
        else
        {
            dh = box_h;
            dw = (int)((long)im->w * box_h / im->h);
        }
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
    }
    int ox = (box_w - dw) / 2, oy = (box_h - dh) / 2;
    for (int y = 0; y < dh; y++)
        for (int x = 0; x < dw; x++)
            c[(oy + y) * box_w + ox + x] = im->argb[(y * im->h / dh) * im->w + x * im->w / dw];
    return c;
}

/* the classic "complement" highlight: every pen XOR 3, the whole box (as Intuition draws it) */
static uint32_t *complement_img(const uint32_t *img, int w, int h)
{
    uint32_t *c = malloc((size_t)w * (size_t)h * 4);
    if (!c)
        return NULL;
    for (int i = 0; i < w * h; i++)
    {
        int pen = 0;
        if (img[i] >> 24)
            for (int k = 1; k < 4; k++)
                if ((img[i] & 0xFFFFFF) == aeth_wb_pens[k])
                    pen = k;
        c[i] = 0xFF000000u | aeth_wb_pens[pen ^ 3];
    }
    return c;
}

int aeth_icon_from_diskobject(const struct aeth_diskobject *d, int box_w, int box_h, struct aeth_iconimg *out)
{
    memset(out, 0, sizeof(*out));
    /* GlowIcons first (they are what 3.5+ shows), else the classic planar images */
    const struct aeth_icon_image *im = d->glow[0].argb ? d->glow : d->classic;
    if (!im[0].argb)
        return -1;
    if (box_w <= 0 || box_h <= 0)
    {
        /* its own size, as Workbench draws icons (room for a glow made here) */
        int made_glow = !im[1].argb && im == d->glow;
        box_w = im[0].w + (made_glow ? 2 * GLOW : 0);
        box_h = im[0].h + (made_glow ? 2 * GLOW : 0);
        if (box_w > 256) box_w = 256;
        if (box_h > 256) box_h = 256;
    }
    out->w = box_w;
    out->h = box_h;
    out->img[0] = fit_amiga(&im[0], box_w, box_h);
    if (!out->img[0])
        return -1;
    if (im[1].argb)
    {
        out->img[1] = fit_amiga(&im[1], box_w, box_h);
        out->real_selected = 1;
    }
    else if (im == d->classic && d->highlight == HL_COMPLEMENT)
    {
        /* complement covers the image's own rectangle only */
        struct aeth_icon_image tmp = im[0];
        tmp.argb = complement_img(im[0].argb, im[0].w, im[0].h);
        if (tmp.argb)
            out->img[1] = fit_amiga(&tmp, box_w, box_h);
        free(tmp.argb);
    }
    else if (im == d->classic && d->highlight != HL_COMPLEMENT)
    {
        out->img[1] = malloc((size_t)box_w * (size_t)box_h * 4);
        if (out->img[1])
            memcpy(out->img[1], out->img[0], (size_t)box_w * (size_t)box_h * 4);
    }
    else
    {
        /* a GlowIcon with one image: the glow made here, kept to the icon's colours */
        uint32_t *g = make_selected(out->img[0], box_w, box_h);
        out->img[1] = g ? aeth_icon_to_glow(g, box_w, box_h, PEN_BACKGROUND) : NULL;
        free(g);
    }
    if (!out->img[1])
    {
        aeth_icon_free(out);
        return -1;
    }
    return 0;
}

int aeth_icon_from_info(const char *infopath, int box_w, int box_h, struct aeth_iconimg *out)
{
    memset(out, 0, sizeof(*out));
    FILE *f = fopen(infopath, "rb");
    if (!f)
        return -1;
    unsigned char *d = NULL;
    size_t n = 0, cap = 0;
    for (;;)
    {
        if (n == cap)
        {
            if (cap >= (16u << 20))
                break;
            cap = cap ? cap * 2 : 65536;
            unsigned char *nd = realloc(d, cap);
            if (!nd)
                break;
            d = nd;
        }
        size_t r = fread(d + n, 1, cap - n, f);
        if (!r)
            break;
        n += r;
    }
    fclose(f);
    int rc = -1;
    size_t first = d ? png_length(d, n) : 0;
    if (first && (box_w <= 0 || box_h <= 0))
    {
        /* its own size: the PNG's, with room for a glow, up to 256 */
        int pw = 0, ph = 0, comp;
        if (stbi_info_from_memory(d, (int)first, &pw, &ph, &comp))
        {
            box_w = pw + 2 * GLOW;
            box_h = ph + 2 * GLOW;
        }
        if (box_w <= 2 * GLOW || box_w > 256) box_w = 256;
        if (box_h <= 2 * GLOW || box_h > 256) box_h = 256;
    }
    if (first)
    {
        /* PNG icons (OS4, DualPNG): a second PNG after the first is the selected image */
        out->img[0] = decode_fit(d, first, box_w, box_h);
        if (out->img[0])
        {
            out->w = box_w;
            out->h = box_h;
            size_t second = png_length(d + first, n - first);
            if (second)
                out->img[1] = decode_fit(d + first, second, box_w, box_h);
            out->real_selected = out->img[1] != NULL;
            if (!out->img[1])
                out->img[1] = make_selected(out->img[0], box_w, box_h);
            rc = out->img[1] ? 0 : -1;
        }
    }
    else if (d)
    {
        /* the Amiga's own: DiskObject with GlowIcons or classic images */
        struct aeth_diskobject dob;
        if (aeth_diskobject_parse(d, n, &dob) == 0)
        {
            rc = aeth_icon_from_diskobject(&dob, box_w, box_h, out);
            aeth_diskobject_free(&dob);
        }
    }
    free(d);
    if (rc)
        aeth_icon_free(out);
    return rc;
}

int aeth_icon_from_appimage(const char *path, int box_w, int box_h, struct aeth_iconimg *out)
{
    unsigned char *d = NULL;
    size_t n = 0;
    const char *kind = "";
    memset(out, 0, sizeof(*out));
    if (aeth_appimage_icon(path, &d, &n, &kind))
        return -1;
    int rc = strcmp(kind, "png") ? -1 : aeth_icon_from_data(d, n, box_w, box_h, out);
    free(d);
    /* shown as a GlowIcon would be: up to 256 colours, one transparent pen */
    for (int i = 0; !rc && i < 2; i++)
    {
        uint32_t *g = aeth_icon_to_glow(out->img[i], out->w, out->h, PEN_BACKGROUND);
        if (!g)
        {
            aeth_icon_free(out);
            return -1;
        }
        free(out->img[i]);
        out->img[i] = g;
    }
    return rc;
}

/* ------------------------------------------------------------------ writing DualPNG */

static void put32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16); p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v;
}

static int chunk(FILE *f, const char *type, const unsigned char *data, uint32_t len)
{
    unsigned char h[8];
    put32(h, len);
    memcpy(h + 4, type, 4);
    uLong crc = crc32(0, (const Bytef *)type, 4);
    if (len)
        crc = crc32(crc, data, len);
    unsigned char c[4];
    put32(c, (uint32_t)crc);
    return fwrite(h, 1, 8, f) == 8 && (!len || fwrite(data, 1, len, f) == len) && fwrite(c, 1, 4, f) == 4 ? 0 : -1;
}

static int write_png(FILE *f, const uint32_t *img, int w, int h)
{
    size_t raw_len = (size_t)h * ((size_t)w * 4 + 1);
    unsigned char *raw = malloc(raw_len);
    uLongf zlen = compressBound((uLong)raw_len);
    unsigned char *z = malloc(zlen);
    int rc = -1;
    if (raw && z)
    {
        for (int y = 0; y < h; y++)
        {
            unsigned char *r = raw + (size_t)y * ((size_t)w * 4 + 1);
            *r++ = 0;
            for (int x = 0; x < w; x++)
            {
                uint32_t p = img[y * w + x];
                *r++ = (unsigned char)(p >> 16);
                *r++ = (unsigned char)(p >> 8);
                *r++ = (unsigned char)p;
                *r++ = (unsigned char)(p >> 24);
            }
        }
        unsigned char ihdr[13];
        put32(ihdr, (uint32_t)w);
        put32(ihdr + 4, (uint32_t)h);
        ihdr[8] = 8; ihdr[9] = 6; ihdr[10] = ihdr[11] = ihdr[12] = 0;
        if (compress2(z, &zlen, raw, (uLong)raw_len, 9) == Z_OK && fwrite(png_sig, 1, 8, f) == 8 &&
            !chunk(f, "IHDR", ihdr, 13) && !chunk(f, "IDAT", z, (uint32_t)zlen) && !chunk(f, "IEND", NULL, 0))
            rc = 0;
    }
    free(raw);
    free(z);
    return rc;
}

int aeth_icon_write_info(const char *infopath, const uint32_t *normal, const uint32_t *selected, int w, int h)
{
    char tmp[4200];
    snprintf(tmp, sizeof(tmp), "%s.new", infopath);
    FILE *f = fopen(tmp, "wb");
    if (!f)
        return -errno;
    int rc = write_png(f, normal, w, h);
    if (!rc && selected)
        rc = write_png(f, selected, w, h);
    if (fclose(f))
        rc = -1;
    if (rc || rename(tmp, infopath))
    {
        int e = errno ? -errno : -EIO;
        unlink(tmp);
        return e;
    }
    return 0;
}

void aeth_icon_draw(struct ARastPort *rp, const struct aeth_iconimg *ic, int sel, int x, int y)
{
    const uint32_t *img = ic->img[sel ? 1 : 0];
    if (!img)
        return;
    for (int j = 0; j < ic->h; j++)
    {
        int py = y + j;
        if (py < rp->cy0 || py >= rp->cy1)
            continue;
        uint32_t *row = rp->pixels + (size_t)py * (size_t)rp->stride;
        for (int i = 0; i < ic->w; i++)
        {
            int px = x + i;
            if (px < rp->cx0 || px >= rp->cx1)
                continue;
            uint32_t s = img[j * ic->w + i], a = s >> 24;
            if (!a)
                continue;
            if (a == 255)
            {
                row[px] = s & 0xFFFFFF;
                continue;
            }
            uint32_t d = row[px];
            uint32_t r = (((s >> 16) & 255) * a + ((d >> 16) & 255) * (255 - a)) / 255;
            uint32_t g = (((s >> 8) & 255) * a + ((d >> 8) & 255) * (255 - a)) / 255;
            uint32_t b = ((s & 255) * a + (d & 255) * (255 - a)) / 255;
            row[px] = r << 16 | g << 8 | b;
        }
    }
}

uint32_t *aeth_png_decode(const unsigned char *data, size_t len, int *w, int *h)
{
    int n;
    unsigned char *rgba = stbi_load_from_memory(data, (int)len, w, h, &n, 4);
    if (!rgba)
        return NULL;
    size_t count = (size_t)*w * (size_t)*h;
    uint32_t *o = malloc(count * 4);
    if (o)
        for (size_t i = 0; i < count; i++)
        {
            const unsigned char *p = rgba + i * 4;
            o[i] = (uint32_t)p[3] << 24 | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
        }
    stbi_image_free(rgba);
    return o;
}

uint32_t *aeth_icon_make_selected(const uint32_t *img, int w, int h)
{
    return make_selected(img, w, h);
}
