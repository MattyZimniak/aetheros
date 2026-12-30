/*
 * AetherOS libaether — exec: tasks, signals, message ports (see include/aether/exec.h).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/exec.h>
#include <aether/dos.h>

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <unistd.h>

#define MAX_PORTS_PER_TASK 32
#define WIRE_MAGIC 0x41455448u   /* "AETH" */
#define HDR_MAGIC  0x4d534721u

struct ATask
{
    struct ATask   *next;
    char            name[32];
    int             efd;                 /* eventfd: wakes aeth_wait() */
    uint32_t        sigalloc;            /* bits in use */
    _Atomic uint32_t sigrecvd;           /* bits received */
    int             anonfd;              /* socket for messages without a reply port */
    struct AMsgPort *ports[MAX_PORTS_PER_TASK];
};

struct AMsgPort
{
    int             fd;                  /* -1 for a handle to another process's port */
    int             sigbit;
    struct ATask   *task;
    char            name[64];
    char            path[AETHER_PATH_MAX];
    struct sockaddr_un addr;
    socklen_t       alen;
};

/* Every message is allocated with this header in front of it */
struct msghdr_priv
{
    uint32_t        magic;
    int             received;            /* a copy that came in: reply goes to 'from' */
    int             viafd;
    struct sockaddr_un from;
    socklen_t       fromlen;
    struct AMsgPort reply;               /* what mn_ReplyPort points to on a received copy */
    struct AMessage msg;                 /* must be last: flexible mn_Data */
};

struct wire
{
    uint32_t magic;
    uint32_t type;
    uint64_t id;
    uint32_t length;
    uint32_t has_reply;
};

static pthread_mutex_t tasks_lock = PTHREAD_MUTEX_INITIALIZER;
static struct ATask *tasks;
static __thread struct ATask *me;
static _Atomic uint64_t next_id = 1;

static struct ATask *this_task(void)
{
    if (me)
        return me;
    me = calloc(1, sizeof(*me));
    if (!me)
        abort();
    me->efd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    me->anonfd = -1;
    me->sigalloc = 0xffff;               /* system bits 0-15 */
    prctl(PR_GET_NAME, me->name, 0, 0, 0);
    pthread_mutex_lock(&tasks_lock);
    me->next = tasks;
    tasks = me;
    pthread_mutex_unlock(&tasks_lock);
    return me;
}

struct ATask *aeth_find_task(const char *name)
{
    struct ATask *t;
    if (!name)
        return this_task();
    pthread_mutex_lock(&tasks_lock);
    for (t = tasks; t; t = t->next)
        if (!strcmp(t->name, name))
            break;
    pthread_mutex_unlock(&tasks_lock);
    return t;
}

int aeth_alloc_signal(int bit)
{
    struct ATask *t = this_task();
    if (bit < 0)
    {
        for (bit = 31; bit >= 16; bit--)
            if (!(t->sigalloc & (1u << bit)))
                break;
        if (bit < 16)
            return -1;
    }
    else if (bit > 31 || (t->sigalloc & (1u << bit)))
        return -1;
    t->sigalloc |= 1u << bit;
    atomic_fetch_and(&t->sigrecvd, ~(1u << bit));
    return bit;
}

void aeth_free_signal(int bit)
{
    if (bit >= 16 && bit <= 31)
        this_task()->sigalloc &= ~(1u << bit);
}

void aeth_signal(struct ATask *task, uint32_t sigs)
{
    uint64_t one = 1;
    if (!task)
        return;
    atomic_fetch_or(&task->sigrecvd, sigs);
    if (write(task->efd, &one, sizeof(one)) < 0)
    {
        /* counter full: the task is awake anyway */
    }
}

uint32_t aeth_set_signal(uint32_t newsigs, uint32_t mask)
{
    struct ATask *t = this_task();
    uint32_t old = atomic_load(&t->sigrecvd), want;
    do
        want = (old & ~mask) | (newsigs & mask);
    while (!atomic_compare_exchange_weak(&t->sigrecvd, &old, want));
    return old;
}

