/*
 * AetherOS libaether — Amiga .info icons: DiskObject, classic planar images, GlowIcons
 * (see aether/amigaicon.h). Written from the published structure layouts (workbench.h,
 * intuition.h) and the OS 3.5 icon format description.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/amigaicon.h>
#include <aether/graphics.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define WB_DISKMAGIC    0xE310
#define WB_DISKVERSION  1
#define WB_DISKREVISION 1
#define GADGIMAGE       0x0004
#define DOB_SIZE        78
#define DD_SIZE         56
#define IMG_SIZE        20

/* the Workbench's first pens, as classic icons use them (on the Amiga they take the screen's
 * colours): background, dark, light, fill; then MagicWB's four, in warm darkroom tones */
const uint32_t aeth_wb_pens[8] = { PEN_BACKGROUND, PEN_SHADOW, PEN_PAPER, PEN_FILL,
                                   0x6A6260, 0x4A4442, 0xA89888, 0xD89080 };

/* ------------------------------------------------------------------ reading */

struct rd { const unsigned char *d; size_t n, p; int bad; };

static uint32_t g8(struct rd *r) { if (r->p + 1 > r->n) { r->bad = 1; return 0; } return r->d[r->p++]; }
static uint32_t g16(struct rd *r) { uint32_t a = g8(r); return a << 8 | g8(r); }
static uint32_t g32(struct rd *r) { uint32_t a = g16(r); return a << 16 | g16(r); }

static char *gstr(struct rd *r)
{
    uint32_t len = g32(r);
    if (r->bad || len > 65536 || r->p + len > r->n)
    {
        r->bad = 1;
        return NULL;
    }
    char *s = malloc(len + 1);
    if (!s)
    {
        r->bad = 1;
        return NULL;
    }
    memcpy(s, r->d + r->p, len);
    s[len] = 0;
    r->p += len;
    return s;
}

/* a classic Image and its planes */
static int read_image(struct rd *r, struct aeth_icon_image *img)
{
    g16(r); g16(r);                         /* LeftEdge, TopEdge */
    int w = (int16_t)g16(r), h = (int16_t)g16(r), depth = (int16_t)g16(r);
    uint32_t data = g32(r);
    uint32_t pick = g8(r), onoff = g8(r);
    g32(r);                                 /* NextImage */
    if (r->bad || w <= 0 || h <= 0 || w > 1024 || h > 1024 || depth < 0 || depth > 8)
        return -1;
    size_t row = (size_t)((w + 15) / 16) * 2, plane = row * (size_t)h;
    int stored = data ? depth : 0;
    if (r->p + plane * (size_t)stored > r->n)
        return -1;
    img->w = w;
    img->h = h;
    img->argb = malloc((size_t)w * (size_t)h * 4);
    if (!img->argb)
        return -1;
    const unsigned char *pl = r->d + r->p;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
        {
            unsigned v = 0;
            int k = 0;
            for (int b = 0; b < depth && b < 8; b++)
            {
                unsigned bit;
                if (pick & (1u << b))
                {
                    const unsigned char *p = pl + (size_t)k++ * plane + (size_t)y * row;
                    bit = (p[x >> 3] >> (7 - (x & 7))) & 1;
                }
                else
                    bit = (onoff >> b) & 1;
                v |= bit << b;
            }
            /* pen 0 is the background: transparent */
            img->argb[y * w + x] = v ? 0xFF000000u | aeth_wb_pens[v & 7] : 0;
        }
    r->p += plane * (size_t)stored;
    return 0;
}

/* GlowIcons' bit stream: values of `bits` bits, most significant first */
struct bits { const unsigned char *d; size_t n, bit; };
static int getbits(struct bits *b, int count, unsigned *out)
{
    unsigned v = 0;
    for (int i = 0; i < count; i++)
    {
        size_t byte = b->bit >> 3;
        if (byte >= b->n)
            return -1;
        v = v << 1 | ((b->d[byte] >> (7 - (b->bit & 7))) & 1);
        b->bit++;
    }
    *out = v;
    return 0;
}

