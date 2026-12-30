/*
 * AetherOS C:Rename — rename or move files and drawers (within one volume).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   FROM/A/M,TO=AS/A,QUIET/S
 */
#include "cmd.h"

int main(int argc, char **argv)
{
    intptr_t a[3];
    char to[AETHER_PATH_MAX];
    struct stat st;
    int errors = 0;

    cmd_args("Rename", "FROM/A/M,TO=AS/A,QUIET/S", a, 3, argc, argv);
    char **from = ARG_LIST(a[0]);
    if (aeth_resolve(ARG_STR(a[1]), ARF_PARENT, to, sizeof(to)) < 0)
    {
        fprintf(stderr, "Rename: nie mogę znaleźć %s\n", ARG_STR(a[1]));
        return RETURN_ERROR;
    }
    int to_dir = stat(to, &st) == 0 && S_ISDIR(st.st_mode);
    if (from[1] && !to_dir)
    {
        fprintf(stderr, "Rename: %s nie jest szufladą\n", ARG_STR(a[1]));
        return RETURN_ERROR;
    }
    for (int i = 0; from[i]; i++)
    {
        char host[AETHER_PATH_MAX], dest[AETHER_PATH_MAX];
        if (aeth_resolve(from[i], ARF_EXISTING, host, sizeof(host)) < 0)
        {
            fprintf(stderr, "Rename: can't rename %s: object not found\n", from[i]);
            errors++;
            continue;
        }
        /* into a drawer, unless only the case of the name changes */
        if (to_dir && strcasecmp(host, to))
            snprintf(dest, sizeof(dest), "%s/%s", to, strrchr(host, '/') + 1);
        else
            snprintf(dest, sizeof(dest), "%s", to);
        if (rename(host, dest) < 0)
        {
            fprintf(stderr, "Rename: can't rename %s as %s: %s\n", from[i], ARG_STR(a[1]),
                    errno == EXDEV ? "it is on another volume (use Copy and Delete)" : strerror(errno));
            errors++;
            continue;
        }
        if (!a[2] && from[1])
            printf("%s\n", from[i]);
    }
    return errors ? RETURN_ERROR : 0;
}