uint32_t aeth_wait(uint32_t sigmask)
{
    struct ATask *t = this_task();
    for (;;)
    {
        struct pollfd pfd[MAX_PORTS_PER_TASK + 1];
        struct AMsgPort *pp[MAX_PORTS_PER_TASK + 1];
        int n = 0;
        uint32_t got = atomic_fetch_and(&t->sigrecvd, ~sigmask) & sigmask;
        if (got)
            return got;

        pfd[n].fd = t->efd;
        pfd[n].events = POLLIN;
        pp[n++] = NULL;
        for (int i = 0; i < MAX_PORTS_PER_TASK; i++)
        {
            struct AMsgPort *p = t->ports[i];
            if (p && (sigmask & (1u << p->sigbit)))
            {
                pfd[n].fd = p->fd;
                pfd[n].events = POLLIN;
                pp[n++] = p;
            }
        }
        if (poll(pfd, n, -1) < 0)
        {
            if (errno == EINTR)
                continue;
            return 0;
        }
        if (pfd[0].revents)
        {
            uint64_t v;
            if (read(t->efd, &v, sizeof(v)) < 0)
            {
                /* already drained by another wake-up */
            }
        }
        for (int i = 1; i < n; i++)
            if (pfd[i].revents & POLLIN)
                atomic_fetch_or(&t->sigrecvd, 1u << pp[i]->sigbit);
    }
}

static int port_path(const char *name, char *out, size_t sz)
{
    char dir[AETHER_PATH_MAX];
    snprintf(dir, sizeof(dir), "%s", aeth_rundir());
    mkdir(dir, 0755);
    snprintf(dir, sizeof(dir), "%s/ports", aeth_rundir());
    mkdir(dir, 01777);
    if (snprintf(out, sz, "%s/%s", dir, name) >= (int)sz)
        return errno = ENAMETOOLONG, -1;
    return 0;
}

struct AMsgPort *aeth_create_port(const char *name, int pri)
{
    struct ATask *t = this_task();
    struct AMsgPort *p;
    int slot;

    (void)pri;
    for (slot = 0; slot < MAX_PORTS_PER_TASK && t->ports[slot]; slot++)
        ;
    if (slot == MAX_PORTS_PER_TASK)
        return errno = EMFILE, NULL;
    p = calloc(1, sizeof(*p));
    if (!p)
        return NULL;
    p->task = t;
    p->sigbit = aeth_alloc_signal(-1);
    if (p->sigbit < 0)
    {
        free(p);
        return errno = ENOSPC, NULL;
    }
    p->fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (p->fd < 0)
        goto fail;

    p->addr.sun_family = AF_UNIX;
    if (name)
    {
        if (strlen(name) >= sizeof(p->name) || strchr(name, '/'))
        {
            errno = EINVAL;
            goto fail;
        }
        snprintf(p->name, sizeof(p->name), "%s", name);
        if (port_path(name, p->path, sizeof(p->path)) < 0 || strlen(p->path) >= sizeof(p->addr.sun_path))
        {
            errno = ENAMETOOLONG;
            goto fail;
        }
        snprintf(p->addr.sun_path, sizeof(p->addr.sun_path), "%s", p->path);
        p->alen = sizeof(p->addr);
        if (bind(p->fd, (struct sockaddr *)&p->addr, p->alen) < 0)
        {
            /* a leftover from a program that died: nobody answers on it */
            int probe = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
            int alive = probe >= 0 && connect(probe, (struct sockaddr *)&p->addr, p->alen) == 0;
            if (probe >= 0)
                close(probe);
            if (alive)
            {
                errno = EEXIST;
                goto fail;
            }
            unlink(p->path);
            if (bind(p->fd, (struct sockaddr *)&p->addr, p->alen) < 0)
                goto fail;
        }
    }
    else
    {
        /* private port: the kernel gives it a unique abstract address */
        if (bind(p->fd, (struct sockaddr *)&p->addr, sizeof(sa_family_t)) < 0)
            goto fail;
        p->alen = sizeof(p->addr);
        getsockname(p->fd, (struct sockaddr *)&p->addr, &p->alen);
    }
    t->ports[slot] = p;
    return p;
fail:
    {
        int e = errno;
        if (p->fd >= 0)
            close(p->fd);
        aeth_free_signal(p->sigbit);
        free(p);
        errno = e;
    }
    return NULL;
}

