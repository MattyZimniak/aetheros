/*
 * AetherOS SYS:System/Console — a console window (CON:) with a program in it, normally the Shell.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 *   Console [WINDOW=CON:x/y/w/h/Title] [WAIT] [command [args...]]      (default command: C:Shell)
 *
 * WAIT: when the program ends the window stays until its close gadget (output windows).
 *
 * The program runs on a pseudo-terminal: its output is drawn as text (a VT100 subset: cursor
 * movement, erasing, colours), keys go to it. Ctrl+C interrupts, the arrows send VT100 codes,
 * the close gadget sends end-of-file (for the Shell: EndCLI). The window closes when the
 * program ends.
 */
#define _GNU_SOURCE
#include <aether/dos.h>
#include <aether/intuition.h>

#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <pty.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

struct cell { uint32_t ch; uint8_t fg, bg, attr; };

static struct AWindow *win;
static struct AFont *font;
static struct cell *grid;
static int cols, rows, cx, cy, saved_cx, saved_cy;
static uint8_t cur_fg = 1, cur_bg = 0, cur_attr;
static int master = -1;
static pid_t child;
static int dirty_y0 = 1 << 30, dirty_y1 = -1;
static int cursor_on = 1;
/* the selection, in cells: from (sel_x0,sel_y0) to (sel_x1,sel_y1) in reading order */
static int sel_on, selecting, sel_x0, sel_y0, sel_x1, sel_y1;

/* Workbench colours first: 0 grey background, 1 black text, 2 white, 3 blue; then the ANSI ones */
static const uint32_t palette[] = {
    PEN_BACKGROUND, 0x000000, 0xFFFFFF, PEN_FILL,
    0x000000, 0xAA0000, 0x00AA00, 0xAA5500, 0x0000AA, 0xAA00AA, 0x00AAAA, 0xAAAAAA,
    0x555555, 0xFF5555, 0x55FF55, 0xFFFF55, 0x5555FF, 0xFF55FF, 0x55FFFF, 0xFFFFFF,
};
#define ANSI(n) (4 + (n))

static void mark(int y)
{
    if (y < dirty_y0) dirty_y0 = y;
    if (y > dirty_y1) dirty_y1 = y;
}

static void clear_cells(int from, int to)
{
    for (int i = from; i < to && i < cols * rows; i++)
        grid[i] = (struct cell){ ' ', cur_fg, cur_bg, 0 };
}

static void layout(void)
{
    int nc = win->Width / font->width, nr = win->Height / font->height;
    if (nc < 1) nc = 1;
    if (nr < 1) nr = 1;
    struct cell *ng = calloc((size_t)nc * nr, sizeof(*ng));
    for (int i = 0; i < nc * nr; i++)
        ng[i] = (struct cell){ ' ', 1, 0, 0 };
    if (grid)
    {
        /* keep the bottom of the old text, as a terminal does */
        int shift = cy >= nr ? cy - nr + 1 : 0;
        for (int y = 0; y < nr && y + shift < rows; y++)
            for (int x = 0; x < nc && x < cols; x++)
                ng[y * nc + x] = grid[(y + shift) * cols + x];
        cy -= shift;
        free(grid);
    }
    grid = ng;
    cols = nc;
    rows = nr;
    if (cx >= cols) cx = cols - 1;
    if (cy >= rows) cy = rows - 1;
    if (master >= 0)
    {
        struct winsize ws = { (unsigned short)rows, (unsigned short)cols, (unsigned short)win->Width, (unsigned short)win->Height };
        ioctl(master, TIOCSWINSZ, &ws);
    }
    struct ARastPort *rp = &win->rp;
    rp->apen = palette[0];
    aeth_rect_fill(rp, 0, 0, win->Width - 1, win->Height - 1);
    dirty_y0 = 0;
    dirty_y1 = rows - 1;
}

static void scroll_up(void)
{
    sel_on = selecting = 0;
    memmove(grid, grid + cols, (size_t)cols * (rows - 1) * sizeof(*grid));
    clear_cells(cols * (rows - 1), cols * rows);
    dirty_y0 = 0;
    dirty_y1 = rows - 1;
}

