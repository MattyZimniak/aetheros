/*
 * AetherOS libaether — graphics: drawing into a pixel buffer with pens and bitmap fonts.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * A RastPort draws into 32-bit XRGB pixels (a window's buffer, the screen). Pens are colours;
 * the standard Workbench pens are below. Fonts are PSF2 bitmap fonts with a Unicode table
 * (FONTS:, e.g. Terminus), text is UTF-8.
 */
#ifndef AETHER_GRAPHICS_H
#define AETHER_GRAPHICS_H

#include <stdint.h>
#include <stddef.h>

/* Workbench pens: grey background, black and white for bevels, blue for the active title */
#define PEN_BACKGROUND  0xAAAAAAu
#define PEN_SHADOW      0x000000u
#define PEN_SHINE       0xFFFFFFu
#define PEN_FILL        0x6688BBu
#define PEN_TEXT        0x000000u
#define PEN_HIGHLIGHT   0xFFFFFFu

struct AFont
{
    int       width, height;       /* cell size */
    int       baseline;            /* from the top */
    uint32_t  glyphs;
    uint32_t  bytes_per_glyph;
    unsigned char *bitmaps;
    uint32_t *map_cp;              /* Unicode code points, sorted ... */
    uint32_t *map_glyph;           /* ... and their glyphs */
    uint32_t  map_len;
    void     *mapping;             /* the file */
    size_t    mapsize;
};

struct ARastPort
{
    uint32_t     *pixels;
    int           width, height;   /* in pixels */
    int           stride;          /* pixels per row */
    int           cx0, cy0, cx1, cy1;   /* clip rectangle, exclusive right/bottom */
    uint32_t      apen, bpen;
    int           x, y;            /* pen position (Move/Draw, Text: baseline) */
    int           jam2;            /* text with background (bpen) */
    struct AFont *font;
};

/* Fonts: a file path ("SYS:Fonts/Terminus16.psf" or a Linux path) */
struct AFont *aeth_open_font(const char *path);
void aeth_close_font(struct AFont *f);
struct AFont *aeth_default_font(void);        /* FONTS:default.psf, then a built-in 8x8 */

void aeth_init_rastport(struct ARastPort *rp, uint32_t *pixels, int w, int h, int stride);
void aeth_set_clip(struct ARastPort *rp, int x0, int y0, int x1, int y1);
static inline void aeth_set_apen(struct ARastPort *rp, uint32_t c) { rp->apen = c; }
static inline void aeth_set_bpen(struct ARastPort *rp, uint32_t c) { rp->bpen = c; }
static inline void aeth_move(struct ARastPort *rp, int x, int y) { rp->x = x; rp->y = y; }

void aeth_write_pixel(struct ARastPort *rp, int x, int y);
void aeth_rect_fill(struct ARastPort *rp, int x0, int y0, int x1, int y1);   /* inclusive, as RectFill */
void aeth_draw(struct ARastPort *rp, int x, int y);                         /* line from the pen position */
void aeth_bevel(struct ARastPort *rp, int x, int y, int w, int h, int recessed);
/* Text at the pen position (baseline), UTF-8, n bytes (-1 = to the end); moves the pen */
void aeth_text(struct ARastPort *rp, const char *s, int n);
int  aeth_text_length(struct AFont *f, const char *s, int n);                /* in pixels */
/* Copy a block of pixels from another buffer */
void aeth_blit(struct ARastPort *dst, int dx, int dy, const uint32_t *src, int sstride, int sx, int sy, int w, int h);

/* next code point of UTF-8; advances *s */
uint32_t aeth_utf8_next(const char **s, const char *end);

#endif
