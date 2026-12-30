/*
 * AetherOS libaether — graphics: drawing into a pixel buffer with pens and bitmap fonts.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 * A RastPort draws into 32-bit XRGB pixels (a window's buffer, the screen). Pens are colours;
 * the standard Workbench pens are below. Fonts are PSF2 bitmap fonts with a Unicode table
 * (FONTS:, e.g. Terminus), text is UTF-8.
 */
#ifndef AETHER_GRAPHICS_H
#define AETHER_GRAPHICS_H

#include <stdint.h>
#include <stddef.h>

/* AetherOS's own look, "Darkroom": Amiga shapes and bevels in the colours of a photographic
 * darkroom — warm black and graphite, cream text, a safelight red for what is selected or active.
 * The roles of the Workbench pens stay those of 3.2 (background, shadow, shine, fill, text). */
#define PEN_BACKGROUND  0x1C1919u   /* graphite: windows and panels */
#define PEN_SHADOW      0x0B0909u   /* bevel, dark edge */
#define PEN_SHINE       0x3A3331u   /* bevel, light edge */
#define PEN_FILL        0xC84630u   /* safelight: selection, focus, progress */
#define PEN_LIGHT       0x2E1414u   /* the lamp: the screen's bar, the active title bar */
#define PEN_DESKTOP     0x121010u   /* the desk: warm black */
#define PEN_TEXT        0xD8CFC7u   /* paper: text */
#define PEN_HIGHLIGHT   0xE05D44u   /* ember: under the pointer, a pressed button's accent */
#define PEN_FILLTEXT    0xF0E6DEu   /* text on the safelight */
#define PEN_RECESS      0x141212u   /* recessed: string fields, lists, text areas */
#define PEN_DIM         0x8F857Eu   /* dimmed text, labels */
#define PEN_GHOST       0x5A534Eu   /* disabled */
#define PEN_TITLE_OFF   0x242020u   /* an inactive window's title bar */
#define PEN_FRAME_OFF   0x2E2A2Au   /* an inactive window's frame */
#define PEN_BUTTON      0x252121u   /* a button */
#define PEN_PRESSED     0x191616u   /* a pressed button */
#define PEN_PAPER       0xCFC6BEu   /* paper and metal in drawn icons */
#define PEN_OK          0x6E9E6Eu
#define PEN_WARN        0xD18F3Bu
#define PEN_ERROR       0xD94141u

struct AFontGlyph;

struct AFont
{
    int       width, height;       /* cell size (outline fonts: the advance of "M") */
    int       baseline;            /* from the top */
    int       size;                /* pixel size */
    int       outline;             /* 1 = TrueType/OpenType through FreeType + HarfBuzz */
    /* bitmap (PSF) fonts */
    uint32_t  glyphs;
    uint32_t  bytes_per_glyph;
    unsigned char *bitmaps;
    uint32_t *map_cp;              /* Unicode code points, sorted ... */
    uint32_t *map_glyph;           /* ... and their glyphs */
    uint32_t  map_len;
    void     *mapping;             /* the file */
    size_t    mapsize;
    /* outline fonts */
    void     *ft_face, *hb_font;
    struct AFontGlyph *cache;      /* rendered glyphs, open addressing by glyph index */
    uint32_t  cache_cap, cache_len;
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

/* Fonts, as on the Amiga a name and a size: "FONTS:DejaVuSans.ttf/13", "SYS:Fonts/x.psf" or a Linux
 * path. TrueType/OpenType fonts are shaped with HarfBuzz and drawn antialiased by FreeType;
 * PSF bitmap fonts (Terminus) stay as the fallback. Text is UTF-8 everywhere. */
struct AFont *aeth_open_font(const char *spec);
struct AFont *aeth_open_font_size(const char *path, int pixels);
void aeth_close_font(struct AFont *f);
/* the system default font (fixed width: Shell, text) and the screen font (titles, menus,
 * gadgets), from ENV:Sys/font.prefs ("system=..." and "screen=..."), else DejaVu Sans Mono 14
 * and DejaVu Sans 13, else FONTS:default.psf */
struct AFont *aeth_default_font(void);
struct AFont *aeth_screen_font(void);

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
