/*
 * AetherOS libaether — file types (see include/aether/filetype.h).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/filetype.h>
#include <aether/dos.h>

#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAXT     160
#define MAXMAGIC 4
#define HEAD     4096

struct magic { int off; int len; unsigned char b[32]; };

struct ftype
{
    struct aeth_filetype t;
    char   ext[128];            /* ",png,apng," */
    struct magic m[MAXMAGIC];
    int    nm;
    int    textonly;
};

static struct ftype types[MAXT];
static int ntypes = -1;

#define MV "SYS:Utilities/MultiView"
#define ED "SYS:Tools/Ed"

/* the built-in list: also what DEVS:DataTypes/filetypes holds in a fresh system */
static const char *builtin =
    "; AetherOS: typy plików (DataTypes). Najpierw zawartość (magic), potem nazwa.\n"
    "; type=NAZWA desc=\"OPIS\" group=GRUPA ext=ROZ,ROZ magic=OFFSET:HEX|OFFSET:HEX text=1 tool=PROGRAM\n"
    "; grupy: text document image sound music video archive program script font disk other\n"
    "type=png desc=\"Obraz PNG\" group=image ext=png magic=0:89504e470d0a1a0a tool=" MV "\n"
    "type=jpeg desc=\"Obraz JPEG\" group=image ext=jpg,jpeg,jfif magic=0:ffd8ff tool=" MV "\n"
    "type=gif desc=\"Obraz GIF\" group=image ext=gif magic=0:474946383761|0:474946383961 tool=" MV "\n"
    "type=bmp desc=\"Obraz BMP\" group=image ext=bmp magic=0:424d tool=" MV "\n"
    "type=ilbm desc=\"Obraz IFF ILBM (Amiga)\" group=image ext=iff,ilbm,lbm magic=8:494c424d tool=" MV "\n"
    "type=webp desc=\"Obraz WebP\" group=image ext=webp magic=8:57454250\n"
    "type=svg desc=\"Grafika SVG\" group=image ext=svg\n"
    "type=psd desc=\"Obraz Photoshop\" group=image ext=psd magic=0:38425053 tool=" MV "\n"
    "type=tga desc=\"Obraz TGA\" group=image ext=tga tool=" MV "\n"
    "type=wav desc=\"Dźwięk WAV\" group=sound ext=wav magic=8:57415645\n"
    "type=8svx desc=\"Dźwięk IFF 8SVX (Amiga)\" group=sound ext=8svx,iff magic=8:38535658\n"
    "type=mp3 desc=\"Muzyka MP3\" group=sound ext=mp3 magic=0:494433|0:fffb|0:fff3\n"
    "type=ogg desc=\"Dźwięk Ogg\" group=sound ext=ogg,oga,opus magic=0:4f676753\n"
    "type=flac desc=\"Dźwięk FLAC\" group=sound ext=flac magic=0:664c6143\n"
    "type=mod desc=\"Moduł ProTracker\" group=music ext=mod magic=1080:4d2e4b2e|1080:4d214b21|1080:464c5434\n"
    "type=med desc=\"Moduł OctaMED\" group=music ext=med,mmd magic=0:4d4d4430|0:4d4d4431|0:4d4d4432|0:4d4d4433\n"
    "type=xm desc=\"Moduł FastTracker\" group=music ext=xm magic=0:457874656e646564204d6f64756c65\n"
    "type=s3m desc=\"Moduł ScreamTracker\" group=music ext=s3m magic=44:5343524d\n"
    "type=it desc=\"Moduł Impulse Tracker\" group=music ext=it magic=0:494d504d\n"
    "type=sid desc=\"Muzyka SID (C64)\" group=music ext=sid magic=0:50534944|0:52534944\n"
    "type=mp4 desc=\"Film MP4\" group=video ext=mp4,m4v,mov magic=4:66747970\n"
    "type=mkv desc=\"Film Matroska\" group=video ext=mkv,webm magic=0:1a45dfa3\n"
    "type=avi desc=\"Film AVI\" group=video ext=avi magic=8:41564920\n"
    "type=lha desc=\"Archiwum LhA\" group=archive ext=lha,lzh magic=2:2d6c68|2:2d6c7a\n"
    "type=lzx desc=\"Archiwum LZX\" group=archive ext=lzx magic=0:4c5a5800\n"
    "type=zip desc=\"Archiwum ZIP\" group=archive ext=zip,jar magic=0:504b0304|0:504b0506\n"
    "type=7z desc=\"Archiwum 7-Zip\" group=archive ext=7z magic=0:377abcaf271c\n"
    "type=gzip desc=\"Plik gzip\" group=archive ext=gz,tgz magic=0:1f8b\n"
    "type=xz desc=\"Plik xz\" group=archive ext=xz,txz magic=0:fd377a585a00\n"
    "type=zstd desc=\"Plik zstd\" group=archive ext=zst magic=0:28b52ffd\n"
    "type=bzip2 desc=\"Plik bzip2\" group=archive ext=bz2,tbz magic=0:425a68\n"
    "type=tar desc=\"Archiwum tar\" group=archive ext=tar magic=257:7573746172\n"
    "type=rar desc=\"Archiwum RAR\" group=archive ext=rar magic=0:526172211a07\n"
    "type=adf desc=\"Obraz dyskietki Amigi (ADF)\" group=disk ext=adf magic=0:444f5300|0:444f5301|0:444f5302|0:444f5303\n"
    "type=dms desc=\"Obraz dyskietki DMS\" group=disk ext=dms magic=0:444d5321\n"
    "type=hdf desc=\"Obraz dysku Amigi (HDF)\" group=disk ext=hdf,hdz\n"
    "type=iso desc=\"Obraz płyty ISO\" group=disk ext=iso magic=32769:4344303031\n"
    "type=img desc=\"Obraz dysku\" group=disk ext=img\n"
    "type=pdf desc=\"Dokument PDF\" group=document ext=pdf magic=0:25504446\n"
    "type=odf desc=\"Dokument OpenDocument\" group=document ext=odt,ods,odp\n"
    "type=docx desc=\"Dokument Word\" group=document ext=docx,doc\n"
    "type=guide desc=\"Dokument AmigaGuide\" group=document ext=guide text=1 tool=" MV "\n"
    "type=html desc=\"Strona HTML\" group=document ext=html,htm text=1 tool=" MV "\n"
    "type=ttf desc=\"Czcionka TrueType\" group=font ext=ttf magic=0:00010000|0:74727565\n"
    "type=otf desc=\"Czcionka OpenType\" group=font ext=otf magic=0:4f54544f\n"
    "type=psf desc=\"Czcionka PSF\" group=font ext=psf magic=0:3604|0:72b54a86\n"
    "type=appimage desc=\"Program Linuksa (AppImage)\" group=program ext=appimage magic=8:414902|8:414901 tool=C:RunLinux\n"
    "type=elf desc=\"Program\" group=program magic=0:7f454c46\n"
    "type=hunk desc=\"Program Amigi (68k)\" group=program magic=0:000003f3\n"
    "type=exe desc=\"Program Windows\" group=program ext=exe,com,dll magic=0:4d5a\n"
    "type=script desc=\"Skrypt\" group=script magic=0:2321 text=1 tool=" ED "\n"
    "type=amigados desc=\"Skrypt AmigaDOS\" group=script ext=script,sh text=1 tool=" ED "\n"
    "type=rexx desc=\"Skrypt ARexx\" group=script ext=rexx text=1 tool=" ED "\n"
    "type=source desc=\"Kod źródłowy\" group=text ext=c,h,cpp,hpp,cc,py,rs,go,js,ts,java,asm,s,i,pl,lua text=1 tool=" ED "\n"
    "type=prefs desc=\"Ustawienia\" group=text ext=prefs,conf,cfg,ini,json,toml,yaml,yml,xml text=1 tool=" ED "\n"
    "type=readme desc=\"Tekst\" group=text ext=txt,md,readme,nfo,diz,log,csv text=1 tool=" MV "\n";

