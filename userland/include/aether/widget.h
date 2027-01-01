/*
 * AetherOS libaether — widgets: typed objects with a class table of functions (draw, measure,
 * arrange, input), inheritance by embedding, signals with connections, and layout groups that
 * place their children by themselves — what BOOPSI and ReAction (layout.gadget, window.class) give
 * on AmigaOS 3.2, in plain C without tag lists.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 *   AWidget *name = aw_string("", 64);
 *   AWidget *vol  = aw_slider(0, 64, 32);
 *   AWidget *num  = aw_integer(0, 64, 32);
 *   aw_link(vol, num);  aw_link(num, vol);                 // the slider and the number follow each other
 *   AWidget *root = aw_vgroup(0,
 *       aw_labeled("Nazwa", name),
 *       aw_labeled("Głośność", aw_hgroup(0, vol, num, NULL)),
 *       aw_hgroup(AW_EQUAL, aw_button("Zapisz", ID_SAVE), aw_space(), aw_button("Anuluj", ID_CANCEL), NULL),
 *       NULL);
 *   AWWindow *w = aw_window_open("Przykład", root, AW_CLOSE | AW_SIZE);
 *   for (AWEvent ev; aw_window_wait(w, &ev); ) if (ev.id == ID_SAVE) ...
 *
 * The window takes the size its contents need for the screen font and lays them out again when it
 * is resized. Tab moves between text fields. Text is UTF-8.
 */
#ifndef AETHER_WIDGET_H
#define AETHER_WIDGET_H

#include <aether/intuition.h>

typedef struct AWidget AWidget;
typedef struct AWWindow AWWindow;

/* what a widget gets: mouse positions inside the window */
typedef struct
{
    enum { AWE_DOWN, AWE_UP, AWE_MOVE, AWE_KEY, AWE_TEXT, AWE_WHEEL } type;
    int      x, y;
    uint32_t code;              /* AWE_KEY: the Linux key code; AWE_WHEEL: +1 down / -1 up */
    uint32_t qual;
    char     text[8];           /* AWE_TEXT: UTF-8 */
    uint32_t secs, micros;
} AWInput;

/* what the program gets */
typedef struct
{
    AWidget *src;               /* NULL: the window (close, menu) */
    int      id;
    long     value;
    int      dbl;               /* a double click in a list */
    enum { AWV_CHANGED = 1, AWV_CLOSE, AWV_MENU, AWV_KEY } kind;
    uint32_t menu;              /* AWV_MENU: the code */
    uint16_t menu_flags;
    const struct AIntuiMessage *msg;   /* AWV_KEY: the message no widget took */
} AWEvent;

/* the class: what makes a widget a button or a group; NULL entries come from the super class */
typedef struct AWClass
{
    const char *name;
    const struct AWClass *super;
    size_t size;                                             /* of the instance */
    void (*measure)(AWidget *w, int *minw, int *minh);
    void (*arrange)(AWidget *w);                             /* x, y, w, h are set: place the children */
    void (*draw)(AWidget *w, struct ARastPort *rp);
    int  (*input)(AWidget *w, const AWInput *in);            /* 1 = taken */
    void (*set_value)(AWidget *w, long v);                   /* for links and aw_set */
    long (*get_value)(AWidget *w);
    void (*focus)(AWidget *w, int on);                       /* text fields */
    void (*destroy)(AWidget *w);
    void (*set_text)(AWidget *w, const char *text);          /* for aw_set_text / aw_get_text */
    const char *(*get_text)(AWidget *w);
    /* a container that shows only part of a child (virtual): 1 and the rectangle to clip kid to */
    int  (*clip_kid)(AWidget *w, int kid, int *x0, int *y0, int *x1, int *y1);
} AWClass;

typedef void (*AWSignal)(AWidget *src, long value, void *user);

struct AWConn { AWSignal fn; void *user; AWidget *target; struct AWConn *next; };

/* every widget begins with this (a subclass embeds it first) */
struct AWidget
{
    const AWClass *cls;
    AWWindow *win;
    AWidget  *parent;
    AWidget **kids;
    int       nkids;
    int       x, y, w, h;
    int       hstretch, vstretch;   /* takes free room across / down (0 = keeps its minimum) */
    int       minw, minh;       /* at least this big (aw_min_size) */
    int       disabled;
    int       hidden;           /* not drawn and not reached (a page not shown) */
    int       focusable;        /* 1: takes the keys; 2: takes Tab too (text editor) */
    int       id;
    char     *label;            /* aw_labeled: shown left of it by the group */
    struct AWConn *conns;
    void     *user;
};

