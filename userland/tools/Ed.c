/*
 * AetherOS SYS:Tools/Ed — a text editor in a window: UTF-8, selection with the mouse and Shift,
 * the clipboard, undo, find and replace, go to line; the position in the screen title.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 *   Ed [FILE]        FILE: an Amiga path (Work:Notatki.txt) or a Linux path
 */
#define _GNU_SOURCE
#include <aether/dos.h>
#include <aether/gadtools.h>
#include <aether/intuition.h>

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define TABW 8
#define UNDO_MAX 100

static struct AWindow *win;
static struct AFont *font;
static char **L;                 /* the lines, UTF-8, without '\n' */
static int nl, capl;
static int cl, cb;               /* the cursor: line, byte */
static int al, ab, sel;          /* the selection's other end */
static int top, left;            /* the first line and column shown */
static int want_col = -1;        /* the column kept by Up / Down */
static int modified, crlf;
static char apath[AETHER_PATH_MAX], hpath[AETHER_PATH_MAX];
static char findtext[256], repltext[256];
static int dragging;
static uint32_t last_s, last_m;

/* ------------------------------------------------------------------ text */

static void ensure(int n)
{
    if (n > capl)
    {
        capl = n * 2 + 16;
        L = realloc(L, (size_t)capl * sizeof(char *));
    }
}

static void clear_text(void)
{
    for (int i = 0; i < nl; i++)
        free(L[i]);
    nl = 0;
    ensure(1);
    L[nl++] = strdup("");
    cl = cb = al = ab = sel = top = left = 0;
}

static void set_text(const char *t, size_t len)
{
    for (int i = 0; i < nl; i++)
        free(L[i]);
    nl = 0;
    crlf = 0;
    const char *p = t, *end = t + len;
    for (;;)
    {
        const char *e = memchr(p, '\n', (size_t)(end - p));
        size_t l = e ? (size_t)(e - p) : (size_t)(end - p);
        if (l && p[l - 1] == '\r')
        {
            l--;
            crlf = 1;
        }
        ensure(nl + 1);
        L[nl] = malloc(l + 1);
        memcpy(L[nl], p, l);
        L[nl][l] = 0;
        nl++;
        if (!e)
            break;
        p = e + 1;
    }
    if (!nl)
    {
        ensure(1);
        L[nl++] = strdup("");
    }
}

static char *get_text(size_t *len)
{
    size_t total = 0;
    for (int i = 0; i < nl; i++)
        total += strlen(L[i]) + 2;
    char *t = malloc(total + 1), *o = t;
    for (int i = 0; i < nl; i++)
    {
        size_t l = strlen(L[i]);
        memcpy(o, L[i], l);
        o += l;
        if (i < nl - 1)
        {
            if (crlf)
                *o++ = '\r';
            *o++ = '\n';
        }
    }
    *o = 0;
    *len = (size_t)(o - t);
    return t;
}

static int next_char(const char *s, int i)
{
    if (!s[i]) return i;
    i++;
    while (s[i] && ((unsigned char)s[i] & 0xC0) == 0x80) i++;
    return i;
}

static int prev_char(const char *s, int i)
{
    if (i <= 0) return 0;
    i--;
    while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80) i--;
    return i;
}

/* the screen column of a byte in a line (tabs to the next stop) */
static int col_of(const char *s, int b)
{
    int col = 0;
    for (int i = 0; i < b && s[i];)
    {
        if (s[i] == '\t')
            col = (col / TABW + 1) * TABW;
        else
            col++;
        i = next_char(s, i);
    }
    return col;
}

static int byte_of(const char *s, int col)
{
    int c = 0, i = 0;
    while (s[i])
    {
        int w = s[i] == '\t' ? (c / TABW + 1) * TABW - c : 1;
        if (c + w > col)
            break;
        c += w;
        i = next_char(s, i);
    }
    return i;
}

/* ------------------------------------------------------------------ undo */

struct snap { char *text; size_t len; int cl, cb; };
static struct snap undo[UNDO_MAX];
static int nundo;
static int last_kind;
static time_t last_edit;