void aeth_delete_port(struct AMsgPort *p)
{
    if (!p)
        return;
    if (p->fd < 0)
    {
        free(p);
        return;
    }
    for (int i = 0; i < MAX_PORTS_PER_TASK; i++)
        if (p->task->ports[i] == p)
            p->task->ports[i] = NULL;
    if (p->path[0])
        unlink(p->path);
    close(p->fd);
    if (p->task == me)
        aeth_free_signal(p->sigbit);
    free(p);
}

struct AMsgPort *aeth_find_port(const char *name)
{
    struct AMsgPort *p;
    struct stat st;
    char path[AETHER_PATH_MAX];

    if (!name || strchr(name, '/') || port_path(name, path, sizeof(path)) < 0)
        return errno = EINVAL, NULL;
    if (stat(path, &st) < 0 || !S_ISSOCK(st.st_mode))
        return errno = ENOENT, NULL;
    p = calloc(1, sizeof(*p));
    if (!p)
        return NULL;
    p->fd = -1;
    p->sigbit = -1;
    snprintf(p->name, sizeof(p->name), "%s", name);
    p->addr.sun_family = AF_UNIX;
    snprintf(p->addr.sun_path, sizeof(p->addr.sun_path), "%s", path);
    p->alen = sizeof(p->addr);
    return p;
}

void aeth_free_port_handle(struct AMsgPort *p)
{
    if (p && p->fd < 0)
        free(p);
}

int aeth_port_sigbit(struct AMsgPort *p) { return p ? p->sigbit : -1; }
int aeth_port_fd(struct AMsgPort *p)     { return p ? p->fd : -1; }

static struct msghdr_priv *priv(struct AMessage *m)
{
    return (struct msghdr_priv *)((char *)m - offsetof(struct msghdr_priv, msg));
}

struct AMessage *aeth_alloc_msg(uint32_t length)
{
    struct msghdr_priv *h;
    if (length > AETHER_MSG_MAX)
        return errno = EMSGSIZE, NULL;
    h = calloc(1, sizeof(*h) + length);
    if (!h)
        return NULL;
    h->magic = HDR_MAGIC;
    h->msg.mn_Type = NT_MESSAGE;
    h->msg.mn_Length = length;
    return &h->msg;
}

void aeth_free_msg(struct AMessage *m)
{
    if (!m)
        return;
    struct msghdr_priv *h = priv(m);
    if (h->magic != HDR_MAGIC)
        abort();                         /* not a message from aeth_alloc_msg(): a bug in the caller */
    h->magic = 0;
    free(h);
}

static int send_wire(int fd, const struct sockaddr_un *to, socklen_t tolen, struct AMessage *m, uint32_t type, int has_reply)
{
    struct wire w = { WIRE_MAGIC, type, m->mn_ID, m->mn_Length, (uint32_t)has_reply };
    struct iovec iov[2] = { { &w, sizeof(w) }, { m->mn_Data, m->mn_Length } };
    struct msghdr mh = { 0 };
    struct pollfd pfd = { fd, POLLOUT, 0 };

    mh.msg_name = (void *)to;
    mh.msg_namelen = tolen;
    mh.msg_iov = iov;
    mh.msg_iovlen = m->mn_Length ? 2 : 1;
    for (;;)
    {
        if (sendmsg(fd, &mh, MSG_NOSIGNAL) >= 0)
            return 0;
        if (errno == EAGAIN)             /* the receiver's queue is full: wait for room */
        {
            poll(&pfd, 1, 50);
            continue;
        }
        if (errno == EINTR)
            continue;
        return -1;
    }
}

