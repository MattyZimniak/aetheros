/*
 * AetherOS libaether — tests for tasks, signals and message ports.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/exec.h>

#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int fails, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* --- signals between threads ------------------------------------------------ */

static struct ATask *waiter_task;
static int waiter_bit;
static volatile uint32_t waiter_got;

static void *waiter(void *arg)
{
    waiter_bit = aeth_alloc_signal(-1);
    waiter_task = aeth_find_task(NULL);
    __atomic_store_n(&waiter_got, 1, __ATOMIC_SEQ_CST);      /* ready */
    uint32_t got = aeth_wait((1u << waiter_bit) | SIGBREAKF_CTRL_C);
    __atomic_store_n(&waiter_got, got, __ATOMIC_SEQ_CST);
    return NULL;
}

static void test_signals(void)
{
    pthread_t th;
    pthread_create(&th, NULL, waiter, NULL);
    while (__atomic_load_n(&waiter_got, __ATOMIC_SEQ_CST) != 1)
        usleep(1000);
    usleep(20000);
    aeth_signal(waiter_task, SIGBREAKF_CTRL_C);
    pthread_join(th, NULL);
    CHECK(waiter_got == SIGBREAKF_CTRL_C, "Wait woke with %08x", waiter_got);
    CHECK(waiter_bit >= 16 && waiter_bit <= 31, "AllocSignal gave %d", waiter_bit);

    /* bits set before Wait are not lost */
    int b = aeth_alloc_signal(-1);
    aeth_signal(aeth_find_task(NULL), 1u << b);
    CHECK(aeth_wait(1u << b) == (1u << b), "pending bit");
    CHECK(aeth_alloc_signal(b) == -1, "bit in use");
    aeth_free_signal(b);
    CHECK(aeth_alloc_signal(b) == b, "bit free again");
    aeth_free_signal(b);
}

/* --- ports between processes ---------------------------------------------- */

static void echo_server(void)
{
    struct AMsgPort *port = aeth_create_port("test.echo", 0);
    if (!port)
        _exit(2);
    for (;;)
    {
        aeth_wait(1u << aeth_port_sigbit(port));
        struct AMessage *m;
        while ((m = aeth_get_msg(port)))
        {
            if (m->mn_Length == 4 && !memcmp(m->mn_Data, "quit", 4))
            {
                aeth_reply_msg(m);
                aeth_delete_port(port);
                _exit(0);
            }
            for (uint32_t i = 0; i < m->mn_Length; i++)
                m->mn_Data[i] = (unsigned char)toupper(m->mn_Data[i]);
            aeth_reply_msg(m);
        }
    }
}

static struct AMsgPort *find_retry(const char *name)
{
    for (int i = 0; i < 200; i++)
    {
        struct AMsgPort *p = aeth_find_port(name);
        if (p)
            return p;
        usleep(10000);
    }
    return NULL;
}

static void test_ports(void)
{
    pid_t pid = fork();
    if (pid == 0)
        echo_server();

    struct AMsgPort *server = find_retry("test.echo");
    CHECK(server != NULL, "FindPort test.echo");
    if (!server)
        return;
    struct AMsgPort *reply = aeth_create_port(NULL, 0);
    CHECK(reply != NULL, "reply port");

    /* a second program cannot take a live public name */
    CHECK(aeth_create_port("test.echo", 0) == NULL && errno == EEXIST, "name in use");

    /* round trips: the reply carries the changed copy and the same ID */
    const int N = 20000;
    struct AMessage *m = aeth_alloc_msg(32);
    int ok = 0;
    double t0 = now();
    for (int i = 0; i < N; i++)
    {
        int len = snprintf((char *)m->mn_Data, 32, "hello %d", i);
        m->mn_Length = (uint32_t)len;
        m->mn_ReplyPort = reply;
        aeth_put_msg(server, m);
        uint64_t id = m->mn_ID;
        memset(m->mn_Data, 0, 32);                 /* our buffer is ours again at once */
        struct AMessage *r = aeth_wait_port(reply);
        char want[32];
        snprintf(want, sizeof(want), "HELLO %d", i);
        if (r && r->mn_Type == NT_REPLYMSG && r->mn_ID == id && r->mn_Length == (uint32_t)len &&
            !memcmp(r->mn_Data, want, (size_t)len))
            ok++;
        aeth_free_msg(r);
    }
    double dt = now() - t0;
    CHECK(ok == N, "%d of %d replies correct", ok, N);
    printf("   %d round trips in %.3f s = %.1f us each\n", N, dt, dt * 1e6 / N);

    /* a full-size message */
    struct AMessage *big = aeth_alloc_msg(AETHER_MSG_MAX);
    memset(big->mn_Data, 'a', AETHER_MSG_MAX);
    big->mn_ReplyPort = reply;
    CHECK(aeth_put_msg(server, big) == 0, "64 KB message sent");
    struct AMessage *r = aeth_wait_port(reply);
    CHECK(r && r->mn_Length == AETHER_MSG_MAX && r->mn_Data[0] == 'A' && r->mn_Data[AETHER_MSG_MAX - 1] == 'A', "64 KB reply");
    aeth_free_msg(r);
    aeth_free_msg(big);
    CHECK(aeth_alloc_msg(AETHER_MSG_MAX + 1) == NULL && errno == EMSGSIZE, "too large");

    /* Wait() on the port's signal bit */
    memcpy(m->mn_Data, "abc", 3);
    m->mn_Length = 3;
    aeth_put_msg(server, m);
    uint32_t got = aeth_wait(1u << aeth_port_sigbit(reply));
    CHECK(got == (1u << aeth_port_sigbit(reply)), "Wait on reply port");
    aeth_free_msg(aeth_get_msg(reply));

    /* stop the server */
    memcpy(m->mn_Data, "quit", 4);
    m->mn_Length = 4;
    aeth_put_msg(server, m);
    aeth_free_msg(aeth_wait_port(reply));
    int st = -1;
    waitpid(pid, &st, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "server exited cleanly");
    aeth_free_msg(m);
    aeth_free_port_handle(server);

    /* a port left behind by a program that died can be taken again */
    pid = fork();
    if (pid == 0)
        echo_server();
    server = find_retry("test.echo");
    kill(pid, SIGKILL);
    waitpid(pid, &st, 0);
    aeth_free_port_handle(server);
    struct AMsgPort *again = aeth_create_port("test.echo", 0);
    CHECK(again != NULL, "stale port name reused");
    aeth_delete_port(again);
    aeth_delete_port(reply);
}

int main(void)
{
    char run[64];
    snprintf(run, sizeof(run), "/tmp/aeth-exec-%d", (int)getpid());
    setenv("AETHER_RUN", run, 1);

    test_signals();
    test_ports();

    printf("%d/%d checks passed\n", checks - fails, checks);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -r -- '%s'", run);
    if (system(cmd) != 0)
        fprintf(stderr, "cleanup failed\n");
    return fails ? 1 : 0;
}
