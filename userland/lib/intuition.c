/*
 * AetherOS libaether — intuition client: windows on aether-display (see include/aether/intuition.h).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/intuition.h>
#include <aether/dos.h>
#include "display_proto.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define MAX_WINDOWS 64
#define QUEUE 256

static int sock = -1;
static struct AWindow *windows[MAX_WINDOWS];
static struct dmsg queue[QUEUE];
static int qhead, qtail;
static struct AIntuiMessage cur;
static int scr_w, scr_h;

static int recv_dmsg(struct dmsg *m, int *fd, int block)
{
    char cbuf[CMSG_SPACE(sizeof(int))];
    struct iovec iov = { m, sizeof(*m) };
    struct msghdr mh = { 0 };
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    mh.msg_control = cbuf;
    mh.msg_controllen = sizeof(cbuf);
    if (fd)
        *fd = -1;
    ssize_t n = recvmsg(sock, &mh, (block ? 0 : MSG_DONTWAIT) | MSG_CMSG_CLOEXEC);
    if (n <= 0)
        return n == 0 ? (errno = EPIPE, -1) : -1;
    for (struct cmsghdr *c = CMSG_FIRSTHDR(&mh); c; c = CMSG_NXTHDR(&mh, c))
        if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS)
        {
            int got;
            memcpy(&got, CMSG_DATA(c), sizeof(int));
            if (fd)
                *fd = got;
            else
                close(got);
        }
    return 0;
}

static int send_dmsg(const struct dmsg *m)
{
    return send(sock, m, sizeof(*m), MSG_NOSIGNAL) == (ssize_t)sizeof(*m) ? 0 : -1;
}

static int send_dmsg_fd(const struct dmsg *m, int fd)
{
    char cbuf[CMSG_SPACE(sizeof(int))];
    struct iovec iov = { (void *)m, sizeof(*m) };
    struct msghdr mh = { 0 };
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    memset(cbuf, 0, sizeof(cbuf));
    mh.msg_control = cbuf;
    mh.msg_controllen = sizeof(cbuf);
    struct cmsghdr *c = CMSG_FIRSTHDR(&mh);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(c), &fd, sizeof(int));
    return sendmsg(sock, &mh, MSG_NOSIGNAL) == (ssize_t)sizeof(*m) ? 0 : -1;
}

static struct AWindow *by_id(int id)
{
    for (int i = 0; i < MAX_WINDOWS; i++)
        if (windows[i] && windows[i]->id == id)
            return windows[i];
    return NULL;
}

static int map_buffer(struct AWindow *w, int fd, int width, int height)
{
    size_t size = (size_t)width * height * 4;
    struct stat st;
    /* the buffer must be as big as the display says, and sealed against shrinking */
    if (fstat(fd, &st) < 0 || (size_t)st.st_size < (size ? size : 4) ||
        !(fcntl(fd, F_GET_SEALS) & F_SEAL_SHRINK))
        return -1;
    void *p = mmap(NULL, size ? size : 4, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED)
        return -1;
    if (w->rp.pixels)
        munmap(w->rp.pixels, w->size ? w->size : 4);
    if (w->fd >= 0)
        close(w->fd);
    w->fd = fd;
    w->size = size;
    w->Width = width;
    w->Height = height;
    struct AFont *font = w->rp.font;
    aeth_init_rastport(&w->rp, p, width, height, width);
    if (font)
        w->rp.font = font;
    return 0;
}

/* Wait for a reply of one type; events that come first are queued */
static int wait_reply(uint32_t type, struct dmsg *out, int *fd)
{
    for (;;)
    {
        struct dmsg m;
        int f;
        if (recv_dmsg(&m, &f, 1) < 0)
            return -1;
        if (m.type == type)
        {
            *out = m;
            if (fd) *fd = f; else if (f >= 0) close(f);
            return 0;
        }
        if (m.type == DM_NEWSIZE)
        {
            struct AWindow *w = by_id(m.win);
            if (w && f >= 0)
                map_buffer(w, f, m.c, m.d);
            else if (f >= 0)
                close(f);
        }
        else if (f >= 0)
            close(f);
        if ((qtail + 1) % QUEUE != qhead)
        {
            queue[qtail] = m;
            qtail = (qtail + 1) % QUEUE;
        }
    }
}