int aeth_put_msg(struct AMsgPort *port, struct AMessage *m)
{
    struct ATask *t = this_task();
    int fd;

    if (!port || !m)
        return errno = EINVAL, -1;
    m->mn_ID = atomic_fetch_add(&next_id, 1) | ((uint64_t)getpid() << 40);
    m->mn_Type = NT_MESSAGE;
    if (m->mn_ReplyPort && m->mn_ReplyPort->fd >= 0)
        fd = m->mn_ReplyPort->fd;        /* the reply comes back to this socket */
    else
    {
        if (t->anonfd < 0)
            t->anonfd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        fd = t->anonfd;
    }
    return send_wire(fd, &port->addr, port->alen, m, NT_MESSAGE, fd != t->anonfd);
}

struct AMessage *aeth_get_msg(struct AMsgPort *port)
{
    static __thread unsigned char *rxbuf;   /* one full-size buffer per thread */
    struct wire w;
    struct msghdr_priv *h;
    struct sockaddr_un from;
    struct iovec iov[2];
    struct msghdr mh = { 0 };
    ssize_t n;

    if (!port || port->fd < 0)
        return errno = EINVAL, NULL;
    if (!rxbuf && !(rxbuf = malloc(AETHER_MSG_MAX)))
        return NULL;
    iov[0].iov_base = &w;
    iov[0].iov_len = sizeof(w);
    iov[1].iov_base = rxbuf;
    iov[1].iov_len = AETHER_MSG_MAX;
    mh.msg_name = &from;
    mh.msg_iov = iov;
    mh.msg_iovlen = 2;
    for (;;)
    {
        mh.msg_namelen = sizeof(from);
        n = recvmsg(port->fd, &mh, MSG_DONTWAIT);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            return NULL;                 /* EAGAIN: nothing waits */
        if ((size_t)n >= sizeof(w) && w.magic == WIRE_MAGIC && w.length == (size_t)n - sizeof(w))
            break;
        /* not ours, or cut short: drop it and look at the next */
    }
    h = malloc(sizeof(*h) + w.length);
    if (!h)
        return NULL;
    memset(h, 0, sizeof(*h));
    memcpy(h->msg.mn_Data, rxbuf, w.length);
    h->magic = HDR_MAGIC;
    h->received = 1;
    h->viafd = port->fd;
    h->from = from;
    h->fromlen = mh.msg_namelen;
    h->msg.mn_Type = w.type;
    h->msg.mn_ID = w.id;
    h->msg.mn_Length = w.length;
    h->msg.mn_ReplyPort = NULL;
    if (w.type == NT_MESSAGE && w.has_reply && h->fromlen > sizeof(sa_family_t))
    {
        h->reply.fd = -1;
        h->reply.addr = h->from;
        h->reply.alen = h->fromlen;
        h->msg.mn_ReplyPort = &h->reply;
    }
    return &h->msg;
}

struct AMessage *aeth_wait_port(struct AMsgPort *port)
{
    struct pollfd pfd = { port->fd, POLLIN, 0 };
    struct AMessage *m;
    while (!(m = aeth_get_msg(port)))
    {
        if (errno != EAGAIN)
            return NULL;
        if (poll(&pfd, 1, -1) < 0 && errno != EINTR)
            return NULL;
    }
    return m;
}

int aeth_reply_msg(struct AMessage *m)
{
    struct msghdr_priv *h;
    int rc;
    if (!m)
        return errno = EINVAL, -1;
    h = priv(m);
    if (!h->received || !m->mn_ReplyPort)
    {
        aeth_free_msg(m);                /* nobody waits for it */
        return 0;
    }
    rc = send_wire(h->viafd, &h->from, h->fromlen, m, NT_REPLYMSG, 0);
    aeth_free_msg(m);
    return rc;
}