/* group flags */
#define AW_EQUAL    1           /* children of equal size (button rows) */
#define AW_FRAME    2           /* a framed group (with aw_group_title: the title on the frame) */

/* window flags */
#define AW_CLOSE    1
#define AW_SIZE     2

/* layout */
AWidget *aw_vgroup(int flags, ...);                  /* children, NULL at the end */
AWidget *aw_hgroup(int flags, ...);
AWidget *aw_group_title(AWidget *group, const char *title);
AWidget *aw_labeled(const char *label, AWidget *w);  /* a label in the group's label column */
AWidget *aw_space(void);                             /* takes free room */
AWidget *aw_stretch(AWidget *w, int across, int down);   /* change what it takes */
AWidget *aw_min_size(AWidget *w, int width, int height);  /* at least this big (0 = its own) */

/* widgets */
AWidget *aw_button(const char *text, int id);
AWidget *aw_checkbox(const char *text, int checked);
AWidget *aw_chooser(const char **labels, int n, int selected);      /* the 3.x cycle gadget */
AWidget *aw_string(const char *text, int maxchars);
AWidget *aw_password(int maxchars);
AWidget *aw_integer(long min, long max, long value);
AWidget *aw_slider(long min, long max, long value);
AWidget *aw_list(const char **items, int n, int rows);              /* listbrowser */
AWidget *aw_label(const char *text);                                 /* plain text */
AWidget *aw_text(const char *text);                                  /* text in a recessed box */
AWidget *aw_radio(const char **labels, int n, int selected);         /* MX */

AWidget *aw_id(AWidget *w, int id);                  /* the id events carry */

/* values (typed): numbers for checkbox, chooser, integer, slider, list, radio; text for the rest */
void        aw_set(AWidget *w, long value);
long        aw_get(AWidget *w);
void        aw_set_text(AWidget *w, const char *text);
const char *aw_get_text(AWidget *w);
void        aw_set_items(AWidget *w, const char **items, int n);     /* list, chooser, radio */
void        aw_disable(AWidget *w, int disabled);
void        aw_focus(AWidget *w);
int         aw_has_focus(AWidget *w);

/* signals: called when the user changes the widget; aw_link copies the value into another */
void aw_connect(AWidget *src, AWSignal fn, void *user);
void aw_link(AWidget *src, AWidget *target);

/* the window */
AWWindow *aw_window_open(const char *title, AWidget *root, int flags);
AWWindow *aw_window_open_at(const char *title, AWidget *root, int flags, int x, int y);
struct AWindow *aw_window_win(AWWindow *w);
void      aw_window_close(AWWindow *w);              /* frees the widgets too */
void      aw_window_redraw(AWWindow *w);
/* handle one message (1 = an event for the program in *ev) */
int       aw_window_handle(AWWindow *w, const struct AIntuiMessage *m, AWEvent *ev);
/* wait for the next event of this window; 0 when the display is gone */
int       aw_window_wait(AWWindow *w, AWEvent *ev);
/* the same, at most ms milliseconds: -1 when the time ran out */
int       aw_window_wait_timeout(AWWindow *w, AWEvent *ev, int ms);
void      aw_set_secret(AWidget *w, int on);           /* a text field shows bullets (passwords) */

/* for classes outside libaether */
AWidget *aw_new(const AWClass *cls);
void     aw_add(AWidget *group, AWidget *child);
void     aw_redraw(AWidget *w);                       /* draw one widget and show it */
void     aw_changed(AWidget *w, long value);          /* signals, links, the event for the program */
void     aw_changed_dbl(AWidget *w, long value, int dbl);   /* the same, marked as a double click */
struct AFont *aw_font(void);
int      aw_shown(AWidget *w);                        /* it and all its parents are not hidden */
void     aw_relayout(AWWindow *w);
void     aw_unfocus(AWidget *any);                    /* no widget of its window has the keys */                    /* lay the window out again and draw it */

#endif
