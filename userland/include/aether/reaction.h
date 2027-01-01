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
 *   listbrowser.gadget        aw_listbrowser (columns, title bar with sorting, tree, several selected)
 *   colorwheel.gadget         aw_colorwheel
 *   getfile.gadget            aw_getfile        (asl file requester: aw_request_file)
 *   getfont.gadget            aw_getfont        (asl font requester: aw_request_font)
 *   getscreenmode.gadget      aw_getscreenmode  (asl screen mode requester: aw_request_screenmode)
 *   getcolor.gadget           aw_getcolor       (colour requester: aw_request_colour)
 *   texteditor.gadget         aw_texteditor
 *   virtual.gadget            aw_virtual
 *   popupmenu.class           aw_popup_menu, and the chooser's pop-up list (aw_chooser_popup)
 *   requester.class           aw_request, aw_request_string, aw_request_integer
 *   sketchboard.gadget        aw_sketchboard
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

/* listbrowser.gadget: rows of columns. Value = the row clicked (ev.dbl for a double click). */
AWidget *aw_listbrowser(int ncols, const char **titles, int rows);  /* titles NULL: no title bar */
#define AW_LB_RIGHT     1           /* column: text to the right */
#define AW_LB_NOSORT    2           /* column: a click on its title does not sort */
void aw_lb_column(AWidget *w, int col, int weight, int flags);
void aw_lb_clear(AWidget *w);
/* a row; level: its depth in the tree (0 = top); returns its index */
#define AW_LB_EMPH      1           /* brighter (drawers in the file requester) */
#define AW_LB_PARENT    2           /* has children: the rows after it one level deeper */
#define AW_LB_OPEN      4           /* its children are shown */
#define AW_LB_CHECK     8           /* has a check box */
#define AW_LB_CHECKED   16
#define AW_LB_DISABLED  32
int  aw_lb_add(AWidget *w, const char **cells, int level, int flags);
int  aw_lb_count(AWidget *w);
const char *aw_lb_cell(AWidget *w, int row, int col);
int  aw_lb_flags(AWidget *w, int row);
void aw_lb_set_flags(AWidget *w, int row, int flags);
void aw_lb_multi(AWidget *w, int on);                   /* Shift/clicks select several */
int  aw_lb_selected(AWidget *w, int row);
void aw_lb_select(AWidget *w, int row, int on);
void aw_lb_sort(AWidget *w, int col, int descending);   /* top-level rows, with their children */

/* colorwheel.gadget: hue round, saturation out; value = 0xRRGGBB at full brightness */
AWidget *aw_colorwheel(uint32_t rgb);

/* asl.library requesters (modal: the program's other windows wait). Results are malloc'd, NULL
 * when cancelled. */
#define AW_ASL_SAVE      1          /* for saving: the file need not exist */
#define AW_ASL_DRAWERS   2          /* drawers only */
#define AW_ASL_PATTERN   4          /* with a pattern field */
char *aw_request_file(const char *title, const char *initial, int flags);      /* "Work:Dir/File" */
char *aw_request_font(const char *title, const char *initial);                 /* "FONTS:x.ttf/16" */
char *aw_request_screenmode(const char *title, const char *initial);           /* "1920x1080@60" */
int   aw_request_colour(const char *title, uint32_t initial, uint32_t *out);   /* 1 = picked */

/* get*.gadget: the value shown, with a button that opens the requester; aw_get_text / aw_set_text */
AWidget *aw_getfile(const char *title, const char *path, int flags);
AWidget *aw_getfont(const char *title, const char *spec);
AWidget *aw_getscreenmode(const char *title, const char *mode);
AWidget *aw_getcolor(const char *title, uint32_t rgb);   /* aw_get / aw_set: 0xRRGGBB */

/* texteditor.gadget: many lines, UTF-8; aw_get_text / aw_set_text take all of it. Mouse drag and
 * Shift+arrows select; Amiga+C/X/V/A copy, cut, paste, select all. Value = the number of lines. */
AWidget *aw_texteditor(const char *text, int rows);
void     aw_te_readonly(AWidget *w, int on);
void     aw_te_cursor(AWidget *w, int *line, int *column);      /* where the cursor is (0-based) */

/* virtual.gadget: shows part of a child bigger than itself, with scrollers */
AWidget *aw_virtual(AWidget *child, int width, int height);    /* the size it asks for itself */

/* popupmenu.class: a list under the pointer in window w at x, y (inside the window); the item
 * picked, -1 when none. Waits for it. */
int      aw_popup_menu(AWWindow *w, int x, int y, const char **items, int n);
/* the chooser pops its list (as ReAction's chooser) instead of cycling (as GadTools' cycle) */
void     aw_chooser_popup(AWidget *chooser, int on);

/* requester.class: an information requester (the button picked: 1, 2 ... and 0 for the last, as
 * EasyRequest), a text requester (malloc'd, NULL when cancelled), a number requester (1 = OK) */
int      aw_request(const char *title, const char *body, const char *buttons);   /* "OK|Anuluj" */
char    *aw_request_string(const char *title, const char *body, const char *initial, int maxchars);
int      aw_request_integer(const char *title, const char *body, long min, long max, long initial, long *out);

/* sketchboard.gadget: a picture to draw in */
enum { AW_SKETCH_PEN, AW_SKETCH_LINE, AW_SKETCH_RECT, AW_SKETCH_FILLRECT, AW_SKETCH_ERASER };
AWidget  *aw_sketchboard(int width, int height, uint32_t paper);
void      aw_sketch_tool(AWidget *w, int tool, uint32_t colour, int size);
void      aw_sketch_clear(AWidget *w);
uint32_t *aw_sketch_pixels(AWidget *w, int *width, int *height);  /* ARGB, the gadget's own */

#endif