/* before a change: a copy of the text, unless the same kind of typing goes on */
static void remember(int kind)
{
    time_t now = time(NULL);
    if (kind && kind == last_kind && now - last_edit < 2)
    {
        last_edit = now;
        return;
    }
    last_kind = kind;
    last_edit = now;
    if (nundo == UNDO_MAX)
    {
        free(undo[0].text);
        memmove(&undo[0], &undo[1], (UNDO_MAX - 1) * sizeof(undo[0]));
        nundo--;
    }
    undo[nundo].text = get_text(&undo[nundo].len);
    undo[nundo].cl = cl;
    undo[nundo].cb = cb;
    nundo++;
}

static void do_undo(void)
{
    if (!nundo)
        return;
    nundo--;
    set_text(undo[nundo].text, undo[nundo].len);
    free(undo[nundo].text);
    cl = undo[nundo].cl < nl ? undo[nundo].cl : nl - 1;
    cb = undo[nundo].cb <= (int)strlen(L[cl]) ? undo[nundo].cb : 0;
    sel = 0;
    last_kind = 0;
    modified = 1;
}

/* ------------------------------------------------------------------ editing */

static void order(int *l0, int *b0, int *l1, int *b1)
{
    if (al < cl || (al == cl && ab < cb)) { *l0 = al; *b0 = ab; *l1 = cl; *b1 = cb; }
    else { *l0 = cl; *b0 = cb; *l1 = al; *b1 = ab; }
}

static char *selection_text(size_t *len)
{
    int l0, b0, l1, b1;
    order(&l0, &b0, &l1, &b1);
    size_t cap = 16;
    for (int i = l0; i <= l1; i++)
        cap += strlen(L[i]) + 1;
    char *t = malloc(cap), *o = t;
    for (int i = l0; i <= l1; i++)
    {
        int s = i == l0 ? b0 : 0, e = i == l1 ? b1 : (int)strlen(L[i]);
        memcpy(o, L[i] + s, (size_t)(e - s));
        o += e - s;
        if (i < l1)
            *o++ = '\n';
    }
    *o = 0;
    *len = (size_t)(o - t);
    return t;
}

static void delete_selection(void)
{
    if (!sel)
        return;
    int l0, b0, l1, b1;
    order(&l0, &b0, &l1, &b1);
    size_t tail = strlen(L[l1] + b1);
    char *joined = malloc((size_t)b0 + tail + 1);
    memcpy(joined, L[l0], (size_t)b0);
    memcpy(joined + b0, L[l1] + b1, tail + 1);
    for (int i = l0; i <= l1; i++)
        free(L[i]);
    L[l0] = joined;
    memmove(&L[l0 + 1], &L[l1 + 1], (size_t)(nl - l1 - 1) * sizeof(char *));
    nl -= l1 - l0;
    cl = l0;
    cb = b0;
    sel = 0;
    modified = 1;
}

/* text at the cursor; new lines split */
static void insert(const char *t, size_t len)
{
    delete_selection();
    const char *p = t, *end = t + len;
    for (;;)
    {
        const char *e = memchr(p, '\n', (size_t)(end - p));
        size_t l = e ? (size_t)(e - p) : (size_t)(end - p);
        if (l && p[l - 1] == '\r')
            l--;
        size_t have = strlen(L[cl]);
        L[cl] = realloc(L[cl], have + l + 1);
        memmove(L[cl] + cb + l, L[cl] + cb, have - (size_t)cb + 1);
        memcpy(L[cl] + cb, p, l);
        cb += (int)l;
        if (!e)
            break;
        /* split the line */
        ensure(nl + 1);
        memmove(&L[cl + 2], &L[cl + 1], (size_t)(nl - cl - 1) * sizeof(char *));
        L[cl + 1] = strdup(L[cl] + cb);
        L[cl][cb] = 0;
        nl++;
        cl++;
        cb = 0;
        p = e + 1;
    }
    modified = 1;
}

static void newline(void)
{
    /* keep the indentation of the line */
    char ind[256];
    int i = 0;
    while (L[cl][i] == ' ' || L[cl][i] == '\t')
    {
        if (i < 255) ind[i] = L[cl][i];
        i++;
    }
    ind[i < 255 ? i : 255] = 0;
    char buf[260];
    snprintf(buf, sizeof(buf), "\n%s", ind);
    insert(buf, strlen(buf));
}

