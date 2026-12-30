/*
 * AetherOS libaether — outline fonts: FreeType renders, HarfBuzz shapes (ligatures, combining
 * marks, kerning, any script). Glyphs are cached per font as 8-bit coverage.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/graphics.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include <hb.h>
#include <hb-ft.h>

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "font_internal.h"

struct AFontGlyph
{
    uint32_t index;            /* glyph index + 1; 0 = empty slot */
    int      w, h, left, top;  /* bitmap size and its offset from the pen (top: above the baseline) */
    unsigned char *cov;        /* w*h coverage, 0..255 */
};

static FT_Library ft;
static pthread_mutex_t ft_lock = PTHREAD_MUTEX_INITIALIZER;

int font_ft_open(struct AFont *f, const char *path, int pixels)
{
    return font_ft_open_wh(f, path, 0, pixels);
}

/* width 0: as wide as the font is drawn for that height; else stretched, as Topaz at 8×16 */
int font_ft_open_wh(struct AFont *f, const char *path, int wpixels, int pixels)
{
    FT_Face face;
    pthread_mutex_lock(&ft_lock);
    if (!ft && FT_Init_FreeType(&ft))
    {
        pthread_mutex_unlock(&ft_lock);
        return -1;
    }
    int err = FT_New_Face(ft, path, 0, &face);
    pthread_mutex_unlock(&ft_lock);
    if (err)
        return -1;
    if (FT_Set_Pixel_Sizes(face, (FT_UInt)(wpixels > 0 ? wpixels : 0), (FT_UInt)pixels))
    {
        FT_Done_Face(face);
        return -1;
    }
    f->outline = 1;
    f->size = pixels;
    f->ft_face = face;
    hb_font_t *hb = hb_ft_font_create_referenced(face);
    hb_ft_font_set_load_flags(hb, FT_LOAD_TARGET_LIGHT);
    f->hb_font = hb;

    /* metrics in whole pixels (26.6 fixed point) */
    int asc = (int)((face->size->metrics.ascender + 63) >> 6);
    int desc = (int)((-face->size->metrics.descender + 63) >> 6);
    f->baseline = asc;
    f->height = asc + desc;
    if (f->height < pixels)
        f->height = pixels;
    FT_UInt m = FT_Get_Char_Index(face, 'M');
    if (m && !FT_Load_Glyph(face, m, FT_LOAD_TARGET_LIGHT))
        f->width = (int)((face->glyph->advance.x + 32) >> 6);
    else
        f->width = pixels / 2;
    f->cache_cap = 512;
    f->cache = calloc(f->cache_cap, sizeof(*f->cache));
    return 0;
}

void font_ft_close(struct AFont *f)
{
    for (uint32_t i = 0; i < f->cache_cap; i++)
        free(f->cache[i].cov);
    free(f->cache);
    hb_font_destroy(f->hb_font);
    /* the face was referenced by the HarfBuzz font and is released with it */
}

static struct AFontGlyph *glyph(struct AFont *f, uint32_t index)
{
    if (f->cache_len * 2 >= f->cache_cap)
    {
        /* grow and rehash */
        uint32_t ncap = f->cache_cap * 2;
        struct AFontGlyph *n = calloc(ncap, sizeof(*n));
        for (uint32_t i = 0; i < f->cache_cap; i++)
            if (f->cache[i].index)
            {
                uint32_t j = (f->cache[i].index * 2654435761u) & (ncap - 1);
                while (n[j].index)
                    j = (j + 1) & (ncap - 1);
                n[j] = f->cache[i];
            }
        free(f->cache);
        f->cache = n;
        f->cache_cap = ncap;
    }
    uint32_t key = index + 1, j = (key * 2654435761u) & (f->cache_cap - 1);
    while (f->cache[j].index)
    {
        if (f->cache[j].index == key)
            return &f->cache[j];
        j = (j + 1) & (f->cache_cap - 1);
    }
    struct AFontGlyph *g = &f->cache[j];
    FT_Face face = f->ft_face;
    g->index = key;
    f->cache_len++;
    if (FT_Load_Glyph(face, index, FT_LOAD_TARGET_LIGHT) || FT_Render_Glyph(face->glyph, FT_RENDER_MODE_LIGHT))
        return g;
    FT_Bitmap *b = &face->glyph->bitmap;
    g->w = (int)b->width;
    g->h = (int)b->rows;
    g->left = face->glyph->bitmap_left;
    g->top = face->glyph->bitmap_top;
    if (g->w && g->h)
    {
        g->cov = malloc((size_t)g->w * g->h);
        for (int y = 0; y < g->h; y++)
        {
            const unsigned char *src = b->buffer + (ptrdiff_t)y * b->pitch;
            if (b->pixel_mode == FT_PIXEL_MODE_MONO)
                for (int x = 0; x < g->w; x++)
                    g->cov[y * g->w + x] = (src[x / 8] & (0x80 >> (x % 8))) ? 255 : 0;
            else
                memcpy(g->cov + y * g->w, src, (size_t)g->w);
        }
    }
    return g;
}

