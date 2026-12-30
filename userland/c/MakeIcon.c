/*
 * AetherOS C:MakeIcon — makes an Amiga icon (NAME.info, GlowIcons) from PNG pictures.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 *   MakeIcon NORMAL/A,SELECTED,TO/K/A,TYPE/K,TOOL=DEFAULTTOOL/K,TT=TOOLTYPES/K/M
 *
 *   TYPE      DISK, DRAWER, TOOL, PROJECT (default), GARBAGE
 *   SELECTED  the selected image; without it, one is made (darker, with a glow)
 */
#include <aether/amigaicon.h>
#include <aether/dos.h>
#include <aether/iconimage.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* an Amiga path, or a host one (from "/") when building the system */
static int path_of(const char *p, int flags, char *host, size_t len)
{
    if (p[0] == '/')
    {
        snprintf(host, len, "%s", p);
        return 0;
    }
    return aeth_resolve(p, flags, host, len) < 0 ? -1 : 0;
}

static uint32_t *load(const char *apath, int *w, int *h)
{
    char host[AETHER_PATH_MAX];
    if (path_of(apath, ARF_EXISTING, host, sizeof(host)) < 0)
        return NULL;
    FILE *f = fopen(host, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    unsigned char *d = n > 0 && n < (16L << 20) ? malloc((size_t)n) : NULL;
    uint32_t *img = NULL;
    if (d && fread(d, 1, (size_t)n, f) == (size_t)n)
        img = aeth_png_decode(d, (size_t)n, w, h);
    free(d);
    fclose(f);
    return img;
}

int main(int argc, char **argv)
{
    const char *normal = NULL, *selected = NULL, *to = NULL, *type = "PROJECT", *tool = NULL;
    char *tts[64];
    int ntt = 0;
    for (int i = 1; i < argc; i++)
    {
        if (!strcasecmp(argv[i], "TO") && i + 1 < argc) to = argv[++i];
        else if (!strcasecmp(argv[i], "TYPE") && i + 1 < argc) type = argv[++i];
        else if ((!strcasecmp(argv[i], "TOOL") || !strcasecmp(argv[i], "DEFAULTTOOL")) && i + 1 < argc) tool = argv[++i];
        else if ((!strcasecmp(argv[i], "TT") || !strcasecmp(argv[i], "TOOLTYPES")) && i + 1 < argc)
            while (i + 1 < argc && ntt < 63) tts[ntt++] = argv[++i];
        else if (!normal) normal = argv[i];
        else if (!selected) selected = argv[i];
    }
    if (!normal || !to)
    {
        fprintf(stderr, "Użycie: MakeIcon NORMALNY.png [ZAZNACZONY.png] TO NAZWA.info [TYPE DRAWER|DISK|TOOL|PROJECT|GARBAGE] [TOOL narzędzie] [TT typy...]\n");
        return RETURN_ERROR;
    }
    struct aeth_diskobject d;
    memset(&d, 0, sizeof(d));
    d.x = d.y = NO_ICON_POSITION;
    d.type = !strcasecmp(type, "DISK") ? WBDISK : !strcasecmp(type, "DRAWER") ? WBDRAWER :
             !strcasecmp(type, "TOOL") ? WBTOOL : !strcasecmp(type, "GARBAGE") ? WBGARBAGE : WBPROJECT;
    int w, h, w2, h2;
    uint32_t *a = load(normal, &w, &h), *b = selected ? load(selected, &w2, &h2) : NULL;
    if (!a || (selected && (!b || w2 != w || h2 != h)))
    {
        fprintf(stderr, "MakeIcon: nie mogę odczytać %s\n", !a ? normal : selected);
        return RETURN_FAIL;
    }
    uint32_t *sel = b ? b : aeth_icon_make_selected(a, w, h);
    d.glow[0].w = d.glow[1].w = w;
    d.glow[0].h = d.glow[1].h = h;
    d.glow[0].argb = aeth_icon_to_glow(a, w, h, 0x121010);
    d.glow[1].argb = aeth_icon_to_glow(sel, w, h, 0x121010);
    d.default_tool = (char *)tool;
    tts[ntt] = NULL;
    d.tooltypes = ntt ? tts : NULL;
    char host[AETHER_PATH_MAX];
    int rc = path_of(to, ARF_PARENT, host, sizeof(host)) < 0 ? -1 : aeth_diskobject_write(host, &d);
    if (rc)
        fprintf(stderr, "MakeIcon: nie mogę zapisać %s\n", to);
    free(a);
    free(b ? b : sel);
    free(d.glow[0].argb);
    free(d.glow[1].argb);
    return rc ? RETURN_FAIL : RETURN_OK;
}