static void backspace(void)
{
    if (sel) { delete_selection(); return; }
    if (cb > 0)
    {
        int p = prev_char(L[cl], cb);
        memmove(L[cl] + p, L[cl] + cb, strlen(L[cl] + cb) + 1);
        cb = p;
    }
    else if (cl > 0)
    {
        size_t a = strlen(L[cl - 1]), b = strlen(L[cl]);
        L[cl - 1] = realloc(L[cl - 1], a + b + 1);
        memcpy(L[cl - 1] + a, L[cl], b + 1);
        free(L[cl]);
        memmove(&L[cl], &L[cl + 1], (size_t)(nl - cl - 1) * sizeof(char *));
        nl--;
        cl--;
        cb = (int)a;
    }
    modified = 1;
}

static void delete_char(void)
{
    if (sel) { delete_selection(); return; }
    if (L[cl][cb])
    {
        int n = next_char(L[cl], cb);
        memmove(L[cl] + cb, L[cl] + n, strlen(L[cl] + n) + 1);
    }
    else if (cl < nl - 1)
    {
        int keep = cb;
        cl++;
        cb = 0;
        backspace();
        cb = keep;
    }
    modified = 1;
}

/* ------------------------------------------------------------------ files */

static void title(void)
{
    char t[300];
    const char *name = apath[0] ? apath : "Bez nazwy";
    snprintf(t, sizeof(t), "Ed: %s%s", name, modified ? " (zmieniony)" : "");
    aeth_set_window_title(win, t);
}

static void status(void)
{
    char s[200];
    snprintf(s, sizeof(s), "Ed    wiersz %d / %d    kolumna %d%s", cl + 1, nl, col_of(L[cl], cb) + 1,
             sel ? "    zaznaczenie" : "");
    aeth_set_screen_title(win, s);
}

static int to_host(const char *path, char *host, size_t size, int existing)
{
    if (path[0] == '/')
    {
        snprintf(host, size, "%s", path);
        return 0;
    }
    return aeth_resolve(path, existing ? ARF_EXISTING : ARF_PARENT, host, size);
}

static int load(const char *path)
{
    char host[AETHER_PATH_MAX];
    if (to_host(path, host, sizeof(host), 1) < 0)
        return -1;
    FILE *f = fopen(host, "rb");
    if (!f)
        return -1;
    size_t cap = 65536, len = 0;
    char *t = malloc(cap);
    size_t r;
    while ((r = fread(t + len, 1, cap - len, f)) > 0)
    {
        len += r;
        if (len == cap)
            t = realloc(t, cap *= 2);
    }
    fclose(f);
    set_text(t, len);
    free(t);
    snprintf(apath, sizeof(apath), "%s", path);
    snprintf(hpath, sizeof(hpath), "%s", host);
    cl = cb = top = left = 0;
    sel = modified = 0;
    for (int i = 0; i < nundo; i++)
        free(undo[i].text);
    nundo = 0;
    return 0;
}

static int save_as(const char *path)
{
    char host[AETHER_PATH_MAX], tmp[AETHER_PATH_MAX + 8];
    if (to_host(path, host, sizeof(host), 0) < 0)
        return -1;
    struct stat st;
    mode_t mode = stat(host, &st) == 0 ? (st.st_mode & 07777) : 0644;
    snprintf(tmp, sizeof(tmp), "%s.ed-tmp", host);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (fd < 0)
        return -1;
    size_t len;
    char *t = get_text(&len);
    /* a file ends with a new line */
    int ok = write(fd, t, len) == (ssize_t)len && (len == 0 || t[len - 1] == '\n' || write(fd, crlf ? "\r\n" : "\n", crlf ? 2 : 1) > 0);
    free(t);
    ok = ok && fsync(fd) == 0;
    close(fd);
    if (!ok || rename(tmp, host) < 0)
    {
        unlink(tmp);
        return -1;
    }
    snprintf(apath, sizeof(apath), "%s", path);
    snprintf(hpath, sizeof(hpath), "%s", host);
    modified = 0;
    return 0;
}

static void error(const char *what, const char *path)
{
    char msg[AETHER_PATH_MAX + 200];
    snprintf(msg, sizeof(msg), "%s\n%s\n%s", what, path, strerror(errno));
    ag_easy_request("Ed", msg, "OK");
}