static hb_buffer_t *shape(struct AFont *f, const char *s, int n)
{
    hb_buffer_t *buf = hb_buffer_create();
    hb_buffer_add_utf8(buf, s, n, 0, n);
    hb_buffer_guess_segment_properties(buf);
    hb_shape(f->hb_font, buf, NULL, 0);
    return buf;
}

int font_ft_length(struct AFont *f, const char *s, int n)
{
    hb_buffer_t *buf = shape(f, s, n);
    unsigned count;
    hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(buf, &count);
    long w = 0;
    for (unsigned i = 0; i < count; i++)
        w += pos[i].x_advance;
    hb_buffer_destroy(buf);
    return (int)((w + 32) >> 6);
}

static inline uint32_t blend(uint32_t bg, uint32_t fg, unsigned a)
{
    if (a == 255)
        return fg;
    unsigned ia = 255 - a;
    uint32_t r = (((fg >> 16) & 0xFF) * a + ((bg >> 16) & 0xFF) * ia + 127) / 255;
    uint32_t g = (((fg >> 8) & 0xFF) * a + ((bg >> 8) & 0xFF) * ia + 127) / 255;
    uint32_t b = ((fg & 0xFF) * a + (bg & 0xFF) * ia + 127) / 255;
    return (r << 16) | (g << 8) | b;
}

void font_ft_text(struct ARastPort *rp, const char *s, int n)
{
    struct AFont *f = rp->font;
    hb_buffer_t *buf = shape(f, s, n);
    unsigned count;
    hb_glyph_info_t *info = hb_buffer_get_glyph_infos(buf, &count);
    hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(buf, &count);

    long width = 0;
    for (unsigned i = 0; i < count; i++)
        width += pos[i].x_advance;
    if (rp->jam2)
    {
        uint32_t save = rp->apen;
        rp->apen = rp->bpen;
        aeth_rect_fill(rp, rp->x, rp->y - f->baseline, rp->x + (int)((width + 32) >> 6) - 1, rp->y - f->baseline + f->height - 1);
        rp->apen = save;
    }
    long penx = (long)rp->x << 6, peny = (long)rp->y << 6;
    for (unsigned i = 0; i < count; i++)
    {
        struct AFontGlyph *g = glyph(f, info[i].codepoint);
        if (g->cov)
        {
            int gx = (int)((penx + pos[i].x_offset + 32) >> 6) + g->left;
            int gy = (int)((peny - pos[i].y_offset + 32) >> 6) - g->top;
            for (int y = 0; y < g->h; y++)
            {
                int py = gy + y;
                if (py < rp->cy0 || py >= rp->cy1)
                    continue;
                uint32_t *row = rp->pixels + (size_t)py * rp->stride;
                const unsigned char *c = g->cov + y * g->w;
                for (int x = 0; x < g->w; x++)
                {
                    int px = gx + x;
                    if (c[x] && px >= rp->cx0 && px < rp->cx1)
                        row[px] = blend(row[px], rp->apen, c[x]);
                }
            }
        }
        penx += pos[i].x_advance;
        peny -= pos[i].y_advance;
    }
    rp->x = (int)((penx + 32) >> 6);
    hb_buffer_destroy(buf);
}