/* RLE: a control byte; 0..127 = that many + 1 values follow, 129..255 = the next value 257 - c times */
static int unrle(const unsigned char *src, size_t n, int depth, unsigned char *dst, size_t count)
{
    struct bits b = { src, n, 0 };
    size_t o = 0;
    while (o < count)
    {
        unsigned c, v;
        if (getbits(&b, 8, &c))
            return -1;
        if (c < 128)
        {
            for (unsigned i = 0; i <= c && o < count; i++)
            {
                if (getbits(&b, depth, &v))
                    return -1;
                dst[o++] = (unsigned char)v;
            }
        }
        else if (c > 128)
        {
            if (getbits(&b, depth, &v))
                return -1;
            for (unsigned i = 0; i < 257 - c && o < count; i++)
                dst[o++] = (unsigned char)v;
        }
    }
    return 0;
}

static int read_glow(const unsigned char *d, size_t n, struct aeth_diskobject *dob)
{
    /* find FORM....ICON after the DiskObject */
    size_t p = 0;
    while (p + 12 <= n && !(memcmp(d + p, "FORM", 4) == 0 && memcmp(d + p + 8, "ICON", 4) == 0))
        p++;
    if (p + 12 > n)
        return -1;
    size_t end = p + 8 + ((size_t)d[p + 4] << 24 | (size_t)d[p + 5] << 16 | (size_t)d[p + 6] << 8 | d[p + 7]);
    if (end > n)
        end = n;
    p += 12;
    int w = 0, h = 0, nimg = 0;
    uint32_t pal[256];
    int have_pal = 0;
    while (p + 8 <= end && nimg < 2)
    {
        size_t len = (size_t)d[p + 4] << 24 | (size_t)d[p + 5] << 16 | (size_t)d[p + 6] << 8 | d[p + 7];
        const unsigned char *c = d + p + 8;
        if (p + 8 + len > end)
            break;
        if (!memcmp(d + p, "FACE", 4) && len >= 6)
        {
            w = c[0] + 1;
            h = c[1] + 1;
            dob->glow_frameless = c[2] & 1;
        }
        else if (!memcmp(d + p, "IMAG", 4) && len >= 10 && w && h)
        {
            unsigned trans = c[0], ncol = c[1] + 1u, flags = c[2], ifmt = c[3], pfmt = c[4], depth = c[5];
            size_t isz = ((size_t)c[6] << 8 | c[7]) + 1, psz = ((size_t)c[8] << 8 | c[9]) + 1;
            const unsigned char *idata = c + 10, *pdata = idata + isz;
            if (10 + isz > len || depth < 1 || depth > 8)
                break;
            if (flags & 2)
            {
                if (10 + isz + psz > len)
                    break;
                unsigned char raw[768];
                if (pfmt == 1)
                {
                    if (unrle(pdata, psz, 8, raw, ncol * 3))
                        break;
                }
                else
                {
                    if (psz < ncol * 3)
                        break;
                    memcpy(raw, pdata, ncol * 3);
                }
                for (unsigned i = 0; i < ncol; i++)
                    pal[i] = (uint32_t)raw[i * 3] << 16 | (uint32_t)raw[i * 3 + 1] << 8 | raw[i * 3 + 2];
                for (unsigned i = ncol; i < 256; i++)
                    pal[i] = 0;
                have_pal = 1;
            }
            if (!have_pal)
                break;
            size_t count = (size_t)w * (size_t)h;
            unsigned char *idx = malloc(count);
            uint32_t *img = malloc(count * 4);
            int ok = idx && img;
            if (ok)
            {
                if (ifmt == 1)
                    ok = unrle(idata, isz, (int)depth, idx, count) == 0;
                else
                {
                    ok = isz >= count;
                    if (ok)
                        memcpy(idx, idata, count);
                }
            }
            if (ok)
            {
                for (size_t i = 0; i < count; i++)
                    img[i] = ((flags & 1) && idx[i] == trans) ? 0 : 0xFF000000u | pal[idx[i]];
                dob->glow[nimg].w = w;
                dob->glow[nimg].h = h;
                dob->glow[nimg].argb = img;
                nimg++;
            }
            else
                free(img);
            free(idx);
        }
        p += 8 + len + (len & 1);
    }
    return nimg ? 0 : -1;
}

