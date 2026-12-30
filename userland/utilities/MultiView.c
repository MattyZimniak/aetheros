/*
 * AetherOS SYS:Utilities/MultiView — shows a file by its type: text (scrolling, copy) or a picture
 * (PNG, JPEG, GIF, BMP, PSD, TGA through stb_image; IFF ILBM of the Amiga decoded here), scaled to
 * the window.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 *   MultiView [FILE]
 */
#define _GNU_SOURCE
#include <aether/dos.h>
#include <aether/filetype.h>
#include <aether/gadtools.h>
#include <aether/intuition.h>

#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

static struct AWindow *win;
static struct AFont *font;
static char apath[AETHER_PATH_MAX];
static struct aeth_filetype ft;

/* text */
static char **lines;
static int nlines, top, left;
/* picture: 0xRRGGBB */
static uint32_t *img;
static int iw, ih, fit = 1;
static char message[300];

/* ------------------------------------------------------------------ IFF ILBM */

static uint32_t be32(const unsigned char *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static int be16(const unsigned char *p) { return p[0] << 8 | p[1]; }

/* the Amiga's own picture format: bitplanes, ByteRun1 compression, a colour map; EHB too */
static uint32_t *load_ilbm(const unsigned char *d, size_t n, int *w, int *h)
{
    if (n < 12 || memcmp(d, "FORM", 4) || memcmp(d + 8, "ILBM", 4))
        return NULL;
    int width = 0, height = 0, planes = 0, comp = 0, mask = 0, ehb = 0;
    uint32_t cmap[256] = { 0 };
    int ncolors = 0;
    const unsigned char *body = NULL;
    size_t body_len = 0;
    for (size_t off = 12; off + 8 <= n;)
    {
        uint32_t len = be32(d + off + 4);
        const unsigned char *c = d + off + 8;
        if (off + 8 + len > n)
            len = (uint32_t)(n - off - 8);
        if (!memcmp(d + off, "BMHD", 4) && len >= 20)
        {
            width = be16(c);
            height = be16(c + 2);
            planes = c[8];
            mask = c[9];
            comp = c[10];
        }
        else if (!memcmp(d + off, "CMAP", 4))
        {
            ncolors = (int)(len / 3) > 256 ? 256 : (int)(len / 3);
            for (int i = 0; i < ncolors; i++)
                cmap[i] = (uint32_t)c[i * 3] << 16 | (uint32_t)c[i * 3 + 1] << 8 | c[i * 3 + 2];
        }
        else if (!memcmp(d + off, "CAMG", 4) && len >= 4)
            ehb = (be32(c) & 0x80) != 0;
        else if (!memcmp(d + off, "BODY", 4))
        {
            body = c;
            body_len = len;
        }
        off += 8 + len + (len & 1);
    }
    if (!body || width <= 0 || height <= 0 || planes < 1 || planes > 8 || width > 16384 || height > 16384)
        return NULL;
    if (ehb && planes == 6)
        for (int i = 0; i < 32; i++)
            cmap[32 + i] = (cmap[i] >> 1) & 0x7F7F7F;
    int rowbytes = ((width + 15) / 16) * 2, nplanes = planes + (mask == 1 ? 1 : 0);
    uint32_t *px = calloc((size_t)width * height, 4);
    unsigned char *row = malloc((size_t)rowbytes * nplanes);
    size_t pos = 0;
    for (int y = 0; y < height; y++)
    {
        /* one row of every plane */
        for (int p = 0; p < nplanes; p++)
        {
            unsigned char *dst = row + p * rowbytes;
            if (comp == 1)
            {
                int got = 0;
                while (got < rowbytes && pos < body_len)
                {
                    signed char c = (signed char)body[pos++];
                    if (c >= 0)
                        for (int k = 0; k <= c && got < rowbytes && pos < body_len; k++)
                            dst[got++] = body[pos++];
                    else if (c != -128 && pos < body_len)
                    {
                        unsigned char v = body[pos++];
                        for (int k = 0; k < 1 - c && got < rowbytes; k++)
                            dst[got++] = v;
                    }
                }
            }
            else
            {
                size_t take = pos + (size_t)rowbytes <= body_len ? (size_t)rowbytes : body_len - pos;
                memcpy(dst, body + pos, take);
                pos += take;
            }
        }
        for (int x = 0; x < width; x++)
        {
            int v = 0;
            for (int p = 0; p < planes; p++)
                if (row[p * rowbytes + x / 8] & (0x80 >> (x % 8)))
                    v |= 1 << p;
            px[(size_t)y * width + x] = planes == 8 && !ncolors ? (uint32_t)(v * 0x010101) : cmap[v & 255];
        }
    }
    free(row);
    *w = width;
    *h = height;
    return px;
}

/* ------------------------------------------------------------------ loading */

static int to_host(const char *path, char *host, size_t size)
{
    if (path[0] == '/')
    {
        snprintf(host, size, "%s", path);
        return 0;
    }
    return aeth_resolve(path, ARF_EXISTING, host, size);
}

static void unload(void)
{
    for (int i = 0; i < nlines; i++)
        free(lines[i]);
    free(lines);
    lines = NULL;
    nlines = top = left = 0;
    free(img);
    img = NULL;
    message[0] = 0;
}

static int load(const char *path)
{
    char host[AETHER_PATH_MAX];
    unload();
    snprintf(apath, sizeof(apath), "%s", path);
    if (to_host(path, host, sizeof(host)) < 0)
    {
        snprintf(message, sizeof(message), "Nie mogę znaleźć %s", path);
        return -1;
    }
    aeth_filetype(host, &ft);
    FILE *f = fopen(host, "rb");
    if (!f)
    {
        snprintf(message, sizeof(message), "Nie mogę otworzyć %s", path);
        return -1;
    }
    size_t cap = 1 << 16, len = 0, r;
    unsigned char *d = malloc(cap);
    while ((r = fread(d + len, 1, cap - len, f)) > 0)
    {
        len += r;
        if (len == cap)
            d = realloc(d, cap *= 2);
        if (len > (size_t)256 << 20)
            break;
    }
    fclose(f);
    if (ft.group == FTG_IMAGE)
    {
        int n;
        unsigned char *rgba = stbi_load_from_memory(d, (int)len, &iw, &ih, &n, 3);
        if (rgba)
        {
            img = malloc((size_t)iw * ih * 4);
            for (size_t i = 0; i < (size_t)iw * ih; i++)
                img[i] = (uint32_t)rgba[i * 3] << 16 | (uint32_t)rgba[i * 3 + 1] << 8 | rgba[i * 3 + 2];
            stbi_image_free(rgba);
        }
        else
            img = load_ilbm(d, len, &iw, &ih);
        if (!img)
            snprintf(message, sizeof(message), "%s: ten obraz nie daje się odczytać", ft.desc);
    }
    else if (ft.group == FTG_TEXT || ft.group == FTG_SCRIPT || ft.group == FTG_DOCUMENT || !strcmp(ft.name, "text"))
    {
        /* lines, tabs expanded; carriage returns dropped */
        const char *p = (const char *)d, *end = p + len;
        while (p < end)
        {
            const char *e = memchr(p, '\n', (size_t)(end - p));
            size_t l = e ? (size_t)(e - p) : (size_t)(end - p);
            char *s = malloc(l * 8 + 1);
            size_t o = 0;
            int col = 0;
            for (size_t i = 0; i < l; i++)
            {
                char c = p[i];
                if (c == '\r')
                    continue;
                if (c == '\t')
                {
                    do s[o++] = ' '; while (++col % 8);
                    continue;
                }
                s[o++] = c;
                if (((unsigned char)c & 0xC0) != 0x80)
                    col++;
            }
            s[o] = 0;
            lines = realloc(lines, (size_t)(nlines + 1) * sizeof(char *));
            lines[nlines++] = s;
            if (!e)
                break;
            p = e + 1;
        }
    }
    else
        snprintf(message, sizeof(message), "%s: MultiView nie umie tego pokazać", ft.desc);
    free(d);
    return 0;
}

/* ------------------------------------------------------------------ drawing */

static void render(void)
{
    struct ARastPort *rp = &win->rp;
    int W = win->Width, H = win->Height;
    aeth_set_clip(rp, 0, 0, W, H);
    rp->font = font;
    rp->jam2 = 0;
    if (img)
    {
        rp->apen = 0x555555;
        aeth_rect_fill(rp, 0, 0, W - 1, H - 1);
        /* scaled to fit, keeping the proportions; never larger than 1:1 unless asked */
        double s = (double)W / iw < (double)H / ih ? (double)W / iw : (double)H / ih;
        if (!fit || s > 1.0)
            s = fit ? (s > 1.0 ? 1.0 : s) : 1.0;
        int dw = (int)(iw * s), dh = (int)(ih * s);
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        int ox = (W - dw) / 2, oy = (H - dh) / 2;
        for (int y = 0; y < dh; y++)
        {
            int py = oy + y;
            if (py < 0 || py >= H)
                continue;
            uint32_t *out = rp->pixels + (size_t)py * rp->stride;
            int sy0 = (int)(y / s), sy1 = (int)((y + 1) / s);
            if (sy1 <= sy0) sy1 = sy0 + 1;
            if (sy1 > ih) sy1 = ih;
            for (int x = 0; x < dw; x++)
            {
                int px = ox + x;
                if (px < 0 || px >= W)
                    continue;
                int sx0 = (int)(x / s), sx1 = (int)((x + 1) / s);
                if (sx1 <= sx0) sx1 = sx0 + 1;
                if (sx1 > iw) sx1 = iw;
                /* shrinking: the average of the pixels it covers (at most 4x4 of them) */
                unsigned r = 0, g = 0, b = 0, cnt = 0;
                int stepy = (sy1 - sy0) > 4 ? (sy1 - sy0) / 4 : 1, stepx = (sx1 - sx0) > 4 ? (sx1 - sx0) / 4 : 1;
                for (int yy = sy0; yy < sy1; yy += stepy)
                    for (int xx = sx0; xx < sx1; xx += stepx)
                    {
                        uint32_t c = img[(size_t)yy * iw + xx];
                        r += c >> 16 & 255; g += c >> 8 & 255; b += c & 255; cnt++;
                    }
                out[px] = cnt ? (r / cnt) << 16 | (g / cnt) << 8 | (b / cnt) : 0;
            }
        }
    }
    else
    {
        rp->apen = PEN_RECESS;
        aeth_rect_fill(rp, 0, 0, W - 1, H - 1);
        rp->apen = PEN_TEXT;
        if (message[0])
        {
            aeth_move(rp, 10, 10 + font->baseline);
            aeth_text(rp, message, -1);
        }
        int rows = H / font->height;
        for (int r = 0; r < rows + 1 && top + r < nlines; r++)
        {
            const char *s = lines[top + r];
            /* the horizontal scroll: skip `left` characters */
            int k = 0;
            for (int c = 0; s[k] && c < left; c++)
                do k++; while (s[k] && ((unsigned char)s[k] & 0xC0) == 0x80);
            aeth_move(rp, 4, r * font->height + font->baseline);
            aeth_text(rp, s + k, -1);
        }
    }
    aeth_refresh_window(win, 0, 0, 0, 0);
    char t[AETHER_PATH_MAX + 100];
    if (img)
        snprintf(t, sizeof(t), "MultiView: %s  (%dx%d)", apath, iw, ih);
    else
        snprintf(t, sizeof(t), "MultiView: %s", apath[0] ? apath : "");
    aeth_set_window_title(win, t);
    char st[200];
    snprintf(st, sizeof(st), "MultiView    %s%s", ft.desc, nlines ? "" : "");
    if (nlines)
        snprintf(st, sizeof(st), "MultiView    %s    wiersze %d–%d z %d", ft.desc, top + 1,
                 top + H / font->height < nlines ? top + H / font->height : nlines, nlines);
    aeth_set_screen_title(win, st);
}

/* ------------------------------------------------------------------ menus */

enum { V_OPEN = 1, V_EDIT, V_QUIT, V_COPY, V_FIT, V_ABOUT };
#define UD(x) ((void *)(intptr_t)(x))
static const struct ANewMenu menu[] = {
    { NM_TITLE, "Projekt", NULL, 0, 0, NULL },
    { NM_ITEM, "Otwórz…", "O", 0, 0, UD(V_OPEN) },
    { NM_ITEM, "Edytuj w Ed", "E", 0, 0, UD(V_EDIT) },
    { NM_ITEM, "Informacje…", "I", 0, 0, UD(V_ABOUT) },
    { NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
    { NM_ITEM, "Zakończ", "Q", 0, 0, UD(V_QUIT) },
    { NM_TITLE, "Edycja", NULL, 0, 0, NULL },
    { NM_ITEM, "Kopiuj tekst", "C", 0, 0, UD(V_COPY) },
    { NM_TITLE, "Widok", NULL, 0, 0, NULL },
    { NM_ITEM, "Dopasuj do okna", NULL, CHECKIT | CHECKED | MENUTOGGLE, 0, UD(V_FIT) },
    { NM_END, NULL, NULL, 0, 0, NULL },
};

static int pick(uint32_t code, uint16_t flags)
{
    char buf[AETHER_PATH_MAX];
    switch ((intptr_t)aeth_menu_userdata(win, code))
    {
    case V_OPEN:
        snprintf(buf, sizeof(buf), "%s", apath);
        if (ag_string_request("Otwórz", "Plik do pokazania:", buf, sizeof(buf), 0) && buf[0])
            load(buf);
        break;
    case V_EDIT:
    {
        char ed[AETHER_PATH_MAX];
        if (apath[0] && aeth_resolve("SYS:Tools/Ed", ARF_EXISTING, ed, sizeof(ed)) == 0 && fork() == 0)
        {
            setsid();
            execl(ed, "Ed", apath, (char *)NULL);
            _exit(127);
        }
        break;
    }
    case V_ABOUT:
    {
        char msg[AETHER_PATH_MAX + 200];
        if (img)
            snprintf(msg, sizeof(msg), "%s\nTyp: %s\nRozmiar: %d x %d pikseli", apath, ft.desc, iw, ih);
        else
            snprintf(msg, sizeof(msg), "%s\nTyp: %s\nWierszy: %d", apath, ft.desc, nlines);
        ag_easy_request("MultiView", msg, "OK");
        break;
    }
    case V_QUIT:
        return 1;
    case V_COPY:
        if (nlines)
        {
            size_t total = 0;
            for (int i = 0; i < nlines; i++)
                total += strlen(lines[i]) + 1;
            char *t = malloc(total + 1), *o = t;
            for (int i = 0; i < nlines; i++)
            {
                size_t l = strlen(lines[i]);
                memcpy(o, lines[i], l);
                o += l;
                *o++ = '\n';
            }
            aeth_clip_set(t, (size_t)(o - t));
            free(t);
        }
        break;
    case V_FIT:
        fit = (flags & CHECKED) != 0;
        break;
    }
    render();
    return 0;
}

int main(int argc, char **argv)
{
    if (aeth_intuition_open() < 0)
    {
        fprintf(stderr, "MultiView: brak ekranu (aether-display)\n");
        return 20;
    }
    font = aeth_default_font();
    if (argc > 1)
        load(argv[1]);
    else
        snprintf(message, sizeof(message), "Wybierz plik: Projekt › Otwórz… (Amiga+O)");
    int sw, sh, w = sw = 640, h = sh = 480;
    aeth_screen_size(&sw, &sh);
    if (img)
    {
        /* the picture's size, up to 80% of the screen */
        double s = 1.0;
        if (iw > sw * 4 / 5) s = (double)(sw * 4 / 5) / iw;
        if (ih * s > sh * 4 / 5) s = (double)(sh * 4 / 5) / ih;
        w = (int)(iw * s);
        h = (int)(ih * s);
        if (w < 200) w = 200;
        if (h < 100) h = 100;
    }
    else
    {
        w = sw * 3 / 5;
        h = sh * 3 / 5;
    }
    win = aeth_open_window(-1, -1, w, h, "MultiView", WFLG_STANDARD,
                           IDCMP_RAWKEY | IDCMP_VANILLAKEY | IDCMP_MENUPICK | IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE |
                           IDCMP_ACTIVEWINDOW);
    if (!win)
        return 20;
    aeth_set_menu(win, menu);
    render();
    for (;;)
    {
        struct AIntuiMessage *m = aeth_wait_imsg();
        if (!m)
            break;
        if (m->IDCMPWindow != win)
            continue;
        if (m->Class == IDCMP_CLOSEWINDOW)
            break;
        if (m->Class == IDCMP_MENUPICK)
        {
            if (pick(m->Code, m->MenuFlags))
                break;
            continue;
        }
        if (m->Class == IDCMP_NEWSIZE || m->Class == IDCMP_ACTIVEWINDOW)
        {
            render();
            continue;
        }
        if (m->Class == IDCMP_VANILLAKEY && (m->Text[0] == 'q' || m->Text[0] == 0x1b) &&
            !(m->Qualifier & (IEQUALIFIER_LCOMMAND | IEQUALIFIER_RCOMMAND)))
            break;
        if (m->Class == IDCMP_RAWKEY && !(m->Code & IEQUALIFIER_RELEASE) && nlines)
        {
            int rows = win->Height / font->height, old = top, oldl = left;
            switch (m->Code)
            {
            case KEY_UP: top--; break;
            case KEY_DOWN: top++; break;
            case NM_WHEEL_UP: top -= 3; break;
            case NM_WHEEL_DOWN: top += 3; break;
            case KEY_PAGEUP: top -= rows - 1; break;
            case KEY_PAGEDOWN: case KEY_SPACE: top += rows - 1; break;
            case KEY_HOME: top = 0; break;
            case KEY_END: top = nlines - rows; break;
            case KEY_LEFT: left -= 8; break;
            case KEY_RIGHT: left += 8; break;
            }
            if (top > nlines - rows) top = nlines - rows;
            if (top < 0) top = 0;
            if (left < 0) left = 0;
            if (top != old || left != oldl)
                render();
        }
    }
    aeth_close_window(win);
    return 0;
}
