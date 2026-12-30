/*
 * AetherOS libaether — AppImages and a read-only squashfs 4.0 reader (see aether/appimage.h).
 * Written from the squashfs on-disk format: superblock, metadata blocks (8 KiB, 2-byte header),
 * inode and directory tables, data blocks and fragments. Compressors: gzip, xz, zstd.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/appimage.h>

#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <lzma.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>
#include <zstd.h>

#define SQFS_MAGIC  0x73717368u
#define META_SIZE   8192
#define MAX_LINKS   8

enum { C_GZIP = 1, C_XZ = 4, C_ZSTD = 6 };
enum { T_DIR = 1, T_FILE = 2, T_LINK = 3, T_XDIR = 8, T_XFILE = 9, T_XLINK = 10 };

struct aeth_sqfs
{
    int fd;
    off_t base;
    uint32_t block_size;
    uint16_t comp;
    uint64_t root_ref, inode_table, dir_table, frag_table, bytes_used;
    uint32_t frag_count;
};

static uint16_t le16(const unsigned char *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t le32(const unsigned char *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t le64(const unsigned char *p) { return le32(p) | (uint64_t)le32(p + 4) << 32; }

static int rd(struct aeth_sqfs *fs, uint64_t pos, void *buf, size_t len)
{
    if (pos + len > fs->bytes_used)
        return -EINVAL;
    size_t done = 0;
    while (done < len)
    {
        ssize_t n = pread(fs->fd, (char *)buf + done, len - done, fs->base + (off_t)(pos + done));
        if (n <= 0)
            return n < 0 ? -errno : -EIO;
        done += (size_t)n;
    }
    return 0;
}

/* decompress SRC into DST (capacity cap); the output size or -errno */
static long unpack(struct aeth_sqfs *fs, const unsigned char *src, size_t slen, unsigned char *dst, size_t cap)
{
    switch (fs->comp)
    {
    case C_GZIP:
    {
        uLongf out = cap;
        return uncompress(dst, &out, src, slen) == Z_OK ? (long)out : -EIO;
    }
    case C_ZSTD:
    {
        size_t r = ZSTD_decompress(dst, cap, src, slen);
        return ZSTD_isError(r) ? -EIO : (long)r;
    }
    case C_XZ:
    {
        uint64_t memlimit = 64u << 20;
        size_t in = 0, out = 0;
        lzma_ret r = lzma_stream_buffer_decode(&memlimit, 0, NULL, src, &in, slen, dst, &out, cap);
        return r == LZMA_OK ? (long)out : -EIO;
    }
    }
    return -ENOTSUP;
}

/* one metadata block at absolute position POS: its contents into out (≤ 8 KiB); *next = the one after */
static long meta_block(struct aeth_sqfs *fs, uint64_t pos, unsigned char *out, uint64_t *next)
{
    unsigned char h[2], raw[META_SIZE];
    if (rd(fs, pos, h, 2))
        return -EIO;
    uint16_t hdr = le16(h), size = hdr & 0x7fff;
    if (!size || size > META_SIZE)
        return -EINVAL;
    *next = pos + 2 + size;
    if (hdr & 0x8000)
        return rd(fs, pos + 2, out, size) ? -EIO : size;
    if (rd(fs, pos + 2, raw, size))
        return -EIO;
    return unpack(fs, raw, size, out, META_SIZE);
}

/* LEN bytes of the metadata stream starting at block POS, OFFSET into it; pos and offset are moved past them */
static int meta_read(struct aeth_sqfs *fs, uint64_t *pos, uint32_t *offset, void *dst, size_t len)
{
    unsigned char blk[META_SIZE];
    while (len)
    {
        uint64_t next;
        long n = meta_block(fs, *pos, blk, &next);
        if (n < 0)
            return (int)n;
        if (*offset >= (uint32_t)n)
            return -EINVAL;
        size_t take = (size_t)n - *offset;
        if (take > len)
            take = len;
        memcpy(dst, blk + *offset, take);
        dst = (char *)dst + take;
        len -= take;
        *offset += (uint32_t)take;
        if (*offset == (uint32_t)n)
        {
            *pos = next;
            *offset = 0;
        }
    }
    return 0;
}