int aeth_diskobject_parse(const unsigned char *data, size_t len, struct aeth_diskobject *dob)
{
    memset(dob, 0, sizeof(*dob));
    dob->x = dob->y = NO_ICON_POSITION;
    struct rd r = { data, len, 0, 0 };
    if (len < DOB_SIZE || g16(&r) != WB_DISKMAGIC || g16(&r) != WB_DISKVERSION)
        return -1;
    g32(&r);                                /* NextGadget */
    g16(&r); g16(&r); g16(&r); g16(&r);     /* LeftEdge, TopEdge, Width, Height */
    uint32_t gflags = g16(&r);
    g16(&r); g16(&r);                       /* Activation, GadgetType */
    uint32_t render = g32(&r), select = g32(&r);
    g32(&r); g32(&r); g32(&r); g16(&r);     /* GadgetText, MutualExclude, SpecialInfo, GadgetID */
    uint32_t userdata = g32(&r);
    dob->type = (int)g8(&r);
    g8(&r);
    uint32_t deftool = g32(&r), tooltypes = g32(&r);
    dob->x = (int32_t)g32(&r);
    dob->y = (int32_t)g32(&r);
    uint32_t drawer = g32(&r), toolwin = g32(&r);
    dob->stack = (int32_t)g32(&r);
    dob->highlight = (int)(gflags & 3);
    if (drawer)
    {
        dob->has_drawer = 1;
        dob->dw_left = (int16_t)g16(&r);
        dob->dw_top = (int16_t)g16(&r);
        dob->dw_width = (int16_t)g16(&r);
        dob->dw_height = (int16_t)g16(&r);
        r.p += DD_SIZE - 8;
    }
    if (render && read_image(&r, &dob->classic[0]))
        goto bad;
    if (select && read_image(&r, &dob->classic[1]))
        goto bad;
    if (deftool && !(dob->default_tool = gstr(&r)))
        goto bad;
    if (tooltypes)
    {
        uint32_t cnt = g32(&r) / 4;
        if (r.bad || cnt == 0 || cnt > 4096)
            goto bad;
        dob->tooltypes = calloc(cnt, sizeof(char *));
        if (!dob->tooltypes)
            goto bad;
        for (uint32_t i = 0; i + 1 < cnt; i++)
            if (!(dob->tooltypes[i] = gstr(&r)))
                goto bad;
    }
    if (toolwin)
        free(gstr(&r));
    if (drawer && (userdata & 0xff) == WB_DISKREVISION && r.p + 6 <= len)
    {
        dob->dd_flags = g32(&r);
        dob->dd_viewmodes = (uint16_t)g16(&r);
    }
    if (r.bad)
        goto bad;
    read_glow(data + r.p, len - r.p, dob);
    return 0;
bad:
    aeth_diskobject_free(dob);
    return -1;
}

int aeth_diskobject_read(const char *path, struct aeth_diskobject *dob)
{
    memset(dob, 0, sizeof(*dob));
    FILE *f = fopen(path, "rb");
    if (!f)
        return -1;
    unsigned char *d = NULL;
    size_t n = 0, cap = 0;
    for (;;)
    {
        if (n == cap)
        {
            if (cap >= (4u << 20))
                break;
            cap = cap ? cap * 2 : 16384;
            unsigned char *nd = realloc(d, cap);
            if (!nd)
                break;
            d = nd;
        }
        size_t got = fread(d + n, 1, cap - n, f);
        if (!got)
            break;
        n += got;
    }
    fclose(f);
    int rc = d ? aeth_diskobject_parse(d, n, dob) : -1;
    free(d);
    return rc;
}

void aeth_diskobject_free(struct aeth_diskobject *dob)
{
    free(dob->default_tool);
    if (dob->tooltypes)
        for (char **t = dob->tooltypes; *t; t++)
            free(*t);
    free(dob->tooltypes);
    for (int i = 0; i < 2; i++)
    {
        free(dob->classic[i].argb);
        free(dob->glow[i].argb);
    }
    memset(dob, 0, sizeof(*dob));
    dob->x = dob->y = NO_ICON_POSITION;
}

