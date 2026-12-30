/*
 * AetherOS libaether — requesters: a small window in the middle of the screen with text and
 * buttons (and a string gadget), handled modally, as intuition's EasyRequest.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/gadtools.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAXB 8

static int split(char *s, char sep, char **out, int max)
{
    int n = 0;
    out[n++] = s;
    for (char *p = s; *p && n < max; p++)
        if (*p == sep)
        {
            *p = 0;
            out[n++] = p + 1;
        }
    return n;
}

static int request(const char *title, const char *text, const char *buttons, char *buf, size_t size, int secret)
{
    if (aeth_intuition_open() < 0)
        return -1;
    struct AFont *f = aeth_screen_font();
    char tcopy[2048], bcopy[256];
    char *lines[32], *btn[MAXB];
    snprintf(tcopy, sizeof(tcopy), "%s", text ? text : "");
    snprintf(bcopy, sizeof(bcopy), "%s", buttons && buttons[0] ? buttons : "OK");
    int nl = split(tcopy, '\n', lines, 32), nb = split(bcopy, '|', btn, MAXB);

    int lh = f->height + 2, w = 0, bw = 0;
    for (int i = 0; i < nl; i++)
    {
        int l = aeth_text_length(f, lines[i], -1);
        if (l > w) w = l;
    }
    for (int i = 0; i < nb; i++)
    {
        int l = aeth_text_length(f, btn[i], -1) + 24;
        if (l > bw) bw = l;
    }
    int gh = f->height + 6, pad = 12;
    int inner_w = w + 2 * pad;
    if (inner_w < nb * (bw + 10) + 2 * pad) inner_w = nb * (bw + 10) + 2 * pad;
    if (buf && inner_w < 360) inner_w = 360;
    int text_h = nl * lh;
    int inner_h = pad + text_h + (buf ? gh + 10 : 0) + 10 + gh + pad;
    int sw, sh;
    aeth_screen_size(&sw, &sh);
    struct AWindow *win = aeth_open_window((sw - inner_w) / 2, (sh - inner_h) / 2, inner_w, inner_h, title ? title : "",
                                           WFLG_DRAGBAR | WFLG_DEPTHGADGET | WFLG_ACTIVATE, AG_IDCMP);
    if (!win)
        return -1;
    struct ARastPort *rp = &win->rp;
    rp->font = f;
    rp->apen = PEN_BACKGROUND;
    aeth_rect_fill(rp, 0, 0, win->Width - 1, win->Height - 1);
    /* the text in a recessed box, as 3.x draws it */
    aeth_bevel(rp, pad / 2, pad / 2, win->Width - pad, text_h + pad, 1);
    rp->apen = PEN_TEXT;
    rp->jam2 = 0;
    for (int i = 0; i < nl; i++)
    {
        aeth_move(rp, pad, pad + i * lh + f->baseline + 1);
        aeth_text(rp, lines[i], -1);
    }
    struct AGadList *gl = ag_new(win);
    struct AGadget *str = NULL;
    if (buf)
    {
        str = ag_add(gl, STRING_KIND, pad, pad + text_h + 10, win->Width - 2 * pad, 0, "", 100);
        str->secret = secret;
        if ((int)size - 1 < str->maxchars)
            str->maxchars = (int)size - 1;
        ag_set_text(gl, str, buf);
    }
    /* buttons: the first at the left, the last at the right, the others between */
    int by = win->Height - pad - gh;
    for (int i = 0; i < nb; i++)
    {
        int x = nb == 1 ? (win->Width - bw) / 2 : pad + i * (win->Width - 2 * pad - bw) / (nb - 1);
        ag_add(gl, BUTTON_KIND, x, by, bw, gh, btn[i], i);
    }
    ag_render(gl);
    aeth_refresh_window(win, 0, 0, 0, 0);
    if (str)
        ag_activate(gl, str);

    int result = -1;
    while (result < 0)
    {
        struct AIntuiMessage *m = aeth_wait_imsg();
        if (!m)
            break;
        if (m->IDCMPWindow != win)
            continue;
        struct AGadEvent ev;
        if (m->Class == IDCMP_VANILLAKEY && !gl->active)
        {
            if (m->Text[0] == '\r') { result = nb > 1 ? 1 : 0; break; }
            if (m->Text[0] == 0x1b) { result = 0; break; }
        }
        if (ag_handle(gl, m, &ev))
        {
            if (ev.gad == str)
            {
                /* Return in the string: as the first button */
                result = nb > 1 ? 1 : 0;
                break;
            }
            int i = ev.id;
            result = i == nb - 1 ? 0 : i + 1;
        }
    }
    if (buf && str && result != 0)
        snprintf(buf, size, "%s", ag_text(str));
    ag_free(gl);
    aeth_close_window(win);
    return result;
}

int ag_easy_request(const char *title, const char *text, const char *buttons)
{
    return request(title, text, buttons, NULL, 0, 0);
}

int ag_string_request(const char *title, const char *text, char *buf, size_t size, int secret)
{
    return request(title, text, "OK|Anuluj", buf, size, secret) == 1;
}