struct inode
{
    int type;              /* T_DIR, T_FILE, T_LINK (extended ones folded in) */
    /* dir */
    uint32_t dir_block, dir_size;
    uint16_t dir_offset;
    /* file */
    uint64_t blocks_start, size;
    uint32_t frag, frag_off;
    uint64_t bl_pos;       /* where the block size list starts in the inode table */
    uint32_t bl_off;
    /* link */
    char target[256];
};

static int read_inode(struct aeth_sqfs *fs, uint64_t ref, struct inode *in)
{
    uint64_t pos = fs->inode_table + (ref >> 16);
    uint32_t off = (uint32_t)(ref & 0xffff);
    unsigned char h[16], b[40];
    if (meta_read(fs, &pos, &off, h, 16))
        return -EIO;
    memset(in, 0, sizeof(*in));
    switch (le16(h))
    {
    case T_DIR:
        if (meta_read(fs, &pos, &off, b, 16))
            return -EIO;
        in->type = T_DIR;
        in->dir_block = le32(b);
        in->dir_size = le16(b + 8);
        in->dir_offset = le16(b + 10);
        return 0;
    case T_XDIR:
        if (meta_read(fs, &pos, &off, b, 24))
            return -EIO;
        in->type = T_DIR;
        in->dir_size = le32(b + 4);
        in->dir_block = le32(b + 8);
        in->dir_offset = le16(b + 18);
        return 0;
    case T_FILE:
        if (meta_read(fs, &pos, &off, b, 16))
            return -EIO;
        in->type = T_FILE;
        in->blocks_start = le32(b);
        in->frag = le32(b + 4);
        in->frag_off = le32(b + 8);
        in->size = le32(b + 12);
        break;
    case T_XFILE:
        if (meta_read(fs, &pos, &off, b, 40))
            return -EIO;
        in->type = T_FILE;
        in->blocks_start = le64(b);
        in->size = le64(b + 8);
        in->frag = le32(b + 28);
        in->frag_off = le32(b + 32);
        break;
    case T_LINK:
    case T_XLINK:
    {
        if (meta_read(fs, &pos, &off, b, 8))
            return -EIO;
        uint32_t n = le32(b + 4);
        if (n >= sizeof(in->target))
            return -ENAMETOOLONG;
        if (meta_read(fs, &pos, &off, in->target, n))
            return -EIO;
        in->target[n] = 0;
        in->type = T_LINK;
        return 0;
    }
    default:
        in->type = 0;      /* devices, fifos: of no use here */
        return 0;
    }
    in->bl_pos = pos;
    in->bl_off = off;
    return 0;
}

/* walk a directory: fn(name, inode ref, type) for each entry until it returns non-zero */
static int walk_dir(struct aeth_sqfs *fs, const struct inode *dir,
                    int (*fn)(const char *name, uint64_t ref, int type, void *ud), void *ud)
{
    if (dir->type != T_DIR)
        return -ENOTDIR;
    uint64_t pos = fs->dir_table + dir->dir_block;
    uint32_t off = dir->dir_offset;
    /* the size counts 3 bytes more than the listing ("." and "..") */
    long left = (long)dir->dir_size - 3;
    while (left > 12)
    {
        unsigned char h[12];
        if (meta_read(fs, &pos, &off, h, 12))
            return -EIO;
        left -= 12;
        uint32_t count = le32(h) + 1, start = le32(h + 4);
        for (uint32_t i = 0; i < count && left > 0; i++)
        {
            unsigned char e[8];
            char name[257];
            if (meta_read(fs, &pos, &off, e, 8))
                return -EIO;
            uint16_t ioff = le16(e), type = le16(e + 4), nlen = (uint16_t)(le16(e + 6) + 1);
            if (meta_read(fs, &pos, &off, name, nlen))
                return -EIO;
            name[nlen] = 0;
            left -= 8 + nlen;
            int t = type == T_XDIR ? T_DIR : type == T_XFILE ? T_FILE : type == T_XLINK ? T_LINK : type;
            int r = fn(name, (uint64_t)start << 16 | ioff, t, ud);
            if (r)
                return r;
        }
    }
    return 0;
}

struct find { const char *name; uint64_t ref; int found; };
static int find_cb(const char *name, uint64_t ref, int type, void *ud)
{
    (void)type;
    struct find *f = ud;
    if (strcmp(name, f->name))
        return 0;
    f->ref = ref;
    f->found = 1;
    return 1;
}