static void newline(void)
{
    if (cy == rows - 1)
        scroll_up();
    else
        cy++;
}

static void put_char(uint32_t ch)
{
    if (cx >= cols)
    {
        cx = 0;
        newline();
    }
    grid[cy * cols + cx] = (struct cell){ ch, cur_fg, cur_bg, cur_attr };
    mark(cy);
    cx++;
}

static void sgr(int *p, int np)
{
    if (np == 0) { cur_fg = 1; cur_bg = 0; cur_attr = 0; return; }
    for (int i = 0; i < np; i++)
    {
        int v = p[i];
        if (v == 0) { cur_fg = 1; cur_bg = 0; cur_attr = 0; }
        else if (v == 1) cur_attr |= 1;
        else if (v == 7) cur_attr |= 2;
        else if (v == 22) cur_attr &= ~1;
        else if (v == 27) cur_attr &= ~2;
        else if (v >= 30 && v <= 37) cur_fg = (uint8_t)ANSI(v - 30);
        else if (v == 39) cur_fg = 1;
        else if (v >= 40 && v <= 47) cur_bg = (uint8_t)ANSI(v - 40);
        else if (v == 49) cur_bg = 0;
        else if (v >= 90 && v <= 97) cur_fg = (uint8_t)ANSI(8 + v - 90);
        else if (v >= 100 && v <= 107) cur_bg = (uint8_t)ANSI(8 + v - 100);
    }
}

/* the VT100 subset: ESC [ params final */
static int esc_state, esc_n, esc_p[16], esc_priv;
static char utf8[4];
static int utf8_need, utf8_have;

static void csi(char f)
{
    int p0 = esc_n > 0 ? esc_p[0] : 0, p1 = esc_n > 1 ? esc_p[1] : 0;
    int n = p0 ? p0 : 1;
    mark(cy);
    switch (f)
    {
    case 'A': cy -= n; if (cy < 0) cy = 0; break;
    case 'B': cy += n; if (cy >= rows) cy = rows - 1; break;
    case 'C': cx += n; if (cx >= cols) cx = cols - 1; break;
    case 'D': cx -= n; if (cx < 0) cx = 0; break;
    case 'G': cx = n - 1; if (cx >= cols) cx = cols - 1; break;
    case 'd': cy = n - 1; if (cy >= rows) cy = rows - 1; break;
    case 'H': case 'f':
        cy = (p0 ? p0 : 1) - 1;
        cx = (p1 ? p1 : 1) - 1;
        if (cy >= rows) cy = rows - 1;
        if (cx >= cols) cx = cols - 1;
        break;
    case 'J':
        if (p0 == 2 || p0 == 3) { clear_cells(0, cols * rows); dirty_y0 = 0; dirty_y1 = rows - 1; }
        else if (p0 == 1) { clear_cells(0, cy * cols + cx + 1); dirty_y0 = 0; }
        else { clear_cells(cy * cols + cx, cols * rows); dirty_y1 = rows - 1; }
        break;
    case 'K':
        if (p0 == 2) clear_cells(cy * cols, (cy + 1) * cols);
        else if (p0 == 1) clear_cells(cy * cols, cy * cols + cx + 1);
        else clear_cells(cy * cols + cx, (cy + 1) * cols);
        break;
    case 'm': sgr(esc_p, esc_n); break;
    case 's': saved_cx = cx; saved_cy = cy; break;
    case 'u': cx = saved_cx; cy = saved_cy; break;
    case 'h': if (esc_priv && p0 == 25) cursor_on = 1; break;
    case 'l': if (esc_priv && p0 == 25) cursor_on = 0; break;
    case 'n':
        if (p0 == 6 && master >= 0)
        {
            char r[32];
            int l = snprintf(r, sizeof(r), "\x1b[%d;%dR", cy + 1, cx + 1);
            if (write(master, r, (size_t)l) < 0) { }
        }
        break;
    }
    mark(cy);
}