const char *aeth_diskobject_tooltype(const struct aeth_diskobject *dob, const char *name)
{
    size_t n = strlen(name);
    if (!dob->tooltypes)
        return NULL;
    for (char **t = dob->tooltypes; *t; t++)
    {
        const char *s = *t;
        if (*s == '(')
            continue;                        /* "(DONOTWAIT)": switched off */
        if (!strncasecmp(s, name, n) && (s[n] == '=' || s[n] == 0))
            return s[n] == '=' ? s + n + 1 : "";
    }
    return NULL;
}

/* ------------------------------------------------------------------ colours */

struct box { int lo, hi; };

static int cmp_ch;
static int cmp_col(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    int s = 16 - cmp_ch * 8;
    return (int)((x >> s) & 255) - (int)((y >> s) & 255);
}

/* median cut: up to max colours for the pixel colours in cols (sorted in place); out = palette */
static int median_cut(uint32_t *cols, int n, int max, uint32_t *out)
{
    struct box boxes[256];
    int nb = 1;
    boxes[0].lo = 0;
    boxes[0].hi = n;
    while (nb < max)
    {
        /* split the box with the widest channel range */
        int best = -1, bch = 0, brange = 0;
        for (int i = 0; i < nb; i++)
        {
            if (boxes[i].hi - boxes[i].lo < 2)
                continue;
            for (int ch = 0; ch < 3; ch++)
            {
                int s = 16 - ch * 8, lo = 255, hi = 0;
                for (int k = boxes[i].lo; k < boxes[i].hi; k++)
                {
                    int v = (int)((cols[k] >> s) & 255);
                    if (v < lo) lo = v;
                    if (v > hi) hi = v;
                }
                if (hi - lo > brange)
                {
                    brange = hi - lo;
                    best = i;
                    bch = ch;
                }
            }
        }
        if (best < 0)
            break;
        cmp_ch = bch;
        qsort(cols + boxes[best].lo, (size_t)(boxes[best].hi - boxes[best].lo), 4, cmp_col);
        int mid = (boxes[best].lo + boxes[best].hi) / 2;
        boxes[nb].lo = mid;
        boxes[nb].hi = boxes[best].hi;
        boxes[best].hi = mid;
        nb++;
    }
    for (int i = 0; i < nb; i++)
    {
        unsigned long r = 0, g = 0, b = 0, c = (unsigned long)(boxes[i].hi - boxes[i].lo);
        for (int k = boxes[i].lo; k < boxes[i].hi; k++)
        {
            r += (cols[k] >> 16) & 255;
            g += (cols[k] >> 8) & 255;
            b += cols[k] & 255;
        }
        out[i] = c ? (uint32_t)(r / c) << 16 | (uint32_t)(g / c) << 8 | (uint32_t)(b / c) : 0;
    }
    return nb;
}

static int nearest(const uint32_t *pal, int n, uint32_t c)
{
    int best = 0;
    long bd = 1L << 30;
    for (int i = 0; i < n; i++)
    {
        long dr = (long)((pal[i] >> 16) & 255) - (long)((c >> 16) & 255);
        long dg = (long)((pal[i] >> 8) & 255) - (long)((c >> 8) & 255);
        long db = (long)(pal[i] & 255) - (long)(c & 255);
        long d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
        if (d < bd)
        {
            bd = d;
            best = i;
        }
    }
    return best;
}

/* the opaque colours of an image to ≤ max entries; pal filled, the count returned */
static int palette_of(const uint32_t *img, size_t count, int max, uint32_t *pal)
{
    uint32_t *cols = malloc(count * 4);
    if (!cols)
        return 0;
    int n = 0;
    for (size_t i = 0; i < count; i++)
        if (img[i] >> 24)
            cols[n++] = img[i] & 0xFFFFFF;
    /* few colours: exactly those */
    int uniq = 0;
    for (int i = 0; i < n && uniq <= max; i++)
    {
        int seen = 0;
        for (int k = 0; k < uniq && !seen; k++)
            seen = pal[k] == cols[i];
        if (!seen && uniq < max)
            pal[uniq] = cols[i];
        if (!seen)
            uniq++;
    }
    int res = uniq <= max ? uniq : median_cut(cols, n, max, pal);
    free(cols);
    return res;
}