/* changes not saved: 1 = go on (saved or thrown away), 0 = stay */
static int may_leave(void)
{
    if (!modified)
        return 1;
    int r = ag_easy_request("Ed", "Tekst został zmieniony.\nZapisać zmiany?", "Zapisz|Porzuć|Anuluj");
    if (r == 0)
        return 0;
    if (r == 2)
        return 1;
    char name[AETHER_PATH_MAX];
    snprintf(name, sizeof(name), "%s", apath[0] ? apath : "RAM:Bez nazwy.txt");
    if (!apath[0] && !ag_string_request("Zapisz jako", "Nazwa pliku:", name, sizeof(name), 0))
        return 0;
    if (save_as(name) < 0)
    {
        error("Nie można zapisać", name);
        return 0;
    }
    return 1;
}

/* ------------------------------------------------------------------ view */

static int rows(void) { return win->Height / font->height; }
static int cols(void) { return win->Width / font->width; }

static void keep_visible(void)
{
    if (cl < top) top = cl;
    if (cl >= top + rows()) top = cl - rows() + 1;
    if (top < 0) top = 0;
    int c = col_of(L[cl], cb);
    if (c < left) left = c;
    if (c >= left + cols() - 1) left = c - cols() + 2;
    if (left < 0) left = 0;
}

static int selected(int line, int b)
{
    if (!sel)
        return 0;
    int l0, b0, l1, b1;
    order(&l0, &b0, &l1, &b1);
    if (line < l0 || line > l1) return 0;
    if (line == l0 && b < b0) return 0;
    if (line == l1 && b >= b1) return 0;
    return 1;
}

static void render(void)
{
    struct ARastPort *rp = &win->rp;
    rp->font = font;
    rp->jam2 = 0;
    aeth_set_clip(rp, 0, 0, win->Width, win->Height);
    rp->apen = PEN_RECESS;
    aeth_rect_fill(rp, 0, 0, win->Width - 1, win->Height - 1);
    int fw = font->width, fh = font->height;
    for (int r = 0; r < rows() + 1 && top + r < nl; r++)
    {
        int line = top + r, y = r * fh;
        const char *s = L[line];
        int col = 0;
        for (int i = 0; ; )
        {
            int at_end = !s[i];
            int w = at_end ? 1 : s[i] == '\t' ? (col / TABW + 1) * TABW - col : 1;
            int x = (col - left) * fw;
            int is_sel = !at_end && selected(line, i);
            int is_cur = line == cl && i == cb;
            if (x + w * fw > 0 && x < win->Width)
            {
                if (is_sel)
                {
                    rp->apen = PEN_FILL;
                    aeth_rect_fill(rp, x, y, x + w * fw - 1, y + fh - 1);
                }
                if (is_cur)
                {
                    rp->apen = PEN_SHADOW;
                    aeth_rect_fill(rp, x, y, x + 1, y + fh - 1);
                }
                if (!at_end && s[i] != '\t')
                {
                    char one[8] = { 0 };
                    int n = next_char(s, i) - i;
                    memcpy(one, s + i, (size_t)(n < 7 ? n : 7));
                    rp->apen = is_sel ? PEN_FILLTEXT : PEN_TEXT;
                    aeth_move(rp, x + (is_cur ? 1 : 0), y + font->baseline);
                    aeth_text(rp, one, -1);
                }
            }
            if (at_end)
                break;
            col += w;
            i = next_char(s, i);
        }
    }
    aeth_refresh_window(win, 0, 0, 0, 0);
    title();
    status();
}

/* ------------------------------------------------------------------ actions */

static void move_to(int line, int b, int extend)
{
    if (extend && !sel)
    {
        al = cl;
        ab = cb;
        sel = 1;
    }
    else if (!extend)
        sel = 0;
    cl = line < 0 ? 0 : line >= nl ? nl - 1 : line;
    int len = (int)strlen(L[cl]);
    cb = b < 0 ? 0 : b > len ? len : b;
    if (sel && al == cl && ab == cb)
        sel = 0;
}

static int find_next(void)
{
    if (!findtext[0])
        return 0;
    for (int k = 0; k <= nl; k++)
    {
        int line = (cl + k) % nl;
        const char *from = L[line] + (k == 0 ? cb : 0);
        const char *hit = strcasestr(from, findtext);
        if (hit)
        {
            int b = (int)(hit - L[line]);
            move_to(line, b, 0);
            move_to(line, b + (int)strlen(findtext), 1);
            return 1;
        }
    }
    return 0;
}