/* resolve a path (components separated by '/') to an inode, following links (relative or absolute) */
static int lookup(struct aeth_sqfs *fs, const char *path, struct inode *out, int depth)
{
    if (depth > MAX_LINKS)
        return -ELOOP;
    char buf[1024];
    snprintf(buf, sizeof(buf), "%s", path);
    struct inode cur, parent;
    if (read_inode(fs, fs->root_ref, &cur))
        return -EIO;
    char *save = NULL, *dirpath_end = buf;
    char walked[1024] = "";
    for (char *c = strtok_r(buf, "/", &save); c; c = strtok_r(NULL, "/", &save))
    {
        (void)dirpath_end;
        if (!strcmp(c, "."))
            continue;
        parent = cur;
        struct find f = { c, 0, 0 };
        int r = walk_dir(fs, &parent, find_cb, &f);
        if (r < 0)
            return r;
        if (!f.found)
            return -ENOENT;
        if (read_inode(fs, f.ref, &cur))
            return -EIO;
        if (cur.type == T_LINK)
        {
            char next[1024];
            const char *rest = save && *save ? save : "";
            if (cur.target[0] == '/')
                snprintf(next, sizeof(next), "%s%s%s", cur.target + 1, *rest ? "/" : "", rest);
            else
                snprintf(next, sizeof(next), "%s%s%s%s%s", walked, *walked ? "/" : "", cur.target, *rest ? "/" : "", rest);
            return lookup(fs, next, out, depth + 1);
        }
        size_t wl = strlen(walked);
        snprintf(walked + wl, sizeof(walked) - wl, "%s%s", wl ? "/" : "", c);
    }
    *out = cur;
    return 0;
}

static int read_file(struct aeth_sqfs *fs, const struct inode *in, unsigned char **data, size_t *len, size_t max)
{
    if (in->type != T_FILE)
        return -EISDIR;
    if (in->size > max)
        return -EFBIG;
    size_t size = (size_t)in->size;
    unsigned char *out = malloc(size ? size : 1);
    unsigned char *raw = malloc(fs->block_size);
    if (!out || !raw)
    {
        free(out);
        free(raw);
        return -ENOMEM;
    }
    int has_frag = in->frag != 0xffffffffu;
    size_t nblocks = has_frag ? size / fs->block_size : (size + fs->block_size - 1) / fs->block_size;
    uint64_t pos = in->bl_pos, dpos = in->blocks_start;
    uint32_t off = in->bl_off;
    size_t done = 0;
    int err = 0;
    for (size_t i = 0; i < nblocks && !err; i++)
    {
        unsigned char w[4];
        if (meta_read(fs, &pos, &off, w, 4))
        {
            err = -EIO;
            break;
        }
        uint32_t bs = le32(w), csize = bs & 0xffffff;
        size_t want = size - done < fs->block_size ? size - done : fs->block_size;
        if (!csize)
            memset(out + done, 0, want);                  /* sparse */
        else if (bs & (1u << 24))
        {
            if (csize > want || rd(fs, dpos, out + done, csize))
                err = -EIO;
        }
        else
        {
            if (csize > fs->block_size || rd(fs, dpos, raw, csize))
                err = -EIO;
            else
            {
                long n = unpack(fs, raw, csize, out + done, want);
                if (n < 0)
                    err = (int)n;
            }
        }
        dpos += csize;
        done += want;
    }
    if (!err && has_frag && done < size)
    {
        /* the tail is in a fragment block: its location from the fragment table */
        unsigned char loc[8], fe[16];
        uint64_t idx = in->frag;
        if (idx >= fs->frag_count || rd(fs, fs->frag_table + (idx / 512) * 8, loc, 8))
            err = -EIO;
        else
        {
            uint64_t mpos = le64(loc);
            uint32_t moff = (uint32_t)((idx % 512) * 16);
            if (meta_read(fs, &mpos, &moff, fe, 16))
                err = -EIO;
            else
            {
                uint64_t start = le64(fe);
                uint32_t fsz = le32(fe + 8), csize = fsz & 0xffffff;
                unsigned char *frag = malloc(fs->block_size);
                long n = -ENOMEM;
                if (frag && csize <= fs->block_size && !rd(fs, start, raw, csize))
                {
                    if (fsz & (1u << 24))
                    {
                        memcpy(frag, raw, csize);
                        n = csize;
                    }
                    else
                        n = unpack(fs, raw, csize, frag, fs->block_size);
                }
                if (n < 0 || in->frag_off + (size - done) > (size_t)n)
                    err = n < 0 ? (int)n : -EIO;
                else
                    memcpy(out + done, frag + in->frag_off, size - done);
                free(frag);
            }
        }
    }
    free(raw);
    if (err)
    {
        free(out);
        return err;
    }
    *data = out;
    *len = size;
    return 0;
}

