/*
 * AetherOS C:Type — show the contents of files.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   FROM/A/M,TO/K,OPT/K,HEX/S,NUMBER/S
 */
#include "cmd.h"

#include <ctype.h>

int main(int argc, char **argv)
{
    intptr_t a[5];
    int errors = 0;
    cmd_args("Type", "FROM/A/M,TO/K,OPT/K,HEX/S,NUMBER/S", a, 5, argc, argv);
    cmd_break_init();
    const char *opt = ARG_STR(a[2]);
    int hex = a[3] || (opt && strchr(opt, 'h'));
    int num = a[4] || (opt && strchr(opt, 'n'));
    FILE *out = stdout;

    if (a[1])
    {
        char host[AETHER_PATH_MAX];
        if (aeth_resolve(ARG_STR(a[1]), ARF_PARENT, host, sizeof(host)) < 0 || !(out = fopen(host, "w")))
        {
            fprintf(stderr, "Type: nie mogę otworzyć %s\n", ARG_STR(a[1]));
            return RETURN_ERROR;
        }
    }
    char **from = ARG_LIST(a[0]);
    for (int i = 0; from[i] && !cmd_break; i++)
    {
        char host[AETHER_PATH_MAX];
        FILE *f;
        if (aeth_resolve(from[i], ARF_EXISTING, host, sizeof(host)) < 0 || !(f = fopen(host, "r")))
        {
            fprintf(stderr, "Type: can't open %s\n", from[i]);
            errors++;
            continue;
        }
        if (hex)
        {
            unsigned char b[16];
            size_t n;
            long off = 0;
            while ((n = fread(b, 1, sizeof(b), f)) > 0 && !cmd_check_break())
            {
                fprintf(out, "%04lX:", off);
                for (size_t k = 0; k < 16; k++)
                {
                    if (k % 4 == 0)
                        fputc(' ', out);
                    if (k < n) fprintf(out, "%02X", b[k]); else fputs("  ", out);
                }
                fputs("   ", out);
                for (size_t k = 0; k < n; k++)
                    fputc(isprint(b[k]) ? b[k] : '.', out);
                fputc('\n', out);
                off += (long)n;
            }
        }
        else
        {
            char line[4096];
            long ln = 1;
            while (fgets(line, sizeof(line), f) && !cmd_check_break())
            {
                if (num)
                    fprintf(out, "%5ld ", ln++);
                fputs(line, out);
            }
        }
        fclose(f);
    }
    if (out != stdout)
        fclose(out);
    return cmd_break ? RETURN_WARN : errors ? RETURN_ERROR : 0;
}