enum { E_NEW = 1, E_OPEN, E_SAVE, E_SAVEAS, E_QUIT, E_UNDO, E_CUT, E_COPY, E_PASTE, E_ALL,
       E_FIND, E_NEXT, E_REPLACE, E_GOTO };
#define UD(x) ((void *)(intptr_t)(x))
static const struct ANewMenu menu[] = {
    { NM_TITLE, "Projekt", NULL, 0, 0, NULL },
    { NM_ITEM, "Nowy", "N", 0, 0, UD(E_NEW) },
    { NM_ITEM, "Otwórz…", "O", 0, 0, UD(E_OPEN) },
    { NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
    { NM_ITEM, "Zapisz", "S", 0, 0, UD(E_SAVE) },
    { NM_ITEM, "Zapisz jako…", "A", 0, 0, UD(E_SAVEAS) },
    { NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
    { NM_ITEM, "Zakończ", "Q", 0, 0, UD(E_QUIT) },
    { NM_TITLE, "Edycja", NULL, 0, 0, NULL },
    { NM_ITEM, "Cofnij", "Z", 0, 0, UD(E_UNDO) },
    { NM_ITEM, NM_BARLABEL, NULL, 0, 0, NULL },
    { NM_ITEM, "Wytnij", "X", 0, 0, UD(E_CUT) },
    { NM_ITEM, "Kopiuj", "C", 0, 0, UD(E_COPY) },
    { NM_ITEM, "Wklej", "V", 0, 0, UD(E_PASTE) },
    { NM_ITEM, "Zaznacz wszystko", "L", 0, 0, UD(E_ALL) },
    { NM_TITLE, "Szukaj", NULL, 0, 0, NULL },
    { NM_ITEM, "Znajdź…", "F", 0, 0, UD(E_FIND) },
    { NM_ITEM, "Znajdź następny", "G", 0, 0, UD(E_NEXT) },
    { NM_ITEM, "Zamień…", "R", 0, 0, UD(E_REPLACE) },
    { NM_ITEM, "Idź do wiersza…", "J", 0, 0, UD(E_GOTO) },
    { NM_END, NULL, NULL, 0, 0, NULL },
};

static int menu_pick(uint32_t code)
{
    char buf[AETHER_PATH_MAX];
    size_t len;
    switch ((intptr_t)aeth_menu_userdata(win, code))
    {
    case E_NEW:
        if (may_leave())
        {
            clear_text();
            apath[0] = hpath[0] = 0;
            modified = 0;
        }
        break;
    case E_OPEN:
        if (!may_leave())
            break;
        snprintf(buf, sizeof(buf), "%s", apath);
        if (ag_string_request("Otwórz", "Plik do otwarcia:", buf, sizeof(buf), 0) && buf[0] && load(buf) < 0)
            error("Nie można otworzyć", buf);
        break;
    case E_SAVE:
        if (apath[0])
        {
            if (save_as(apath) < 0)
                error("Nie można zapisać", apath);
            break;
        }
        /* no name yet: as Zapisz jako */
        /* fall through */
    case E_SAVEAS:
        snprintf(buf, sizeof(buf), "%s", apath[0] ? apath : "RAM:Bez nazwy.txt");
        if (ag_string_request("Zapisz jako", "Nazwa pliku:", buf, sizeof(buf), 0) && buf[0])
        {
            char host[AETHER_PATH_MAX];
            if (strcmp(buf, apath) && to_host(buf, host, sizeof(host), 1) == 0)
            {
                char msg[AETHER_PATH_MAX + 80];
                snprintf(msg, sizeof(msg), "Plik %s już istnieje.\nZastąpić go?", buf);
                if (ag_easy_request("Ed", msg, "Zastąp|Anuluj") != 1)
                    break;
            }
            if (save_as(buf) < 0)
                error("Nie można zapisać", buf);
        }
        break;
    case E_QUIT:
        if (may_leave())
            return 1;
        break;
    case E_UNDO:
        do_undo();
        break;
    case E_CUT:
    case E_COPY:
        if (sel)
        {
            char *t = selection_text(&len);
            aeth_clip_set(t, len);
            free(t);
            if ((intptr_t)aeth_menu_userdata(win, code) == E_CUT)
            {
                remember(0);
                delete_selection();
            }
        }
        break;
    case E_PASTE:
    {
        char *t = aeth_clip_get(&len);
        if (t)
        {
            remember(0);
            insert(t, len);
            free(t);
        }
        break;
    }
    case E_ALL:
        al = 0;
        ab = 0;
        cl = nl - 1;
        cb = (int)strlen(L[cl]);
        sel = nl > 1 || cb > 0;
        break;
    case E_FIND:
        if (ag_string_request("Znajdź", "Szukany tekst:", findtext, sizeof(findtext), 0) && !find_next())
            ag_easy_request("Ed", "Nie znaleziono.", "OK");
        break;
    case E_NEXT:
        if (!find_next())
            ag_easy_request("Ed", "Nie znaleziono.", "OK");
        break;
    case E_REPLACE:
        if (ag_string_request("Zamień", "Szukany tekst:", findtext, sizeof(findtext), 0) && findtext[0] &&
            ag_string_request("Zamień", "Zamień na:", repltext, sizeof(repltext), 0))
        {
            int count = 0;
            remember(0);
            cl = cb = 0;
            sel = 0;
            for (int line = 0; line < nl; line++)
            {
                char *hit;
                int from = 0;
                while ((hit = strcasestr(L[line] + from, findtext)))
                {
                    cl = line;
                    cb = (int)(hit - L[line]);
                    al = cl;
                    ab = cb + (int)strlen(findtext);
                    sel = 1;
                    insert(repltext, strlen(repltext));
                    from = cb;
                    count++;
                }
            }
            snprintf(buf, sizeof(buf), "Zamieniono: %d", count);
            ag_easy_request("Ed", buf, "OK");
        }
        break;
    case E_GOTO:
        snprintf(buf, sizeof(buf), "%d", cl + 1);
        if (ag_string_request("Idź do wiersza", "Numer wiersza:", buf, sizeof(buf), 0))
            move_to(atoi(buf) - 1, 0, 0);
        break;
    }
    keep_visible();
    render();
    return 0;
}

static void key(struct AIntuiMessage *m)
{
    int shift = (m->Qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
    int ctrl = (m->Qualifier & IEQUALIFIER_CONTROL) != 0;
    if (m->Class == IDCMP_RAWKEY)
    {
        if (m->Code & IEQUALIFIER_RELEASE)
            return;
        int c = col_of(L[cl], cb);
        switch (m->Code)
        {
        case KEY_LEFT:
            if (sel && !shift) { int l0, b0, l1, b1; order(&l0, &b0, &l1, &b1); move_to(l0, b0, 0); }
            else if (cb > 0) move_to(cl, prev_char(L[cl], cb), shift);
            else if (cl > 0) move_to(cl - 1, (int)strlen(L[cl - 1]), shift);
            want_col = -1;
            break;
        case KEY_RIGHT:
            if (sel && !shift) { int l0, b0, l1, b1; order(&l0, &b0, &l1, &b1); move_to(l1, b1, 0); }
            else if (L[cl][cb]) move_to(cl, next_char(L[cl], cb), shift);
            else if (cl < nl - 1) move_to(cl + 1, 0, shift);
            want_col = -1;
            break;
        case KEY_UP:
        case KEY_DOWN:
        case KEY_PAGEUP:
        case KEY_PAGEDOWN:
        {
            if (want_col < 0) want_col = c;
            int step = m->Code == KEY_UP ? -1 : m->Code == KEY_DOWN ? 1 : m->Code == KEY_PAGEUP ? -rows() + 1 : rows() - 1;
            int line = cl + step;
            if (line < 0) line = 0;
            if (line >= nl) line = nl - 1;
            if (m->Code == KEY_PAGEUP || m->Code == KEY_PAGEDOWN)
                top += step;
            move_to(line, byte_of(L[line], want_col), shift);
            break;
        }
        case KEY_HOME:
            move_to(ctrl ? 0 : cl, 0, shift);
            want_col = -1;
            break;
        case KEY_END:
            move_to(ctrl ? nl - 1 : cl, ctrl ? (int)strlen(L[nl - 1]) : (int)strlen(L[cl]), shift);
            want_col = -1;
            break;
        case NM_WHEEL_UP:
        case NM_WHEEL_DOWN:
            top += m->Code == NM_WHEEL_UP ? -3 : 3;
            if (top > nl - 1) top = nl - 1;
            if (top < 0) top = 0;
            render();
            return;
        default:
            return;
        }
        keep_visible();
        render();
        return;
    }
    /* VANILLAKEY: typing; Amiga+key are the menus' (the display sends those as MENUPICK) */
    if (m->Qualifier & (IEQUALIFIER_LCOMMAND | IEQUALIFIER_RCOMMAND))
        return;
    unsigned char ch = (unsigned char)m->Text[0];
    if (ch == '\r') { remember(2); newline(); }
    else if (ch == '\b') { remember(3); backspace(); }
    else if (ch == 0x7f) { remember(3); delete_char(); }
    else if (ch == '\t') { remember(1); insert("\t", 1); }
    else if (ch >= 0x20) { remember(1); insert(m->Text, strlen(m->Text)); }
    else
        return;
    want_col = -1;
    keep_visible();
    render();
}

static void mouse(struct AIntuiMessage *m)
{
    int line = top + m->MouseY / font->height;
    if (line >= nl) line = nl - 1;
    if (line < 0) line = 0;
    int col = left + (m->MouseX + font->width / 2) / font->width;
    int b = byte_of(L[line], col);
    if (m->Class == IDCMP_MOUSEBUTTONS && m->Code == SELECTDOWN)
    {
        int shift = (m->Qualifier & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
        if (!shift && line == cl && aeth_double_click(last_s, last_m, m->Seconds, m->Micros))
        {
            /* a double click: the word */
            const char *s = L[line];
            int a = b, e = b;
            while (a > 0 && (s[a - 1] == '_' || ((unsigned char)s[a - 1] >= 0x80) || isalnum((unsigned char)s[a - 1]))) a--;
            while (s[e] && (s[e] == '_' || ((unsigned char)s[e] >= 0x80) || isalnum((unsigned char)s[e]))) e++;
            move_to(line, a, 0);
            move_to(line, e, 1);
        }
        else
            move_to(line, b, shift);
        last_s = m->Seconds;
        last_m = m->Micros;
        dragging = 1;
        want_col = -1;
    }
    else if (m->Class == IDCMP_MOUSEMOVE && dragging)
        move_to(line, b, 1);
    else if (m->Class == IDCMP_MOUSEBUTTONS && m->Code == SELECTUP)
        dragging = 0;
    else if (m->Class == IDCMP_MOUSEBUTTONS && m->Code == MIDDLEDOWN)
    {
        size_t len;
        char *t = aeth_clip_get(&len);
        if (t)
        {
            move_to(line, b, 0);
            remember(0);
            insert(t, len);
            free(t);
        }
    }
    keep_visible();
    render();
}

int main(int argc, char **argv)
{
    if (aeth_intuition_open() < 0)
    {
        fprintf(stderr, "Ed: brak ekranu (aether-display)\n");
        return 20;
    }
    font = aeth_default_font();
    clear_text();
    if (argc > 1)
    {
        if (load(argv[1]) < 0)
        {
            /* a new file under that name */
            snprintf(apath, sizeof(apath), "%s", argv[1]);
        }
    }
    int sw, sh;
    aeth_screen_size(&sw, &sh);
    win = aeth_open_window(-1, -1, sw * 3 / 5, sh * 3 / 5, "Ed", WFLG_STANDARD,
                           IDCMP_VANILLAKEY | IDCMP_RAWKEY | IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_MENUPICK |
                           IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE | IDCMP_ACTIVEWINDOW);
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
        switch (m->Class)
        {
        case IDCMP_CLOSEWINDOW:
            if (may_leave())
                goto out;
            render();
            break;
        case IDCMP_NEWSIZE:
        case IDCMP_ACTIVEWINDOW:
            keep_visible();
            render();
            break;
        case IDCMP_MENUPICK:
            if (menu_pick(m->Code))
                goto out;
            break;
        case IDCMP_RAWKEY:
        case IDCMP_VANILLAKEY:
            key(m);
            break;
        case IDCMP_MOUSEBUTTONS:
        case IDCMP_MOUSEMOVE:
            mouse(m);
            break;
        }
    }
out:
    aeth_close_window(win);
    return 0;
}