static void feed(const unsigned char *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
    {
        unsigned char c = s[i];
        if (esc_state == 1)
        {
            if (c == '[') { esc_state = 2; esc_n = 0; esc_priv = 0; memset(esc_p, 0, sizeof(esc_p)); continue; }
            if (c == 'c') { cur_fg = 1; cur_bg = 0; cur_attr = 0; clear_cells(0, cols * rows); cx = cy = 0; dirty_y0 = 0; dirty_y1 = rows - 1; }
            if (c == '7') { saved_cx = cx; saved_cy = cy; }
            if (c == '8') { cx = saved_cx; cy = saved_cy; }
            esc_state = 0;
            continue;
        }
        if (esc_state == 2)
        {
            if (c == '?') { esc_priv = 1; continue; }
            if (c >= '0' && c <= '9')
            {
                if (esc_n == 0) esc_n = 1;
                esc_p[esc_n - 1] = esc_p[esc_n - 1] * 10 + (c - '0');
                continue;
            }
            if (c == ';') { if (esc_n == 0) esc_n = 1; if (esc_n < 16) esc_n++; continue; }
            esc_state = 0;
            csi((char)c);
            continue;
        }
        if (utf8_need)
        {
            utf8[utf8_have++] = (char)c;
            if (utf8_have == utf8_need + 1)
            {
                const char *p = utf8;
                put_char(aeth_utf8_next(&p, utf8 + utf8_have));
                utf8_need = 0;
            }
            continue;
        }
        switch (c)
        {
        case 0x1b: esc_state = 1; break;
        case 0x9b: esc_state = 2; esc_n = 0; esc_priv = 0; memset(esc_p, 0, sizeof(esc_p)); break;  /* Amiga CSI */
        case '\r': cx = 0; break;
        case '\n': mark(cy); newline(); mark(cy); break;
        case '\b': if (cx > 0) cx--; mark(cy); break;
        case '\t': do put_char(' '); while (cx % 8 && cx < cols); break;
        case '\a': break;
        case 0x0c: clear_cells(0, cols * rows); cx = cy = 0; dirty_y0 = 0; dirty_y1 = rows - 1; break;  /* form feed: clear */
        default:
            if (c >= 0xC0)
            {
                utf8[0] = (char)c;
                utf8_have = 1;
                utf8_need = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
            }
            else if (c >= 32 && c != 0x7f)
                put_char(c);
        }
    }
}

static void sel_order(int *ax, int *ay, int *bx, int *by)
{
    if (sel_y0 < sel_y1 || (sel_y0 == sel_y1 && sel_x0 <= sel_x1))
    { *ax = sel_x0; *ay = sel_y0; *bx = sel_x1; *by = sel_y1; }
    else
    { *ax = sel_x1; *ay = sel_y1; *bx = sel_x0; *by = sel_y0; }
}

static int in_sel(int x, int y)
{
    if (!sel_on)
        return 0;
    int ax, ay, bx, by;
    sel_order(&ax, &ay, &bx, &by);
    if (y < ay || y > by)
        return 0;
    if (y == ay && x < ax)
        return 0;
    if (y == by && x > bx)
        return 0;
    return 1;
}

static void sel_dirty(void)
{
    int ax, ay, bx, by;
    sel_order(&ax, &ay, &bx, &by);
    mark(ay);
    mark(by);
}

static int put_utf8(char *o, uint32_t ch)
{
    if (ch < 0x80) { o[0] = (char)ch; return 1; }
    if (ch < 0x800) { o[0] = (char)(0xC0 | (ch >> 6)); o[1] = (char)(0x80 | (ch & 0x3F)); return 2; }
    if (ch < 0x10000) { o[0] = (char)(0xE0 | (ch >> 12)); o[1] = (char)(0x80 | ((ch >> 6) & 0x3F)); o[2] = (char)(0x80 | (ch & 0x3F)); return 3; }
    o[0] = (char)(0xF0 | (ch >> 18)); o[1] = (char)(0x80 | ((ch >> 12) & 0x3F)); o[2] = (char)(0x80 | ((ch >> 6) & 0x3F)); o[3] = (char)(0x80 | (ch & 0x3F));
    return 4;
}

