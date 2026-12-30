/* AetherOS — the Linux base: read-only squashfs files in SYS:Linux, one of them mounted at
 * $AETHER_RUN/linux for C:RunLinux. SPDX-License-Identifier: LicenseRef-LCL-1.5 */
#ifndef AETHER_LINUXBASE_H
#define AETHER_LINUXBASE_H

#include <stddef.h>
#include <time.h>

#define AETH_LB_DIR    "SYS:Linux"
#define AETH_LB_ACTIVE "SYS:Linux/Active"   /* one line: the file name of the chosen base */

struct aeth_lb_entry
{
    char name[128];          /* base-24.04-20261229.sqfs */
    char path[1024];         /* host path */
    long long size;
    time_t mtime;
    char info[256];          /* first line of the .txt beside it, or "" */
    int active;              /* the chosen one (Active, or else the newest) */
    int mounted;             /* the one at $AETHER_RUN/linux now */
};

/* The bases in SYS:Linux, newest name first; returns how many (≤ max), -1 when there is no SYS:Linux */
int aeth_lb_list(struct aeth_lb_entry *out, int max);
/* Choose a base for the next mount (writes SYS:Linux/Active); NULL = the newest */
int aeth_lb_set_active(const char *name);
/* Mount the chosen base at $AETHER_RUN/linux (unmounting the one there): 0 or -errno */
int aeth_lb_mount_active(void);
/* Mount one squashfs file read-only at DIR through a loop device: 0 or -errno */
int aeth_lb_mount(const char *sqfs, const char *dir);
/* The mount point: $AETHER_RUN/linux */
const char *aeth_lb_mountpoint(void);

#endif