uint32_t *aeth_icon_to_glow(const uint32_t *argb, int w, int h, uint32_t bg)
{
    size_t count = (size_t)w * (size_t)h;
    uint32_t *o = malloc(count * 4);
    uint32_t pal[255] = { 0 };
    if (!o || !count)
    {
        free(o);
        return NULL;
    }
    for (size_t i = 0; i < count; i++)
    {
        uint32_t p = argb[i], a = p >> 24;
        if (a < 40)
        {
            o[i] = 0;
            continue;
        }
        /* edges blended over the Workbench grey, then solid: GlowIcons have one transparent pen */
        uint32_t r = (((p >> 16) & 255) * a + ((bg >> 16) & 255) * (255 - a)) / 255;
        uint32_t g = (((p >> 8) & 255) * a + ((bg >> 8) & 255) * (255 - a)) / 255;
        uint32_t b = ((p & 255) * a + (bg & 255) * (255 - a)) / 255;
        o[i] = 0xFF000000u | r << 16 | g << 8 | b;
    }
    int n = palette_of(o, count, 255, pal);
    for (size_t i = 0; i < count; i++)
        if (o[i])
            o[i] = 0xFF000000u | pal[nearest(pal, n, o[i])];
    return o;
}

/* ------------------------------------------------------------------ writing */

struct wr { unsigned char *d; size_t n, cap; int bad; };

static void put(struct wr *w, const void *p, size_t n)
{
    if (w->bad)
        return;
    if (w->n + n > w->cap)
    {
        size_t c = w->cap ? w->cap : 4096;
        while (c < w->n + n)
            c *= 2;
        unsigned char *nd = realloc(w->d, c);
        if (!nd)
        {
            w->bad = 1;
            return;
        }
        w->d = nd;
        w->cap = c;
    }
    memcpy(w->d + w->n, p, n);
    w->n += n;
}
static void p8(struct wr *w, uint32_t v) { unsigned char b = (unsigned char)v; put(w, &b, 1); }
static void p16(struct wr *w, uint32_t v) { p8(w, v >> 8); p8(w, v); }
static void p32(struct wr *w, uint32_t v) { p16(w, v >> 16); p16(w, v); }
static void pstr(struct wr *w, const char *s) { size_t l = strlen(s) + 1; p32(w, (uint32_t)l); put(w, s, l); }

/* bit writer for RLE */
struct bw { struct wr *w; uint32_t acc; int nbits; };
static void bput(struct bw *b, unsigned v, int bits)
{
    for (int i = bits - 1; i >= 0; i--)
    {
        b->acc = b->acc << 1 | ((v >> i) & 1);
        if (++b->nbits == 8)
        {
            p8(b->w, b->acc);
            b->acc = 0;
            b->nbits = 0;
        }
    }
}
static void bflush(struct bw *b)
{
    if (b->nbits)
        bput(b, 0, 8 - b->nbits);
}

static void rle(struct wr *w, const unsigned char *v, size_t n, int depth)
{
    struct bw b = { w, 0, 0 };
    size_t i = 0;
    while (i < n)
    {
        size_t run = 1;
        while (i + run < n && run < 128 && v[i + run] == v[i])
            run++;
        if (run >= 3)
        {
            bput(&b, (unsigned)(257 - run), 8);
            bput(&b, v[i], depth);
            i += run;
            continue;
        }
        /* literals up to the next run of 3 */
        size_t lit = 0;
        while (i + lit < n && lit < 128)
        {
            if (i + lit + 2 < n && v[i + lit] == v[i + lit + 1] && v[i + lit] == v[i + lit + 2])
                break;
            lit++;
        }
        bput(&b, (unsigned)(lit - 1), 8);
        for (size_t k = 0; k < lit; k++)
            bput(&b, v[i + k], depth);
        i += lit;
    }
    bflush(&b);
}

/* a classic 2-plane image (pens 0-3) made from a true-colour one */
static void put_classic(struct wr *w, const uint32_t *img, int iw, int ih)
{
    p16(w, 0); p16(w, 0); p16(w, (uint32_t)iw); p16(w, (uint32_t)ih); p16(w, 2);
    p32(w, 1); p8(w, 3); p8(w, 0); p32(w, 0);
    size_t row = (size_t)((iw + 15) / 16) * 2;
    unsigned char *pl = calloc(row * (size_t)ih * 2, 1);
    if (!pl)
    {
        w->bad = 1;
        return;
    }
    for (int y = 0; y < ih; y++)
        for (int x = 0; x < iw; x++)
        {
            uint32_t p = img[y * iw + x];
            int v = p >> 24 ? 1 + nearest(aeth_wb_pens + 1, 3, p & 0xFFFFFF) : 0;
            for (int b = 0; b < 2; b++)
                if (v & (1 << b))
                    pl[(size_t)b * row * (size_t)ih + (size_t)y * row + (size_t)(x >> 3)] |= (unsigned char)(0x80 >> (x & 7));
        }
    put(w, pl, row * (size_t)ih * 2);
    free(pl);
}

