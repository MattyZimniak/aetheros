/*
 * AetherOS libaether — Amiga icons (.info files) as icon.library reads and writes them:
 * the DiskObject (type, default tool, tool types, position, drawer window, stack) with its
 * classic planar images, and the GlowIcons data of OS 3.5+ (FORM ICON: FACE, IMAG ×2, up to 256
 * colours with a transparent pen, RLE). Byte order big-endian, as on the Amiga.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#ifndef AETHER_AMIGAICON_H
#define AETHER_AMIGAICON_H

#include <stddef.h>
#include <stdint.h>

/* do_Type */
enum { WBDISK = 1, WBDRAWER = 2, WBTOOL = 3, WBPROJECT = 4, WBGARBAGE = 5, WBDEVICE = 6, WBKICK = 7, WBAPPICON = 8 };
#define NO_ICON_POSITION ((int32_t)0x80000000)

/* how the selected state is shown (gadget flags & 3) */
enum { HL_COMPLEMENT = 0, HL_BOX = 1, HL_IMAGE = 2, HL_NONE = 3 };

struct aeth_icon_image
{
    int w, h;
    uint32_t *argb;          /* straight alpha (0 or 255 for Amiga icons); NULL when absent */
};

struct aeth_diskobject
{
    int type;                        /* WBTOOL ... */
    int highlight;                   /* HL_*: for classic icons without a second image */
    char *default_tool;              /* NULL when none */
    char **tooltypes;                /* NULL-terminated, NULL when none */
    int32_t x, y;                    /* NO_ICON_POSITION = not snapshot */
    int32_t stack;
    /* drawers and disks: their window */
    int has_drawer;
    int dw_left, dw_top, dw_width, dw_height;
    uint32_t dd_flags;               /* DrawerData2: show (1 icons, 2 all files) */
    uint16_t dd_viewmodes;           /* 1 icons, 2 by name, 3 by date, 4 by size, 5 by type */
    /* pictures: [0] normal, [1] selected */
    struct aeth_icon_image classic[2];   /* planar, in the Workbench's first colours */
    struct aeth_icon_image glow[2];      /* GlowIcons */
    int glow_frameless;
};

/* read NAME.info: 0, or -1 when the file is no Amiga icon */
int aeth_diskobject_read(const char *path, struct aeth_diskobject *dob);
/* the same from memory */
int aeth_diskobject_parse(const unsigned char *data, size_t len, struct aeth_diskobject *dob);
/* write NAME.info: the DiskObject, classic images made from the glow ones when absent, and the
 * GlowIcons data (when dob->glow[0].argb is set). 0 or -errno. */
int aeth_diskobject_write(const char *path, const struct aeth_diskobject *dob);
void aeth_diskobject_free(struct aeth_diskobject *dob);

/* a tool type's value: "PUBSCREEN" → the part after '=', "" for a bare flag, NULL when absent */
const char *aeth_diskobject_tooltype(const struct aeth_diskobject *dob, const char *name);

/* Make a GlowIcon picture from true colour: up to 256 colours, the transparent pen for alpha < 128,
 * semi-transparent edges blended over bg first (as GlowIcons are drawn for the grey Workbench).
 * Returns a new ARGB image (alpha 0 or 255). */
uint32_t *aeth_icon_to_glow(const uint32_t *argb, int w, int h, uint32_t bg);

/* the colours of classic icons: grey, black, white, blue (Workbench 3.x pens 0-3) */
extern const uint32_t aeth_wb_pens[8];

#endif
