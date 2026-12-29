/*
 * AetherOS libaether — AmigaDOS paths on top of Linux.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Programs speak Amiga paths ("Work:Projekty/list.txt", "SYS:C/Dir", "/" = parent dir);
 * the files live on ext4. This layer turns one into the other.
 *
 *   Volumes  — named roots of mounted file systems (SYS:, Work:, RAM:).
 *   Assigns  — logical names for one or more directories (C:, LIBS:, ENVARC:);
 *              a multi-assign (Assign LIBS: ... ADD) is searched in order.
 *
 * Both live in the runtime directory shared by all processes ($AETHER_RUN, default
 * /run/aether): vol/<Name> is a symbolic link to the volume's root, assign/<Name> a
 * text file with one Linux directory per line. Names compare case-insensitively, as
 * on the Amiga; a file name too, when the directory holds no exact match.
 */
#ifndef AETHER_DOS_H
#define AETHER_DOS_H

#include <stddef.h>

#define AETHER_NAME_MAX   31          /* longest volume or assign name, without ':' */
#define AETHER_PATH_MAX   4096

/* aeth_resolve() flags */
#define ARF_EXISTING  0x1   /* the object must exist: a multi-assign tries each directory */
#define ARF_PARENT    0x2   /* only the directory part must exist (for creating a file)    */

/* aeth_assign() modes, as the Assign command */
enum aeth_assign_mode { ASSIGN_SET, ASSIGN_ADD, ASSIGN_REMOVE_PATH, ASSIGN_REMOVE };

/* Runtime directory for this process (AETHER_RUN or /run/aether) */
const char *aeth_rundir(void);

/*
 * Amiga path -> Linux path. Relative paths are taken from the current directory;
 * ":" alone at the start means the root of the current volume.
 * Returns 0, or -1 with errno: ENOENT (no such volume, assign or object),
 * ENAMETOOLONG, EINVAL (malformed path).
 */
int aeth_resolve(const char *apath, int flags, char *out, size_t outsz);

/* Linux path -> Amiga path ("/mnt/work/a" -> "Work:a"), by the volume holding it */
int aeth_to_amiga(const char *hostpath, char *out, size_t outsz);

/* Volumes: name without ':' */
int aeth_volume_add(const char *name, const char *hostroot);
int aeth_volume_remove(const char *name);

/* Assigns: name without ':'; hostdir is ignored for ASSIGN_REMOVE */
int aeth_assign(const char *name, const char *hostdir, enum aeth_assign_mode mode);

/*
 * Walk volumes (kind 'V') and assigns (kind 'A'); for a multi-assign the callback
 * gets each directory in turn. Stops when the callback returns non-zero.
 */
typedef int (*aeth_device_cb)(char kind, const char *name, const char *hostpath, void *user);
int aeth_devices(aeth_device_cb cb, void *user);

#endif