struct aeth_sqfs *aeth_sqfs_open(int fd, off_t offset)
{
    unsigned char sb[96];
    if (pread(fd, sb, sizeof(sb), offset) != (ssize_t)sizeof(sb) || le32(sb) != SQFS_MAGIC || le16(sb + 28) != 4)
        return NULL;
    struct aeth_sqfs *fs = calloc(1, sizeof(*fs));
    if (!fs)
        return NULL;
    fs->fd = fd;
    fs->base = offset;
    fs->block_size = le32(sb + 12);
    fs->frag_count = le32(sb + 16);
    fs->comp = le16(sb + 20);
    fs->root_ref = le64(sb + 32);
    fs->bytes_used = le64(sb + 40);
    fs->inode_table = le64(sb + 64);
    fs->dir_table = le64(sb + 72);
    fs->frag_table = le64(sb + 80);
    if (fs->block_size < 4096 || fs->block_size > (1u << 20) ||
        (fs->comp != C_GZIP && fs->comp != C_XZ && fs->comp != C_ZSTD))
    {
        free(fs);
        return NULL;
    }
    return fs;
}

void aeth_sqfs_close(struct aeth_sqfs *fs)
{
    free(fs);
}

int aeth_sqfs_read(struct aeth_sqfs *fs, const char *path, unsigned char **data, size_t *len, size_t max)
{
    struct inode in;
    int r = lookup(fs, path, &in, 0);
    return r ? r : read_file(fs, &in, data, len, max);
}

struct listud { int (*fn)(const char *, int, void *); void *ud; };
static int list_cb(const char *name, uint64_t ref, int type, void *ud)
{
    (void)ref;
    struct listud *l = ud;
    return l->fn(name, type, l->ud);
}

int aeth_sqfs_list_root(struct aeth_sqfs *fs, int (*fn)(const char *, int, void *), void *ud)
{
    struct inode root;
    if (read_inode(fs, fs->root_ref, &root))
        return -EIO;
    struct listud l = { fn, ud };
    int r = walk_dir(fs, &root, list_cb, &l);
    return r < 0 ? r : 0;
}

/* ------------------------------------------------------------------ AppImages */

int aeth_appimage_type(const char *path)
{
    unsigned char h[11];
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    ssize_t n = read(fd, h, sizeof(h));
    close(fd);
    if (n != 11 || memcmp(h, ELFMAG, SELFMAG) || h[8] != 'A' || h[9] != 'I')
        return 0;
    return h[10] == 1 || h[10] == 2 ? h[10] : 0;
}

off_t aeth_appimage_offset(const char *path)
{
    if (aeth_appimage_type(path) != 2)
        return -1;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    off_t off = -1;
    unsigned char e[64];
    if (read(fd, e, sizeof(e)) == (ssize_t)sizeof(e))
    {
        /* the runtime ends after its section headers; the squashfs follows */
        if (e[EI_CLASS] == ELFCLASS64)
            off = (off_t)(le64(e + 0x28) + (uint64_t)le16(e + 0x3a) * le16(e + 0x3c));
        else if (e[EI_CLASS] == ELFCLASS32)
            off = (off_t)(le32(e + 0x20) + (uint32_t)le16(e + 0x2e) * le16(e + 0x30));
    }
    close(fd);
    return off;
}

static struct aeth_sqfs *open_appimage(const char *path, int *fdp)
{
    off_t off = aeth_appimage_offset(path);
    if (off <= 0)
        return NULL;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return NULL;
    struct aeth_sqfs *fs = aeth_sqfs_open(fd, off);
    if (!fs)
    {
        close(fd);
        return NULL;
    }
    *fdp = fd;
    return fs;
}

