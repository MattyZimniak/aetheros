/*
 * AetherOS libaether — AppImages: the squashfs inside them read directly (no mounting, no FUSE),
 * for Workbench's icons and names. Also a small read-only squashfs reader (gzip, zstd, xz).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#ifndef AETHER_APPIMAGE_H
#define AETHER_APPIMAGE_H

#include <stddef.h>
#include <sys/types.h>

/* 2 for a type-2 AppImage (squashfs), 1 for type 1 (ISO 9660), 0 for anything else */
int aeth_appimage_type(const char *path);
/* where the squashfs starts in a type-2 AppImage (the end of the ELF runtime), -1 if not one */
off_t aeth_appimage_offset(const char *path);

/* A file from the AppImage's root by name ("hello.desktop", ".DirIcon"), symbolic links followed;
 * *data is malloc'd (free it). 0 or -errno. Files larger than max are refused (-EFBIG). */
int aeth_appimage_read(const char *path, const char *name, unsigned char **data, size_t *len, size_t max);

/* The program's icon: .DirIcon, else the Icon= of its .desktop file (.png, .svg, .xpm in the root).
 * *data malloc'd; *kind "png", "svg" or "" (unknown). 0 or -errno. */
int aeth_appimage_icon(const char *path, unsigned char **data, size_t *len, const char **kind);

/* Name= and Comment= of the .desktop file in the root ("" when none). 0 or -errno. */
int aeth_appimage_desktop(const char *path, char *name, size_t nlen, char *comment, size_t clen);

/* --- the squashfs reader underneath (an image starting at OFFSET in FD) */
struct aeth_sqfs;
struct aeth_sqfs *aeth_sqfs_open(int fd, off_t offset);
void aeth_sqfs_close(struct aeth_sqfs *fs);
/* read a file by its path from the root ("a/b.png"), links followed: as aeth_appimage_read */
int aeth_sqfs_read(struct aeth_sqfs *fs, const char *path, unsigned char **data, size_t *len, size_t max);
/* call fn for each name in the root directory (type: 1 dir, 2 file, 3 link); stop when fn returns non-zero */
int aeth_sqfs_list_root(struct aeth_sqfs *fs, int (*fn)(const char *name, int type, void *ud), void *ud);

#endif