int aeth_intuition_open(void)
{
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    if (sock >= 0)
        return 0;
    snprintf(a.sun_path, sizeof(a.sun_path), "%s/display", aeth_rundir());
    sock = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (sock < 0)
        return -1;
    if (connect(sock, (struct sockaddr *)&a, sizeof(a)) < 0)
    {
        close(sock);
        sock = -1;
        return -1;
    }
    struct dmsg m = { .type = DM_SCREEN_INFO };
    if (send_dmsg(&m) < 0 || wait_reply(DM_SCREEN, &m, NULL) < 0)
        return -1;
    scr_w = m.c;
    scr_h = m.d;
    return 0;
}

int aeth_intuition_fd(void)
{
    return aeth_intuition_open() == 0 ? sock : -1;
}

void aeth_screen_size(int *w, int *h)
{
    aeth_intuition_open();
    if (w) *w = scr_w;
    if (h) *h = scr_h;
}

struct AWindow *aeth_open_window(int x, int y, int w, int h, const char *title, uint32_t flags, uint32_t idcmp)
{
    struct dmsg m = { .type = DM_OPEN_WINDOW, .a = x, .b = y, .c = w, .d = h, .e = flags, .f = idcmp };
    int fd, slot;
    if (aeth_intuition_open() < 0)
        return NULL;
    for (slot = 0; slot < MAX_WINDOWS && windows[slot]; slot++)
        ;
    if (slot == MAX_WINDOWS)
        return NULL;
    snprintf(m.text, sizeof(m.text), "%s", title ? title : "");
    if (send_dmsg(&m) < 0 || wait_reply(DM_WINDOW, &m, &fd) < 0 || m.a < 0 || fd < 0)
        return NULL;
    struct AWindow *win = calloc(1, sizeof(*win));
    win->id = m.win;
    win->fd = -1;
    win->Flags = flags;
    win->IDCMP = idcmp;
    if (map_buffer(win, fd, m.c, m.d) < 0)
    {
        close(fd);
        free(win);
        return NULL;
    }
    windows[slot] = win;
    return win;
}

void aeth_close_window(struct AWindow *w)
{
    if (!w)
        return;
    struct dmsg m = { .type = DM_CLOSE_WINDOW, .win = w->id };
    send_dmsg(&m);
    for (int i = 0; i < MAX_WINDOWS; i++)
        if (windows[i] == w)
            windows[i] = NULL;
    munmap(w->rp.pixels, w->size ? w->size : 4);
    close(w->fd);
    free(w);
}

void aeth_set_window_title(struct AWindow *w, const char *title)
{
    struct dmsg m = { .type = DM_SET_TITLE, .win = w->id };
    snprintf(m.text, sizeof(m.text), "%s", title);
    send_dmsg(&m);
}

void aeth_set_screen_title(struct AWindow *w, const char *title)
{
    struct dmsg m = { .type = DM_SET_TITLE, .win = w->id, .b = 1 };
    snprintf(m.text, sizeof(m.text), "%s", title ? title : "");
    send_dmsg(&m);
}

void aeth_refresh_window(struct AWindow *w, int x, int y, int width, int height)
{
    struct dmsg m = { .type = DM_REFRESH, .win = w->id, .a = x, .b = y, .c = width, .d = height };
    send_dmsg(&m);
}

static struct AIntuiMessage *to_imsg(const struct dmsg *m)
{
    memset(&cur, 0, sizeof(cur));
    cur.IDCMPWindow = by_id(m->win);
    cur.Class = m->e;
    cur.Code = m->f;
    cur.Qualifier = (uint32_t)m->a;
    cur.MouseX = m->b;
    cur.MouseY = m->c;
    memcpy(cur.Text, m->text, sizeof(cur.Text) - 1);
    if (cur.Class == IDCMP_MENUPICK)
        cur.MenuFlags = (uint16_t)m->d;
    else
    {
        cur.ScreenX = (int)((uint32_t)m->d >> 16);
        cur.ScreenY = (int)((uint32_t)m->d & 0xFFFF);
    }
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    cur.Seconds = (uint32_t)ts.tv_sec;
    cur.Micros = (uint32_t)(ts.tv_nsec / 1000);
    return &cur;
}

