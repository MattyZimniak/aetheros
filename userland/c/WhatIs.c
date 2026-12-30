/*
 * AetherOS C:WhatIs — the type of a file, as Workbench sees it (DEVS:DataTypes/filetypes).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 *   WhatIs FILE/A/M [VERBOSE/S]      VERBOSE: the type's name, group and default tool too
 */
#define _GNU_SOURCE
#include "cmd.h"
#include <aether/filetype.h>

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    /* DUMP: the built-in list, as DEVS:DataTypes/filetypes of a new system */
    if (argc == 2 && !strcmp(argv[1], "DUMP"))
    {
        extern const char *aeth_filetype_builtin(void);
        fputs(aeth_filetype_builtin(), stdout);
        return RETURN_OK;
    }
    intptr_t a[2] = { 0 };
    if (cmd_args("WhatIs", "FILE/A/M,VERBOSE/S", a, 2, argc, argv) < 0)
        return RETURN_FAIL;
    char **files = (char **)a[0];
    int rc = RETURN_OK;
    for (int i = 0; files && files[i]; i++)
    {
        char host[AETHER_PATH_MAX];
        if (aeth_resolve(files[i], ARF_EXISTING, host, sizeof(host)) < 0)
        {
            fprintf(stderr, "WhatIs: nie mogę znaleźć %s\n", files[i]);
            rc = RETURN_WARN;
            continue;
        }
        struct aeth_filetype t;
        aeth_filetype(host, &t);
        if (files[1] || a[1])
        {
            cmd_pad(files[i], 28);
            putchar(' ');
        }
        if (a[1])
            printf("%s (%s, %s)%s%s\n", t.desc, t.name, aeth_filetype_group_name(t.group), t.tool[0] ? " → " : "", t.tool);
        else
            printf("%s\n", t.desc);
    }
    return rc;
}