/* the selected text to the clipboard: lines without their trailing spaces */
static void copy_selection(void)
{
    if (!sel_on)
        return;
    int ax, ay, bx, by;
    sel_order(&ax, &ay, &bx, &by);
    char *t = malloc((size_t)(by - ay + 1) * (size_t)(cols * 4 + 1) + 1);
    size_t len = 0;
    for (int y = ay; y <= by; y++)
    {
        int x0 = y == ay ? ax : 0, x1 = y == by ? bx : cols - 1;
        size_t line_start = len, last = len;
        for (int x = x0; x <= x1; x++)
        {
            len += (size_t)put_utf8(t + len, grid[y * cols + x].ch);
            if (grid[y * cols + x].ch != ' ')
                last = len;
        }
        len = last > line_start ? last : line_start;
        if (y < by)
            t[len++] = '\n';
    }
    aeth_clip_set(t, len);
    free(t);
}

/* the clipboard into the program, as typed (new lines as Return) */
static void paste(void)
{
    size_t len;
    char *t = aeth_clip_get(&len);
    if (!t)
        return;
    for (size_t i = 0; i < len; i++)
        if (t[i] == '\n')
            t[i] = '\r';
    size_t off = 0;
    while (off < len)
    {
        ssize_t w = write(master, t + off, len - off);
        if (w <= 0)
            break;
        off += (size_t)w;
    }
    free(t);
}

static void mouse(struct AIntuiMessage *m)
{
    int x = m->MouseX / font->width, y = m->MouseY / font->height;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= cols) x = cols - 1;
    if (y >= rows) y = rows - 1;
    if (m->Class == IDCMP_MOUSEBUTTONS && m->Code == SELECTDOWN)
    {
        if (sel_on)
        {
            sel_dirty();
            dirty_y0 = 0;
            dirty_y1 = rows - 1;
        }
        sel_on = 0;
        selecting = 1;
        sel_x0 = sel_x1 = x;
        sel_y0 = sel_y1 = y;
    }
    else if (m->Class == IDCMP_MOUSEMOVE && selecting)
    {
        int old0 = sel_y1 < sel_y0 ? sel_y1 : sel_y0, old1 = sel_y1 > sel_y0 ? sel_y1 : sel_y0;
        sel_x1 = x;
        sel_y1 = y;
        sel_on = sel_x1 != sel_x0 || sel_y1 != sel_y0;
        mark(old0);
        mark(old1);
        sel_dirty();
        for (int r = old0 < y ? old0 : y; r <= (old1 > y ? old1 : y); r++)
            mark(r);
    }
    else if (m->Class == IDCMP_MOUSEBUTTONS && m->Code == SELECTUP)
        selecting = 0;
    else if (m->Class == IDCMP_MOUSEBUTTONS && m->Code == MIDDLEDOWN)
        paste();
}

static void render(void)
{
    if (dirty_y1 < 0)
        return;
    struct ARastPort *rp = &win->rp;
    char buf[8];
    if (dirty_y0 < 0) dirty_y0 = 0;
    if (dirty_y1 >= rows) dirty_y1 = rows - 1;
    for (int y = dirty_y0; y <= dirty_y1; y++)
        for (int x = 0; x < cols; x++)
        {
            struct cell *c = &grid[y * cols + x];
            int inv = (c->attr & 2) || (cursor_on && x == cx && y == cy) || in_sel(x, y);
            uint32_t fg = palette[c->fg], bg = palette[c->bg];
            if (inv) { uint32_t t = fg; fg = bg == palette[0] ? palette[3] : bg; bg = t; if (cursor_on && x == cx && y == cy) { bg = palette[3]; fg = palette[2]; } }
            rp->apen = bg;
            aeth_rect_fill(rp, x * font->width, y * font->height, (x + 1) * font->width - 1, (y + 1) * font->height - 1);
            if (c->ch != ' ')
            {
                /* the code point back to UTF-8 for aeth_text */
                uint32_t ch = c->ch;
                int l;
                if (ch < 0x80) { buf[0] = (char)ch; l = 1; }
                else if (ch < 0x800) { buf[0] = (char)(0xC0 | (ch >> 6)); buf[1] = (char)(0x80 | (ch & 0x3F)); l = 2; }
                else if (ch < 0x10000) { buf[0] = (char)(0xE0 | (ch >> 12)); buf[1] = (char)(0x80 | ((ch >> 6) & 0x3F)); buf[2] = (char)(0x80 | (ch & 0x3F)); l = 3; }
                else { buf[0] = (char)(0xF0 | (ch >> 18)); buf[1] = (char)(0x80 | ((ch >> 12) & 0x3F)); buf[2] = (char)(0x80 | ((ch >> 6) & 0x3F)); buf[3] = (char)(0x80 | (ch & 0x3F)); l = 4; }
                rp->apen = fg;
                rp->jam2 = 0;
                aeth_move(rp, x * font->width, y * font->height + font->baseline);
                aeth_text(rp, buf, l);
                if (c->attr & 1)
                {
                    aeth_move(rp, x * font->width + 1, y * font->height + font->baseline);
                    aeth_text(rp, buf, l);
                }
            }
        }
    aeth_refresh_window(win, 0, dirty_y0 * font->height, win->Width, (dirty_y1 - dirty_y0 + 1) * font->height);
    dirty_y0 = 1 << 30;
    dirty_y1 = -1;
}