/* CHANGEWINDOW always comes: it keeps the window's place on the screen up to date; the program
 * sees it only when it asked for it */
static int wanted(const struct dmsg *m)
{
    if (m->e != IDCMP_CHANGEWINDOW)
        return 1;
    struct AWindow *w = by_id(m->win);
    if (w && sscanf(m->text, "%d %d", &w->LeftEdge, &w->TopEdge) != 2)
    {
        w->LeftEdge = m->b;
        w->TopEdge = m->c;
    }
    return w && (w->IDCMP & IDCMP_CHANGEWINDOW);
}

static struct AIntuiMessage *next(int block)
{
    for (;;)
    {
        if (qhead != qtail)
        {
            struct dmsg m = queue[qhead];
            qhead = (qhead + 1) % QUEUE;
            if (m.type == DM_EVENT && wanted(&m))
                return to_imsg(&m);
            continue;
        }
        struct dmsg m;
        int fd;
        if (sock < 0 || recv_dmsg(&m, &fd, block) < 0)
            return NULL;
        if (m.type == DM_NEWSIZE)
        {
            struct AWindow *w = by_id(m.win);
            if (w && fd >= 0 && map_buffer(w, fd, m.c, m.d) == 0)
            {
                struct dmsg ev = { .type = DM_EVENT, .win = m.win, .e = IDCMP_NEWSIZE };
                return to_imsg(&ev);
            }
            if (fd >= 0)
                close(fd);
            continue;
        }
        if (fd >= 0)
            close(fd);
        if (m.type == DM_EVENT && wanted(&m))
            return to_imsg(&m);
    }
}

struct AIntuiMessage *aeth_get_imsg(void)  { return next(0); }
struct AIntuiMessage *aeth_wait_imsg(void) { return next(1); }

/* for test programs: not in the public header */
int aeth_display_test(const struct dmsg *m);
int aeth_display_test(const struct dmsg *m)
{
    if (aeth_intuition_open() < 0)
        return -1;
    return send_dmsg(m);
}

/* ------------------------------------------------------------------ menus */

static void append(char **buf, size_t *len, size_t *cap, const char *s)
{
    size_t l = strlen(s);
    if (*len + l + 1 > *cap)
    {
        *cap = (*len + l + 1) * 2;
        *buf = realloc(*buf, *cap);
    }
    memcpy(*buf + *len, s, l + 1);
    *len += l;
}

/* a label without tabs and new lines (they separate the fields) */
static void clean(char *out, size_t size, const char *s)
{
    size_t i = 0;
    for (; s && *s && i + 1 < size; s++)
        out[i++] = (*s == '\t' || *s == '\n') ? ' ' : *s;
    out[i] = 0;
}

int aeth_set_menu(struct AWindow *w, const struct ANewMenu *nm)
{
    struct dmsg m = { .type = DM_SET_MENU, .win = w->id };
    w->menu = nm;
    if (!nm)
        return send_dmsg(&m);
    char *buf = NULL, line[400], label[200], key[16];
    size_t len = 0, cap = 0;
    append(&buf, &len, &cap, "");
    for (; nm->nm_Type != NM_END; nm++)
    {
        int bar = nm->nm_Label == NM_BARLABEL;
        clean(label, sizeof(label), bar ? "" : nm->nm_Label);
        clean(key, sizeof(key), nm->nm_CommKey);
        if (nm->nm_Type == NM_TITLE)
            snprintf(line, sizeof(line), "T\t%s\t%u\n", label, nm->nm_Flags);
        else
            snprintf(line, sizeof(line), "%c\t%s\t%s\t%u\t%u\n", nm->nm_Type == NM_SUB ? 'S' : 'I', label, key,
                     nm->nm_Flags, nm->nm_MutualExclude);
        append(&buf, &len, &cap, line);
    }
    int fd = memfd_create("aether-menu", MFD_CLOEXEC);
    int rc = -1;
    if (fd >= 0 && write(fd, buf, len) == (ssize_t)len)
    {
        m.a = (int32_t)len;
        rc = send_dmsg_fd(&m, fd);
    }
    if (fd >= 0)
        close(fd);
    free(buf);
    return rc;
}