int aeth_appimage_read(const char *path, const char *name, unsigned char **data, size_t *len, size_t max)
{
    int fd;
    struct aeth_sqfs *fs = open_appimage(path, &fd);
    if (!fs)
        return -ENOEXEC;
    int r = aeth_sqfs_read(fs, name, data, len, max);
    aeth_sqfs_close(fs);
    close(fd);
    return r;
}

struct desk { char name[256]; };
static int desk_cb(const char *name, int type, void *ud)
{
    size_t n = strlen(name);
    if (type != T_DIR && n > 8 && !strcmp(name + n - 8, ".desktop"))
    {
        snprintf(((struct desk *)ud)->name, sizeof(((struct desk *)ud)->name), "%s", name);
        return 1;
    }
    return 0;
}

/* KEY= of the [Desktop Entry] section (unlocalized) */
static void desktop_key(const char *text, size_t len, const char *key, char *out, size_t olen)
{
    out[0] = 0;
    size_t kl = strlen(key);
    int in_entry = 0;
    for (size_t i = 0; i < len;)
    {
        size_t e = i;
        while (e < len && text[e] != '\n')
            e++;
        const char *l = text + i;
        size_t ll = e - i;
        if (ll && l[0] == '[')
            in_entry = ll >= 15 && !strncmp(l, "[Desktop Entry]", 15);
        else if (in_entry && ll > kl && !strncmp(l, key, kl) && l[kl] == '=')
        {
            size_t v = ll - kl - 1;
            if (v >= olen)
                v = olen - 1;
            memcpy(out, l + kl + 1, v);
            out[v] = 0;
            out[strcspn(out, "\r")] = 0;
            return;
        }
        i = e + 1;
    }
}

int aeth_appimage_desktop(const char *path, char *name, size_t nlen, char *comment, size_t clen)
{
    if (nlen) name[0] = 0;
    if (clen) comment[0] = 0;
    int fd;
    struct aeth_sqfs *fs = open_appimage(path, &fd);
    if (!fs)
        return -ENOEXEC;
    struct desk d = { "" };
    aeth_sqfs_list_root(fs, desk_cb, &d);
    unsigned char *t = NULL;
    size_t tl = 0;
    int r = d.name[0] ? aeth_sqfs_read(fs, d.name, &t, &tl, 1 << 20) : -ENOENT;
    if (!r)
    {
        if (nlen) desktop_key((char *)t, tl, "Name", name, nlen);
        if (clen) desktop_key((char *)t, tl, "Comment", comment, clen);
        free(t);
    }
    aeth_sqfs_close(fs);
    close(fd);
    return r;
}

static const char *sniff(const unsigned char *d, size_t n)
{
    if (n >= 8 && !memcmp(d, "\x89PNG\r\n\x1a\n", 8))
        return "png";
    for (size_t i = 0; i < n && i < 512; i++)
        if (n - i >= 4 && !memcmp(d + i, "<svg", 4))
            return "svg";
    return "";
}

int aeth_appimage_icon(const char *path, unsigned char **data, size_t *len, const char **kind)
{
    int fd;
    struct aeth_sqfs *fs = open_appimage(path, &fd);
    if (!fs)
        return -ENOEXEC;
    const size_t max = 8u << 20;
    int r = aeth_sqfs_read(fs, ".DirIcon", data, len, max);
    if (r)
    {
        /* Icon= of the .desktop file: NAME.png / NAME.svg in the root */
        struct desk d = { "" };
        unsigned char *t = NULL;
        size_t tl = 0;
        aeth_sqfs_list_root(fs, desk_cb, &d);
        if (d.name[0] && !aeth_sqfs_read(fs, d.name, &t, &tl, 1 << 20))
        {
            char icon[200], p[256];
            desktop_key((char *)t, tl, "Icon", icon, sizeof(icon));
            free(t);
            static const char *ext[] = { ".png", ".svg", ".xpm", "" };
            for (int i = 0; icon[0] && r && i < 4; i++)
            {
                snprintf(p, sizeof(p), "%s%s", icon, ext[i]);
                r = aeth_sqfs_read(fs, p, data, len, max);
            }
        }
    }
    if (!r)
        *kind = sniff(*data, *len);
    aeth_sqfs_close(fs);
    close(fd);
    return r;
}
