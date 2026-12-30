/*
 * AetherOS C:MakeDir — create drawers.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   NAME/M/A,ALL/S      (ALL: also the drawers on the way)
 */
#include "cmd.h"

int main(int argc, char **argv)
{
    intptr_t a[2];
    int errors = 0;
    cmd_args("MakeDir", "NAME/M/A,ALL/S", a, 2, argc, argv);
    char **names = ARG_LIST(a[0]);

    for (int i = 0; names[i]; i++)
    {
        char host[AETHER_PATH_MAX];
        if (a[1])
        {
            /* create each missing level in turn */
            char part[AETHER_PATH_MAX];
            const char *n = names[i];
            for (size_t k = 0; ; k++)
            {
                if (n[k] == '/' || n[k] == 0)
                {
                    snprintf(part, sizeof(part), "%.*s", (int)k, n);
                    if (k && part[k - 1] != ':' && aeth_resolve(part, ARF_EXISTING, host, sizeof(host)) < 0)
                    {
                        if (aeth_resolve(part, ARF_PARENT, host, sizeof(host)) < 0 || mkdir(host, 0755) < 0)
                        {
                            fprintf(stderr, "MakeDir: nie mogę utworzyć %s\n", part);
                            errors++;
                            break;
                        }
                    }
                }
                if (!n[k])
                    break;
            }
            continue;
        }
        if (aeth_resolve(names[i], ARF_PARENT, host, sizeof(host)) < 0)
        {
            fprintf(stderr, "MakeDir: can't create %s: object not found\n", names[i]);
            errors++;
            continue;
        }
        if (mkdir(host, 0755) < 0)
        {
            fprintf(stderr, "MakeDir: can't create %s: %s\n", names[i],
                    errno == EEXIST ? "object already exists" : strerror(errno));
            errors++;
        }
    }
    return errors ? RETURN_ERROR : 0;
}
