/*
 * AetherOS libaether — exec: tasks, signals, message ports.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 * The Amiga model, on Linux processes:
 *
 *   Task    — a thread. Each has 32 signal bits; bits 0-15 are reserved for the
 *             system, AllocSignal() hands out 16-31. Signal() works between
 *             threads of one process.
 *   Port    — where messages arrive; owns one signal bit of its task, set while
 *             messages wait. A named (public) port can be found by any process
 *             with FindPort(); it is a Unix datagram socket in <rundir>/ports.
 *   Message — sent by COPY: PutMsg() hands the receiver its own copy, so no
 *             pointer ever crosses between processes and the sender may reuse
 *             its buffer at once. ReplyMsg() sends the (possibly changed) copy
 *             back to the sender's reply port. Larger data goes in MEMF_SHARED
 *             memory and travels as a handle (later stage).
 */
#ifndef AETHER_EXEC_H
#define AETHER_EXEC_H

#include <stdint.h>
#include <stddef.h>

#define AETHER_MSG_MAX   (64 * 1024)     /* largest message body */

/* mn_Type */
#define NT_MESSAGE   5
#define NT_REPLYMSG  7

/* Signal bits reserved for the system, as on the Amiga */
#define SIGB_ABORT   0
#define SIGB_CHILD   1
#define SIGB_BLIT    4
#define SIGB_SINGLE  4
#define SIGB_INTUITION 5
#define SIGB_NET     7
#define SIGB_DOS     8
#define SIGBREAKB_CTRL_C 12
#define SIGBREAKB_CTRL_D 13
#define SIGBREAKB_CTRL_E 14
#define SIGBREAKB_CTRL_F 15
#define SIGBREAKF_CTRL_C (1u << SIGBREAKB_CTRL_C)
#define SIGBREAKF_CTRL_D (1u << SIGBREAKB_CTRL_D)
#define SIGBREAKF_CTRL_E (1u << SIGBREAKB_CTRL_E)
#define SIGBREAKF_CTRL_F (1u << SIGBREAKB_CTRL_F)

struct ATask;
struct AMsgPort;

struct AMessage
{
    struct AMsgPort *mn_ReplyPort;   /* sender's reply port; NULL = no reply expected   */
    uint32_t         mn_Type;        /* NT_MESSAGE or NT_REPLYMSG                        */
    uint32_t         mn_Length;      /* bytes in mn_Data                                 */
    uint64_t         mn_ID;          /* set by PutMsg(); a reply carries the same ID     */
    unsigned char    mn_Data[];
};

/* Tasks and signals */
struct ATask *aeth_find_task(const char *name);       /* NULL = the calling thread */
int      aeth_alloc_signal(int bit);                  /* -1 = any free bit; returns the bit or -1 */
void     aeth_free_signal(int bit);
void     aeth_signal(struct ATask *task, uint32_t sigs);
uint32_t aeth_set_signal(uint32_t newsigs, uint32_t mask);   /* returns the old state */
uint32_t aeth_wait(uint32_t sigmask);                 /* returns the bits that woke it, and clears them */

/* Ports */
struct AMsgPort *aeth_create_port(const char *name, int pri);   /* name NULL = private (a reply port) */
void     aeth_delete_port(struct AMsgPort *port);
struct AMsgPort *aeth_find_port(const char *name);    /* a handle to send to; free with aeth_free_port_handle() */
void     aeth_free_port_handle(struct AMsgPort *port);
int      aeth_port_sigbit(struct AMsgPort *port);
int      aeth_port_fd(struct AMsgPort *port);         /* for poll() loops that mix in other files */

/* Messages */
struct AMessage *aeth_alloc_msg(uint32_t length);
void     aeth_free_msg(struct AMessage *msg);
int      aeth_put_msg(struct AMsgPort *port, struct AMessage *msg);   /* 0, or -1 + errno */
struct AMessage *aeth_get_msg(struct AMsgPort *port);  /* NULL when none waits; free or reply it */
struct AMessage *aeth_wait_port(struct AMsgPort *port);/* waits, then like aeth_get_msg() */
int      aeth_reply_msg(struct AMessage *msg);        /* sends it back and frees this copy */

#endif
