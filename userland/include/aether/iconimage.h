/*
 * AetherOS libaether — icon pictures: true-colour icons with two images, normal and selected, as
 * OS4's DualPNG icons. NAME.info may be a PNG (the normal image), optionally followed by a second
 * PNG (the selected one); without it, the selected image is made from the first (brighter, with a
 * glow round its shape). AppImages give their picture from inside (aether/appimage.h).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#ifndef AETHER_ICONIMAGE_H
#define AETHER_ICONIMAGE_H

#include <stddef.h>
#include <stdint.h>

struct ARastPort;

struct aeth_iconimg
{
    int w, h;
    uint32_t *img[2];        /* ARGB, straight alpha: [0] normal, [1] selected */
    int real_selected;       /* 1 when the selected image came from the icon itself */
};

/* Decode a PNG (or any picture stb_image knows) and fit it into box_w×box_h, keeping its shape;
 * the selected image is generated. 0 or -1. */
int aeth_icon_from_data(const unsigned char *data, size_t len, int box_w, int box_h, struct aeth_iconimg *out);
/* NAME.info as DualPNG: 0, or -1 when it is no PNG icon (an old-style or empty .info) */
int aeth_icon_from_info(const char *infopath, int box_w, int box_h, struct aeth_iconimg *out);
struct aeth_diskobject;
/* the pictures of an Amiga icon already read (aether/amigaicon.h) */
int aeth_icon_from_diskobject(const struct aeth_diskobject *dob, int box_w, int box_h, struct aeth_iconimg *out);
/* the icon of an AppImage (its .DirIcon) */
int aeth_icon_from_appimage(const char *path, int box_w, int box_h, struct aeth_iconimg *out);
void aeth_icon_free(struct aeth_iconimg *ic);

/* a PNG as it is: ARGB, straight alpha (malloc'd), NULL when it cannot be read */
uint32_t *aeth_png_decode(const unsigned char *data, size_t len, int *w, int *h);
/* the selected image made from a normal one of the same size (darker, with a glow round the
 * shape; the glow needs a few pixels of room inside the image) */
uint32_t *aeth_icon_make_selected(const uint32_t *img, int w, int h);

/* Write a DualPNG .info: the two images (selected may be NULL: only the normal one). 0 or -errno. */
int aeth_icon_write_info(const char *infopath, const uint32_t *normal, const uint32_t *selected, int w, int h);

/* draw image [sel] at x, y, blended over what is there */
void aeth_icon_draw(struct ARastPort *rp, const struct aeth_iconimg *ic, int sel, int x, int y);

#endif
