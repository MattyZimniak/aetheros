/*
 * AetherOS libaether — file types (as DataTypes and DefIcons on the Amiga): what a file is, by its
 * contents first (magic bytes), then by its name; each type has a group (its icon), a description
 * and a default tool that Workbench uses on a double click.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 * The types come from DEVS:DataTypes/filetypes (text, one type per line, editable), else from the
 * built-in list. A line:
 *   type=png desc="Obraz PNG" group=image ext=png magic=0:89504e470d0a1a0a tool=SYS:Utilities/MultiView
 * magic: OFFSET:HEX, several separated by "|" (any matches); text=1: only for text files.
 */
#ifndef AETHER_FILETYPE_H
#define AETHER_FILETYPE_H

enum
{
    FTG_OTHER, FTG_TEXT, FTG_DOCUMENT, FTG_IMAGE, FTG_SOUND, FTG_MUSIC, FTG_VIDEO, FTG_ARCHIVE,
    FTG_PROGRAM, FTG_SCRIPT, FTG_FONT, FTG_DISK, FTG_DRAWER,
};

struct aeth_filetype
{
    char name[32];          /* "png", "text", "lha" */
    char desc[64];          /* "Obraz PNG" */
    int  group;             /* FTG_*: the icon */
    char tool[256];         /* the default tool, an Amiga path; "" = none */
};

/* the type of a file (host path); never fails: unknown is "binary" / "text" / "drawer" */
void aeth_filetype(const char *hostpath, struct aeth_filetype *out);
const char *aeth_filetype_group_name(int group);       /* "obraz", "tekst" ... */
/* read the list again (after DEVS:DataTypes/filetypes changed) */
void aeth_filetype_reload(void);

#endif