static const struct ANewMenu *find_entry(const struct ANewMenu *nm, uint32_t code)
{
    int mi = -1, ii = -1, si = -1;
    int want_m = (int)MENUNUM(code), want_i = (int)ITEMNUM(code), want_s = (int)SUBNUM(code);
    for (; nm && nm->nm_Type != NM_END; nm++)
    {
        if (nm->nm_Type == NM_TITLE) { mi++; ii = -1; si = -1; }
        else if (nm->nm_Type == NM_ITEM) { ii++; si = -1; }
        else if (nm->nm_Type == NM_SUB) si++;
        if (mi != want_m)
            continue;
        if (nm->nm_Type == NM_TITLE && want_i == NOITEM)
            return nm;
        if (nm->nm_Type == NM_ITEM && ii == want_i && want_s == NOSUB)
            return nm;
        if (nm->nm_Type == NM_SUB && ii == want_i && si == want_s)
            return nm;
    }
    return NULL;
}

void *aeth_menu_userdata(struct AWindow *w, uint32_t code)
{
    if (code == MENUNULL)
        return NULL;
    const struct ANewMenu *e = find_entry(w->menu, code);
    return e ? e->nm_UserData : NULL;
}

void aeth_menu_flags(struct AWindow *w, uint32_t code, uint16_t flags)
{
    struct dmsg m = { .type = DM_MENU_FLAGS, .win = w->id, .a = (int32_t)code, .b = flags };
    send_dmsg(&m);
}

int aeth_double_click(uint32_t s1, uint32_t m1, uint32_t s2, uint32_t m2)
{
    long long d = ((long long)s2 - s1) * 1000000LL + ((long long)m2 - m1);
    return d >= 0 && d < 500000;
}

/* ------------------------------------------------------------------ clipboard */

int aeth_clip_set(const char *text, size_t len)
{
    if (aeth_intuition_open() < 0)
        return -1;
    int fd = memfd_create("aether-clip", MFD_CLOEXEC);
    if (fd < 0)
        return -1;
    int rc = -1;
    if (write(fd, text, len) == (ssize_t)len)
    {
        struct dmsg m = { .type = DM_CLIP_SET, .a = (int32_t)len };
        rc = send_dmsg_fd(&m, fd);
    }
    close(fd);
    return rc;
}

char *aeth_clip_get(size_t *len)
{
    struct dmsg m = { .type = DM_CLIP_GET };
    int fd = -1;
    if (len)
        *len = 0;
    if (aeth_intuition_open() < 0 || send_dmsg(&m) < 0 || wait_reply(DM_CLIP, &m, &fd) < 0)
        return NULL;
    char *t = NULL;
    if (fd >= 0 && m.a > 0)
    {
        t = malloc((size_t)m.a + 1);
        ssize_t got = pread(fd, t, (size_t)m.a, 0);
        if (got < 0)
            got = 0;
        t[got] = 0;
        if (len)
            *len = (size_t)got;
    }
    if (fd >= 0)
        close(fd);
    return t;
}

/* ------------------------------------------------------------------ dragging */

int aeth_drag_image(const uint32_t *argb, int w, int h, int hotx, int hoty)
{
    struct dmsg m = { .type = DM_DRAG_IMAGE, .a = argb ? w : 0, .b = argb ? h : 0, .c = hotx, .d = hoty };
    if (!argb)
        return send_dmsg(&m);
    int fd = memfd_create("aether-drag", MFD_CLOEXEC);
    if (fd < 0)
        return -1;
    size_t sz = (size_t)w * h * 4;
    int rc = write(fd, argb, sz) == (ssize_t)sz ? send_dmsg_fd(&m, fd) : -1;
    close(fd);
    return rc;
}