static void put_imag(struct wr *w, const uint32_t *img, int iw, int ih, const uint32_t *pal, int ncol, int with_pal)
{
    size_t count = (size_t)iw * (size_t)ih;
    unsigned char *idx = malloc(count);
    if (!idx)
    {
        w->bad = 1;
        return;
    }
    /* pen 0 transparent, the colours from 1 */
    for (size_t i = 0; i < count; i++)
        idx[i] = img[i] >> 24 ? (unsigned char)(1 + nearest(pal, ncol, img[i] & 0xFFFFFF)) : 0;
    int depth = 1;
    while ((1 << depth) < ncol + 1)
        depth++;
    struct wr data = { 0 };
    rle(&data, idx, count, depth);
    free(idx);
    size_t psz = with_pal ? (size_t)(ncol + 1) * 3 : 0;
    size_t len = 10 + data.n + psz;
    put(w, "IMAG", 4);
    p32(w, (uint32_t)len);
    p8(w, 0);                                      /* transparent pen */
    p8(w, (uint32_t)ncol);                         /* colours - 1 (ncol + 1 with pen 0) */
    p8(w, 1 | (with_pal ? 2 : 0));
    p8(w, 1);                                      /* RLE image */
    p8(w, 0);                                      /* raw palette */
    p8(w, (uint32_t)depth);
    p16(w, (uint32_t)(data.n - 1));
    p16(w, psz ? (uint32_t)(psz - 1) : 0);
    put(w, data.d, data.n);
    if (with_pal)
    {
        p8(w, (PEN_BACKGROUND >> 16) & 255); p8(w, (PEN_BACKGROUND >> 8) & 255); p8(w, PEN_BACKGROUND & 255);
        for (int i = 0; i < ncol; i++)
        {
            p8(w, (pal[i] >> 16) & 255);
            p8(w, (pal[i] >> 8) & 255);
            p8(w, pal[i] & 255);
        }
    }
    if (len & 1)
        p8(w, 0);
    w->bad |= data.bad;
    free(data.d);
}

