/*
 * AetherOS libaether — the rest of the ReAction classes of AmigaOS 3.2 on the widget system
 * (aether/widget.h): the same parts, in plain C, in the Darkroom colours.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 *   ReAction (3.2)            here
 *   fuelgauge.gadget          aw_fuelgauge
 *   scroller.gadget           aw_scroller
 *   clicktab.gadget           aw_clicktab (the tabs and the pages under them)
 *   page (layout.gadget)      aw_pages
 *   palette.gadget            aw_palette
 *   speedbar.gadget           aw_speedbar
 *   datebrowser.gadget        aw_datebrowser
 *   gradientslider.gadget     aw_gradientslider
 *   tapedeck.gadget           aw_tapedeck
 *   glyph.image               aw_glyph
 *   led.image                 aw_led
 *   bevel.image               aw_separator (framed groups: aw_group_title / AW_FRAME)
 *   bitmap.image, penmap      aw_image, aw_image_png
 *   label.image               aw_label (aether/widget.h)
 *   space.gadget              aw_space (aether/widget.h)
 *
 * Values are read with aw_get and set with aw_set, as for the widgets of aether/widget.h.
 */
#ifndef AETHER_REACTION_H
#define AETHER_REACTION_H

#include <aether/widget.h>

/* fuelgauge.gadget: how far something has got; shows the per cent, or the text of aw_set_text */
AWidget *aw_fuelgauge(long min, long max, long value);

/* scroller.gadget: value = the first visible line */
AWidget *aw_scroller(int horizontal, long total, long visible, long top);
void     aw_scroller_set(AWidget *w, long total, long visible, long top);

/* page: shows one of its children; value = which */
AWidget *aw_pages(int shown, ...);                       /* children, NULL at the end */

/* clicktab.gadget: tabs with a page under each; value = the tab */
AWidget *aw_clicktab(const char **labels, int n, int selected, ...);   /* one page a tab, NULL at the end */

/* palette.gadget: colour swatches; value = the colour picked */
AWidget *aw_palette(const uint32_t *colours, int n, int selected);

/* speedbar.gadget: a row of tool buttons (text, or images from PNG files); value = the button */
AWidget *aw_speedbar(const char **labels, int n);
void     aw_speedbar_images(AWidget *w, const char **png_paths);   /* NULL entries keep the text */

/* datebrowser.gadget: a month; value = the day picked */
AWidget *aw_datebrowser(int year, int month, int day);  /* month 1..12 */
void     aw_datebrowser_set(AWidget *w, int year, int month, int day);
void     aw_datebrowser_get(AWidget *w, int *year, int *month, int *day);

/* gradientslider.gadget: a slider over a run of colours */
AWidget *aw_gradientslider(int horizontal, uint32_t from, uint32_t to, long max, long value);
void     aw_gradientslider_colours(AWidget *w, uint32_t from, uint32_t to);

/* tapedeck.gadget: value = AW_TAPE_* of the button pressed */
enum { AW_TAPE_REWIND, AW_TAPE_PLAY, AW_TAPE_FORWARD, AW_TAPE_STOP, AW_TAPE_PAUSE };
AWidget *aw_tapedeck(void);

/* glyph.image */
enum { AW_GLYPH_UP, AW_GLYPH_DOWN, AW_GLYPH_LEFT, AW_GLYPH_RIGHT, AW_GLYPH_POPUP, AW_GLYPH_DROPDOWN,
       AW_GLYPH_CHECK, AW_GLYPH_RETURN, AW_GLYPH_DRAWER, AW_GLYPH_FILE, AW_GLYPH_FONT, AW_GLYPH_SCREEN };
AWidget *aw_glyph(int kind);

/* led.image: digits as on a clock; value = the number (aw_set_text for "12:30" and the like) */
AWidget *aw_led(int digits, long value);

/* bevel.image as a line between parts */
AWidget *aw_separator(int vertical);

/* bitmap.image / penmap.image: a picture (ARGB, with alpha); the pixels are copied */
AWidget *aw_image(const uint32_t *argb, int w, int h);
AWidget *aw_image_png(const char *path);                 /* an AetherOS path or a host path */

#endif