struct AWindow *aeth_window_at(int sx, int sy, int *lx, int *ly, int *other)
{
    struct dmsg m = { .type = DM_WIN_AT, .a = sx, .b = sy };
    if (other)
        *other = 0;
    if (send_dmsg(&m) < 0 || wait_reply(DM_WIN_AT_R, &m, NULL) < 0)
        return NULL;
    if (m.win == -1 && other)
        *other = 1;
    if (lx) *lx = m.c;
    if (ly) *ly = m.d;
    return m.win > 0 ? by_id(m.win) : NULL;
}

/* ------------------------------------------------------------------ size and place */

int aeth_size_window(struct AWindow *w, int width, int height)
{
    struct dmsg m = { .type = DM_SET_SIZE, .win = w->id, .c = width, .d = height };
    int fd = -1;
    if (send_dmsg(&m) < 0)
        return -1;
    /* the answer with the new buffer; other windows' new sizes on the way are applied too */
    for (;;)
    {
        if (wait_reply(DM_NEWSIZE, &m, &fd) < 0)
            return -1;
        struct AWindow *t = by_id(m.win);
        if (t && fd >= 0)
            map_buffer(t, fd, m.c, m.d);
        else if (fd >= 0)
            close(fd);
        if (t == w)
            return 0;
    }
}

void aeth_move_window(struct AWindow *w, int x, int y)
{
    struct dmsg m = { .type = DM_MOVE_WINDOW, .win = w->id, .a = x, .b = y };
    send_dmsg(&m);
}

struct AWindow *aeth_open_popup(struct AWindow *parent, int x, int y, int w, int h, uint32_t idcmp)
{
    struct dmsg m = { .type = DM_OPEN_WINDOW, .win = parent->id, .a = x, .b = y, .c = w, .d = h,
                      .e = WFLG_POPUP | WFLG_BORDERLESS | WFLG_ACTIVATE | WFLG_REPORTMOUSE, .f = idcmp };
    int fd, slot;
    for (slot = 0; slot < MAX_WINDOWS && windows[slot]; slot++)
        ;
    if (slot == MAX_WINDOWS || send_dmsg(&m) < 0 || wait_reply(DM_WINDOW, &m, &fd) < 0 || m.a < 0 || fd < 0)
        return NULL;
    struct AWindow *win = calloc(1, sizeof(*win));
    win->id = m.win;
    win->fd = -1;
    win->Flags = WFLG_POPUP | WFLG_BORDERLESS;
    win->IDCMP = idcmp;
    if (map_buffer(win, fd, m.c, m.d) < 0)
    {
        close(fd);
        free(win);
        return NULL;
    }
    windows[slot] = win;
    return win;
}

void aeth_set_scroller(struct AWindow *w, int axis, int total, int visible, int top)
{
    if (!w)
        return;
    struct dmsg m = { .type = DM_SET_SCROLL, .win = w->id, .a = axis, .b = total, .c = visible, .d = top };
    send_dmsg(&m);
}

int aeth_open_screen(const char *title)
{
    if (aeth_intuition_open() < 0)
        return -1;
    struct dmsg m = { .type = DM_OPEN_SCREEN };
    snprintf(m.text, sizeof(m.text), "%s", title ? title : "");
    if (send_dmsg(&m) < 0 || wait_reply(DM_SCREEN_ID, &m, NULL) < 0)
        return -1;
    return m.a;
}

void aeth_use_screen(int id)
{
    if (aeth_intuition_open() < 0)
        return;
    struct dmsg m = { .type = DM_USE_SCREEN, .a = id };
    send_dmsg(&m);
}

void aeth_close_screen(int id)
{
    struct dmsg m = { .type = DM_CLOSE_SCREEN, .a = id };
    send_dmsg(&m);
}