int aeth_diskobject_write(const char *path, const struct aeth_diskobject *dob)
{
    const struct aeth_icon_image *n0 = dob->classic[0].argb ? &dob->classic[0] : &dob->glow[0];
    const struct aeth_icon_image *n1 = dob->classic[0].argb ? &dob->classic[1] : &dob->glow[1];
    if (!n0->argb)
        return -EINVAL;
    int has_sel = n1->argb != NULL;
    int drawer = dob->has_drawer || dob->type == WBDISK || dob->type == WBDRAWER || dob->type == WBGARBAGE;
    struct wr w = { 0 };
    p16(&w, WB_DISKMAGIC);
    p16(&w, WB_DISKVERSION);
    /* the Gadget */
    p32(&w, 0);
    p16(&w, 0); p16(&w, 0); p16(&w, (uint32_t)n0->w); p16(&w, (uint32_t)n0->h);
    p16(&w, GADGIMAGE | (uint32_t)(has_sel ? HL_IMAGE : (dob->highlight & 3)));
    p16(&w, 3);                                    /* RELVERIFY | GADGIMMEDIATE */
    p16(&w, 1);                                    /* BOOLGADGET */
    p32(&w, 1);                                    /* GadgetRender: present */
    p32(&w, has_sel ? 1 : 0);
    p32(&w, 0); p32(&w, 0); p32(&w, 0); p16(&w, 0);
    p32(&w, WB_DISKREVISION);
    p8(&w, (uint32_t)dob->type);
    p8(&w, 0);
    p32(&w, dob->default_tool ? 1 : 0);
    p32(&w, dob->tooltypes ? 1 : 0);
    p32(&w, (uint32_t)dob->x);
    p32(&w, (uint32_t)dob->y);
    p32(&w, drawer ? 1 : 0);
    p32(&w, 0);
    p32(&w, (uint32_t)(dob->stack ? dob->stack : 4096));
    if (drawer)
    {
        /* NewWindow of the drawer, then dd_CurrentX/Y */
        p16(&w, (uint32_t)(dob->dw_width ? dob->dw_left : 50));
        p16(&w, (uint32_t)(dob->dw_width ? dob->dw_top : 50));
        p16(&w, (uint32_t)(dob->dw_width ? dob->dw_width : 400));
        p16(&w, (uint32_t)(dob->dw_width ? dob->dw_height : 200));
        p8(&w, 255); p8(&w, 255);
        p32(&w, 0); p32(&w, 0);
        for (int i = 0; i < 5; i++)
            p32(&w, 0);
        p16(&w, 90); p16(&w, 40); p16(&w, 65535); p16(&w, 65535); p16(&w, 1);
        p32(&w, 0); p32(&w, 0);
    }
    put_classic(&w, n0->argb, n0->w, n0->h);
    if (has_sel)
        put_classic(&w, n1->argb, n1->w, n1->h);
    if (dob->default_tool)
        pstr(&w, dob->default_tool);
    if (dob->tooltypes)
    {
        uint32_t cnt = 0;
        while (dob->tooltypes[cnt])
            cnt++;
        p32(&w, (cnt + 1) * 4);
        for (uint32_t i = 0; i < cnt; i++)
            pstr(&w, dob->tooltypes[i]);
    }
    if (drawer)
    {
        p32(&w, dob->dd_flags);
        p16(&w, dob->dd_viewmodes);
    }
    if (dob->glow[0].argb)
    {
        /* GlowIcons: each image with its own palette (≤ 255 colours + the transparent pen) */
        const struct aeth_icon_image *g0 = &dob->glow[0], *g1 = &dob->glow[1];
        int gw = g0->w, gh = g0->h;
        size_t cnt = (size_t)gw * (size_t)gh;
        int second = g1->argb && g1->w == gw && g1->h == gh;
        uint32_t pal0[255], pal1[255];
        int n0 = palette_of(g0->argb, cnt, 255, pal0), n1 = second ? palette_of(g1->argb, cnt, 255, pal1) : 0;
        if (n0 < 1)
            pal0[n0++] = 0;
        if (second && n1 < 1)
            pal1[n1++] = 0;
        int maxc = n0 > n1 ? n0 : n1;
        size_t form = w.n;
        put(&w, "FORM", 4);
        p32(&w, 0);
        put(&w, "ICON", 4);
        put(&w, "FACE", 4);
        p32(&w, 6);
        p8(&w, (uint32_t)(gw - 1));
        p8(&w, (uint32_t)(gh - 1));
        p8(&w, dob->glow_frameless ? 1 : 0);
        p8(&w, 0x11);                          /* aspect 1:1 */
        p16(&w, (uint32_t)((maxc + 1) * 3 - 1));
        put_imag(&w, g0->argb, gw, gh, pal0, n0, 1);
        if (second)
            put_imag(&w, g1->argb, gw, gh, pal1, n1, 1);
        if (!w.bad)
        {
            uint32_t fl = (uint32_t)(w.n - form - 8);
            w.d[form + 4] = (unsigned char)(fl >> 24);
            w.d[form + 5] = (unsigned char)(fl >> 16);
            w.d[form + 6] = (unsigned char)(fl >> 8);
            w.d[form + 7] = (unsigned char)fl;
        }
    }
    if (w.bad)
    {
        free(w.d);
        return -ENOMEM;
    }
    char tmp[4200];
    snprintf(tmp, sizeof(tmp), "%s.new", path);
    FILE *f = fopen(tmp, "wb");
    int rc = 0;
    if (!f)
        rc = -errno;
    else
    {
        if (fwrite(w.d, 1, w.n, f) != w.n)
            rc = -EIO;
        if (fclose(f) && !rc)
            rc = -EIO;
        if (!rc && rename(tmp, path))
            rc = -errno;
        if (rc)
            unlink(tmp);
    }
    free(w.d);
    return rc;
}