static void send_key(struct AIntuiMessage *m)
{
    const char *seq = NULL;
    if (m->Class == IDCMP_RAWKEY && !(m->Code & IEQUALIFIER_RELEASE))
    {
        switch (m->Code)
        {
        case KEY_UP: seq = "\x1b[A"; break;
        case KEY_DOWN: seq = "\x1b[B"; break;
        case KEY_RIGHT: seq = "\x1b[C"; break;
        case KEY_LEFT: seq = "\x1b[D"; break;
        case KEY_HOME: seq = "\x1b[H"; break;
        case KEY_END: seq = "\x1b[F"; break;
        case KEY_PAGEUP: seq = "\x1b[5~"; break;
        case KEY_PAGEDOWN: seq = "\x1b[6~"; break;
        case KEY_INSERT: seq = "\x1b[2~"; break;
        }
        if (seq && write(master, seq, strlen(seq)) < 0) { }
        return;
    }
    if (m->Class == IDCMP_VANILLAKEY)
    {
        const char *t = m->Text;
        char c = t[0];
        if (c == '\b')
            t = "\x7f";                        /* the line discipline's erase */
        else if (c == '\x7f')
            t = "\x1b[3~";                     /* Delete */
        if (write(master, t, strlen(t)) < 0) { }
    }
}