static int hexval(char c)
{
    return isdigit((unsigned char)c) ? c - '0' : (tolower((unsigned char)c) - 'a' + 10);
}

static const char *value(const char *s, char *out, size_t size)
{
    size_t o = 0;
    if (*s == '"')
    {
        s++;
        while (*s && *s != '"' && o + 1 < size)
            out[o++] = *s++;
        if (*s == '"')
            s++;
    }
    else
        while (*s && !isspace((unsigned char)*s) && o + 1 < size)
            out[o++] = *s++;
    out[o] = 0;
    return s;
}

static int group_of(const char *g)
{
    static const char *names[] = { "other", "text", "document", "image", "sound", "music", "video", "archive",
                                   "program", "script", "font", "disk" };
    for (int i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++)
        if (!strcasecmp(g, names[i]))
            return i;
    return FTG_OTHER;
}

static void parse_line(const char *line)
{
    if (ntypes >= MAXT)
        return;
    struct ftype ft;
    memset(&ft, 0, sizeof(ft));
    const char *s = line;
    char key[32], val[300];
    while (*s)
    {
        while (isspace((unsigned char)*s))
            s++;
        if (!*s || *s == ';' || *s == '#')
            break;
        size_t k = 0;
        while (*s && *s != '=' && !isspace((unsigned char)*s) && k + 1 < sizeof(key))
            key[k++] = *s++;
        key[k] = 0;
        if (*s != '=')
            break;
        s = value(s + 1, val, sizeof(val));
        if (!strcasecmp(key, "type")) snprintf(ft.t.name, sizeof(ft.t.name), "%s", val);
        else if (!strcasecmp(key, "desc")) snprintf(ft.t.desc, sizeof(ft.t.desc), "%s", val);
        else if (!strcasecmp(key, "group")) ft.t.group = group_of(val);
        else if (!strcasecmp(key, "tool")) snprintf(ft.t.tool, sizeof(ft.t.tool), "%s", val);
        else if (!strcasecmp(key, "text")) ft.textonly = atoi(val);
        else if (!strcasecmp(key, "ext"))
        {
            snprintf(ft.ext, sizeof(ft.ext), ",%s,", val);
            for (char *c = ft.ext; *c; c++)
                *c = (char)tolower((unsigned char)*c);
        }
        else if (!strcasecmp(key, "magic"))
        {
            char *save = NULL;
            for (char *part = strtok_r(val, "|", &save); part && ft.nm < MAXMAGIC; part = strtok_r(NULL, "|", &save))
            {
                char *colon = strchr(part, ':');
                if (!colon)
                    continue;
                struct magic *m = &ft.m[ft.nm];
                m->off = atoi(part);
                m->len = 0;
                for (char *h = colon + 1; isxdigit((unsigned char)h[0]) && isxdigit((unsigned char)h[1]) && m->len < 32; h += 2)
                    m->b[m->len++] = (unsigned char)(hexval(h[0]) * 16 + hexval(h[1]));
                if (m->len)
                    ft.nm++;
            }
        }
    }
    if (ft.t.name[0])
    {
        if (!ft.t.desc[0])
            snprintf(ft.t.desc, sizeof(ft.t.desc), "%s", ft.t.name);
        types[ntypes++] = ft;
    }
}

