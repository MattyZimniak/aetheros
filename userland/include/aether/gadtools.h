/*
 * AetherOS libaether — gadtools: the standard gadgets of AmigaOS 3.x, drawn and handled inside a
 * window by the program (the display only draws the window frame).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 *   struct AGadList *gl = ag_new(win);
 *   struct AGadget *name = ag_add(gl, STRING_KIND, 100, 10, 200, 0, "Nazwa", ID_NAME);
 *   struct AGadget *ok = ag_add(gl, BUTTON_KIND, 10, 60, 90, 0, "Zapisz", ID_SAVE);
 *   ag_render(gl);
 *   for (;;) { struct AIntuiMessage *m = aeth_wait_imsg(); struct AGadEvent ev;
 *              if (ag_handle(gl, m, &ev)) switch (ev.id) { ... } }
 *
 * Height 0 = the standard height for the font. Labels go left of the gadget (checkboxes: right).
 * Text is UTF-8; string gadgets edit by characters. The window needs IDCMP_MOUSEBUTTONS,
 * IDCMP_MOUSEMOVE, IDCMP_VANILLAKEY and IDCMP_RAWKEY (AG_IDCMP).
 */
#ifndef AETHER_GADTOOLS_H
#define AETHER_GADTOOLS_H

#include <aether/intuition.h>

enum
{
    BUTTON_KIND = 1,
    CHECKBOX_KIND,
    CYCLE_KIND,
    STRING_KIND,
    INTEGER_KIND,
    SLIDER_KIND,
    LISTVIEW_KIND,
    TEXT_KIND,
    MX_KIND,               /* radio buttons, one per label, stacked */
};

#define AG_IDCMP (IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_VANILLAKEY | IDCMP_RAWKEY)

struct AGadget
{
    int   kind, id;
    int   x, y, w, h;
    char  label[96];
    int   disabled;
    /* value: checkbox 0/1, cycle and mx the index, slider the level, listview the selection,
     * integer the number */
    long  value;
    long  min, max;                 /* slider, integer */
    const char **labels;            /* cycle, mx, listview: the entries */
    int   nlabels;
    int   top;                      /* listview: first visible entry */
    char *text;                     /* string, integer, text kind */
    int   maxchars;
    int   cursor, scroll;           /* string: in bytes */
    int   secret;                   /* string: show dots (passwords) */
    void *user;
};

struct AGadList
{
    struct AWindow  *win;
    struct AFont    *font;
    struct AGadget  *gads[64];
    int              n;
    struct AGadget  *pressed;       /* the button held down */
    struct AGadget  *active;        /* the string gadget with the cursor */
    int              drag_off;      /* slider / list scroller drag */
    int              drag_kind;     /* 1 slider knob, 2 list scroller */
};

/* what ag_handle reports: a gadget changed (as GADGETUP); for listviews dbl = a double click */
struct AGadEvent
{
    struct AGadget *gad;
    int             id;
    long            value;
    int             dbl;
};

struct AGadList *ag_new(struct AWindow *win);
void             ag_free(struct AGadList *gl);
struct AGadget  *ag_add(struct AGadList *gl, int kind, int x, int y, int w, int h, const char *label, int id);
int              ag_std_height(struct AGadList *gl);          /* a button's height for the font */
int              ag_label_width(struct AGadList *gl, const char *label);

void ag_set_labels(struct AGadget *g, const char **labels, int n);      /* cycle, mx, listview */
void ag_set_text(struct AGadList *gl, struct AGadget *g, const char *text);
const char *ag_text(struct AGadget *g);
void ag_set_value(struct AGadList *gl, struct AGadget *g, long value);
void ag_set_range(struct AGadget *g, long min, long max);
void ag_disable(struct AGadList *gl, struct AGadget *g, int disabled);
void ag_activate(struct AGadList *gl, struct AGadget *g);               /* the cursor into a string gadget */

void ag_render(struct AGadList *gl);                                     /* all, then refresh */
void ag_draw(struct AGadList *gl, struct AGadget *g);                    /* one, then refresh it */
/* 1 when the message changed a gadget (ev filled); messages for gadgets are eaten */
int  ag_handle(struct AGadList *gl, const struct AIntuiMessage *m, struct AGadEvent *ev);

/* Requesters (modal, as intuition's EasyRequest): buttons "Tak|Nie"; returns 1 for the first,
 * 2.. for the next ones and 0 for the last (rightmost) one, as on the Amiga; -1 without a display.
 * Messages for the program's other windows that come meanwhile are dropped (they get redrawn). */
int ag_easy_request(const char *title, const char *text, const char *buttons);
/* a line of text: 1 = OK (buf holds it), 0 = cancelled */
int ag_string_request(const char *title, const char *text, char *buf, size_t size, int secret);

#endif