int main(int argc, char **argv)
{
    int x = -1, y = -1, w = 640, h = 320;
    char title[128] = "AetherOS Shell";
    int argi = 1;
    if (argi < argc && !strncasecmp(argv[argi], "WINDOW=", 7))
    {
        /* CON:x/y/w/h/Title */
        const char *s = argv[argi] + 7;
        if (!strncasecmp(s, "CON:", 4))
            s += 4;
        int px, py, pw, ph, consumed = 0;
        if (sscanf(s, "%d/%d/%d/%d/%n", &px, &py, &pw, &ph, &consumed) >= 4)
        {
            x = px; y = py; w = pw; h = ph;
            if (consumed && s[consumed])
                snprintf(title, sizeof(title), "%s", s + consumed);
        }
        argi++;
    }

    int wait_close = 0;
    if (argi < argc && !strcasecmp(argv[argi], "WAIT"))
    {
        wait_close = 1;
        argi++;
    }

    font = aeth_default_font();
    if (!font || aeth_intuition_open() < 0)
    {
        fprintf(stderr, "Console: brak ekranu (aether-display) albo czcionki\n");
        return 20;
    }
    win = aeth_open_window(x, y, w, h, title, WFLG_STANDARD, IDCMP_VANILLAKEY | IDCMP_RAWKEY | IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE |
                                                                            IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE);
    if (!win)
        return 20;
    win->rp.font = font;
    layout();

    struct winsize ws = { (unsigned short)rows, (unsigned short)cols, 0, 0 };
    child = forkpty(&master, NULL, NULL, &ws);
    if (child < 0)
        return 20;
    if (child == 0)
    {
        setenv("TERM", "vt100", 1);
        setenv("LANG", "C.UTF-8", 1);
        if (argi < argc)
        {
            char host[AETHER_PATH_MAX];
            const char *prog = argv[argi];
            if (aeth_resolve(prog, ARF_EXISTING, host, sizeof(host)) == 0 ||
                (snprintf(host, sizeof(host), "%s", ""), 0))
                execv(host, argv + argi);
            execvp(prog, argv + argi);
        }
        else
        {
            char host[AETHER_PATH_MAX];
            if (aeth_resolve("C:Shell", ARF_EXISTING, host, sizeof(host)) == 0)
                execl(host, "Shell", (char *)NULL);
        }
        fprintf(stderr, "Console: nie mogę uruchomić programu\n");
        _exit(127);
    }
    struct termios tio;
    if (tcgetattr(master, &tio) == 0)
    {
        tio.c_iflag |= IUTF8;                 /* Backspace erases a whole UTF-8 character */
        tcsetattr(master, TCSANOW, &tio);
    }
    fcntl(master, F_SETFL, O_NONBLOCK);

    int status = 0, done = 0;
    while (!done)
    {
        struct pollfd pfd[2] = { { master, POLLIN, 0 }, { aeth_intuition_fd(), POLLIN, 0 } };
        render();
        if (poll(pfd, 2, -1) < 0 && errno != EINTR)
            break;
        if (pfd[0].revents & (POLLIN | POLLHUP | POLLERR))
        {
            unsigned char buf[8192];
            ssize_t n = read(master, buf, sizeof(buf));
            if (n > 0)
                feed(buf, (size_t)n);
            else if (n < 0 && errno != EAGAIN && errno != EINTR)
                done = 1;                     /* the program ended */
            else if (n == 0)
                done = 1;
        }
        if (pfd[1].revents & POLLIN)
        {
            struct AIntuiMessage *m;
            while ((m = aeth_get_imsg()))
            {
                if (m->Class == IDCMP_CLOSEWINDOW)
                {
                    /* end-of-file at the start of a line: the Shell ends (EndCLI) */
                    if (write(master, "\x15\x04", 2) < 0) { }
                }
                else if (m->Class == IDCMP_NEWSIZE)
                    layout();
                else if (m->Class == IDCMP_MOUSEBUTTONS || m->Class == IDCMP_MOUSEMOVE)
                    mouse(m);
                else if (m->Class == IDCMP_VANILLAKEY && (m->Qualifier & (IEQUALIFIER_LCOMMAND | IEQUALIFIER_RCOMMAND)) &&
                         (m->Text[0] == 'c' || m->Text[0] == 'C' || m->Text[0] == 'v' || m->Text[0] == 'V'))
                {
                    /* Amiga+C / Amiga+V: the clipboard, as the Amiga console */
                    if (m->Text[0] == 'c' || m->Text[0] == 'C')
                        copy_selection();
                    else
                        paste();
                }
                else if (m->Class == IDCMP_RAWKEY && (m->Qualifier & (IEQUALIFIER_LCOMMAND | IEQUALIFIER_RCOMMAND)))
                    ;               /* Amiga+key: not for the program */
                else
                    send_key(m);
            }
        }
        if (pfd[1].revents & (POLLHUP | POLLERR))
            break;
    }
    waitpid(child, &status, 0);
    if (wait_close)
    {
        /* the output stays to be read; the close gadget ends it */
        feed((const unsigned char *)"\r\n\x1b[7m[Koniec — zamknij okno]\x1b[0m", strlen("\r\n\x1b[7m[Koniec — zamknij okno]\x1b[0m"));
        cursor_on = 0;
        render();
        struct AIntuiMessage *m;
        while ((m = aeth_wait_imsg()))
        {
            if (m->Class == IDCMP_CLOSEWINDOW)
                break;
            if (m->Class == IDCMP_NEWSIZE)
            {
                layout();
                render();
            }
        }
    }
    aeth_close_window(win);
    return WIFEXITED(status) ? WEXITSTATUS(status) : 20;
}