static void load(void)
{
    ntypes = 0;
    char host[AETHER_PATH_MAX], line[1024];
    FILE *f = NULL;
    if (aeth_resolve("DEVS:DataTypes/filetypes", ARF_EXISTING, host, sizeof(host)) == 0)
        f = fopen(host, "r");
    if (f)
    {
        while (fgets(line, sizeof(line), f))
            parse_line(line);
        fclose(f);
    }
    if (!ntypes)
    {
        const char *p = builtin;
        while (*p)
        {
            const char *nl = strchr(p, '\n');
            size_t l = nl ? (size_t)(nl - p) : strlen(p);
            snprintf(line, sizeof(line), "%.*s", (int)(l < sizeof(line) - 1 ? l : sizeof(line) - 1), p);
            parse_line(line);
            p += l + (nl ? 1 : 0);
        }
    }
}

void aeth_filetype_reload(void)
{
    ntypes = -1;
}

const char *aeth_filetype_group_name(int g)
{
    static const char *n[] = { "inny", "tekst", "dokument", "obraz", "dźwięk", "muzyka", "film", "archiwum",
                               "program", "skrypt", "czcionka", "obraz dysku", "szuflada" };
    return g >= 0 && g <= FTG_DRAWER ? n[g] : "inny";
}

/* text: valid UTF-8 without control characters other than tab, new lines, form feed, escape */
static int is_text(const unsigned char *b, size_t n)
{
    if (!n)
        return 1;
    size_t i = 0;
    while (i < n)
    {
        unsigned char c = b[i];
        if (c < 0x20 && c != '\t' && c != '\n' && c != '\r' && c != 0x0c && c != 0x1b)
            return 0;
        if (c < 0x80) { i++; continue; }
        int extra = c >= 0xF0 && c < 0xF8 ? 3 : c >= 0xE0 ? 2 : c >= 0xC2 ? 1 : -1;
        if (extra < 0)
            return 0;
        /* a character cut at the end of what was read is fine */
        for (int k = 1; k <= extra; k++)
            if (i + (size_t)k < n && (b[i + (size_t)k] & 0xC0) != 0x80)
                return 0;
        i += (size_t)extra + 1;
    }
    return 1;
}

