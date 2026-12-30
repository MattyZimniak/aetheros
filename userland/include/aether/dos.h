/*
 * AetherOS libaether — AmigaDOS paths on top of Linux.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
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
#include <stdint.h>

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

/*
 * ReadArgs: command arguments by an AmigaDOS template, e.g. "FROM/M/A,TO/A,ALL/S,BUF=BUFFER/K/N".
 *   /A required   /K keyword must be given   /S switch   /T toggle   /N number   /M many   /F rest of line
 * Keywords match without case, as "TO x" or "TO=x"; "A=B" lists aliases. Everything else fills the
 * items in order; a /M item takes what is left, except what a later /A item needs.
 * array[i] after the call:  /S /T -> 0 or 1;  /N -> (intptr_t)(long *);  /M -> (intptr_t)(char **), NULL-ended;
 * others -> (intptr_t)(char *); 0 when not given. Strings point into argv or an internal copy.
 * Returns 0, or -1 with a message in aeth_fault() ("?" alone prints the template and returns -1, errno 0).
 */
int aeth_readargs(const char *tmpl, intptr_t *array, int nitems, int argc, char **argv);
void aeth_freeargs(void);
const char *aeth_fault(void);

/*
 * AmigaDOS patterns, compared without case:  ?  one character   #?  anything   #x  any number of x
 * (a|b)  either   ~x  anything but x   [a-z]  a class   %  nothing   '  takes the next character literally.
 */
int aeth_is_wild(const char *pattern);
int aeth_match(const char *pattern, const char *name);

/* "Tuesday 29-Dec-26 16:10:02" parts, as the Amiga prints dates; buf at least 32 bytes */
#include <time.h>
void aeth_date(time_t t, char *day, char *date, char *tm);
/* protection bits "----rwed" from a Linux mode (h s p a r w e d) */
void aeth_protection(unsigned mode, char out[9]);

/* Return codes, as AmigaDOS */
#define RETURN_OK     0
#define RETURN_WARN   5
#define RETURN_ERROR 10
#define RETURN_FAIL  20

#endif