static void set(struct aeth_filetype *out, const struct aeth_filetype *t)
{
    *out = *t;
}

void aeth_filetype(const char *path, struct aeth_filetype *out)
{
    memset(out, 0, sizeof(*out));
    if (ntypes < 0)
        load();
    struct stat st;
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode))
    {
        snprintf(out->name, sizeof(out->name), "drawer");
        snprintf(out->desc, sizeof(out->desc), "Szuflada");
        out->group = FTG_DRAWER;
        return;
    }
    unsigned char head[HEAD];
    size_t n = 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd >= 0)
    {
        ssize_t r = read(fd, head, sizeof(head));
        n = r > 0 ? (size_t)r : 0;
    }
    int text = is_text(head, n);
    /* 1. the contents: magic bytes (an ISO's mark lies beyond the first 4 KB) */
    for (int i = 0; i < ntypes; i++)
        for (int k = 0; k < types[i].nm; k++)
        {
            const struct magic *m = &types[i].m[k];
            unsigned char buf[32];
            const unsigned char *at = NULL;
            if ((size_t)m->off + (size_t)m->len <= n)
                at = head + m->off;
            else if (fd >= 0 && pread(fd, buf, (size_t)m->len, m->off) == m->len)
                at = buf;
            if (at && !memcmp(at, m->b, (size_t)m->len) && (!types[i].textonly || text))
            {
                if (fd >= 0)
                    close(fd);
                set(out, &types[i].t);
                return;
            }
        }
    if (fd >= 0)
        close(fd);
    /* 2. the name */
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    const char *dot = strrchr(base, '.');
    if (dot && dot[1])
    {
        char ext[40];
        snprintf(ext, sizeof(ext), ",%s,", dot + 1);
        for (char *c = ext; *c; c++)
            *c = (char)tolower((unsigned char)*c);
        for (int i = 0; i < ntypes; i++)
            /* a type known by its magic bytes did not match them: the name alone is not enough */
            if (types[i].ext[0] && strstr(types[i].ext, ext) && (!types[i].textonly || text) && !types[i].nm)
            {
                set(out, &types[i].t);
                return;
            }
    }
    /* 3. what the contents look like; the Amiga names of text files (ReadMe, S:Startup-Sequence) */
    if (text)
    {
        snprintf(out->name, sizeof(out->name), "text");
        snprintf(out->desc, sizeof(out->desc), "Tekst");
        out->group = FTG_TEXT;
        snprintf(out->tool, sizeof(out->tool), MV);
        return;
    }
    if (st.st_mode & 0111)
    {
        snprintf(out->name, sizeof(out->name), "program");
        snprintf(out->desc, sizeof(out->desc), "Program");
        out->group = FTG_PROGRAM;
        return;
    }
    snprintf(out->name, sizeof(out->name), "binary");
    snprintf(out->desc, sizeof(out->desc), "Plik binarny");
    out->group = FTG_OTHER;
}

/* the list as text, for DEVS:DataTypes/filetypes in a new system */
const char *aeth_filetype_builtin(void);
const char *aeth_filetype_builtin(void)
{
    return builtin;
}
