/*
 * AetherOS C:Version — the system's version, or a file's "$VER:" string.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *   NAME,VERSION/N,REVISION/N,FILE/S,FULL/S,RES/S
 * Without NAME: AetherOS and the Kickstart (Linux) version. With NAME: a program or library on
 * the command path, LIBS: or a given path; its "$VER: name ver.rev (date)" is printed.
 * With VERSION (and REVISION) the return code is WARN when the found version is older.
 */
#include "cmd.h"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/utsname.h>

static const char ver[] = "$VER: Version 0.1 (29.12.2026)";

static int find_ver(const char *host, char *out, size_t sz)
{
    int fd = open(host, O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) < 0 || st.st_size < 6)
    {
        if (fd >= 0) close(fd);
        return -1;
    }
    const char *m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (m == MAP_FAILED)
        return -1;
    const char *hit = memmem(m, (size_t)st.st_size, "$VER: ", 6);
    int ok = -1;
    if (hit)
    {
        const char *s = hit + 6, *end = m + st.st_size;
        size_t n = 0;
        while (s + n < end && s[n] && s[n] != '\n' && s[n] != '\r' && n < sz - 1)
            n++;
        snprintf(out, sz, "%.*s", (int)n, s);
        ok = 0;
    }
    munmap((void *)m, (size_t)st.st_size);
    return ok;
}

int main(int argc, char **argv)
{
    intptr_t a[6];
    char line[256];
    (void)ver;
    cmd_args("Version", "NAME,VERSION/N,REVISION/N,FILE/S,FULL/S,RES/S", a, 6, argc, argv);

    if (!a[0])
    {
        struct utsname u;
        char host[AETHER_PATH_MAX];
        FILE *f;
        snprintf(line, sizeof(line), "AetherOS");
        if (aeth_resolve("SYS:S/Version", ARF_EXISTING, host, sizeof(host)) == 0 && (f = fopen(host, "r")))
        {
            if (fgets(line, sizeof(line), f))
                line[strcspn(line, "\n")] = 0;
            fclose(f);
        }
        uname(&u);
        printf("%s\nKickstart: Linux %s\n", line, u.release);
        return 0;
    }

    const char *name = ARG_STR(a[0]);
    char host[AETHER_PATH_MAX], apath[AETHER_PATH_MAX + 16];
    int found = aeth_resolve(name, ARF_EXISTING, host, sizeof(host)) == 0;
    if (!found && !strchr(name, ':'))
    {
        const char *dirs[] = { "C:", "LIBS:", "DEVS:", "L:" };
        for (size_t i = 0; i < 4 && !found; i++)
        {
            snprintf(apath, sizeof(apath), "%s%s", dirs[i], name);
            found = aeth_resolve(apath, ARF_EXISTING, host, sizeof(host)) == 0;
        }
    }
    if (!found)
    {
        fprintf(stderr, "Version: could not find version information for '%s'\n", name);
        return RETURN_ERROR;
    }
    if (find_ver(host, line, sizeof(line)) < 0)
    {
        fprintf(stderr, "Version: could not find version information for '%s'\n", name);
        return RETURN_WARN;
    }
    if (a[4])
        printf("%s\n", line);
    else
    {
        /* "name 1.2 (date)" -> "name 1.2" */
        char *paren = strchr(line, '(');
        if (paren)
        {
            while (paren > line && paren[-1] == ' ')
                paren--;
            *paren = 0;
        }
        printf("%s\n", line);
    }
    if (a[1])
    {
        long want_v = ARG_NUM(a[1], 0), want_r = ARG_NUM(a[2], 0), v = 0, r = 0;
        const char *sp = strchr(line, ' ');
        if (sp && sscanf(sp + 1, "%ld.%ld", &v, &r) >= 1 && (v < want_v || (v == want_v && r < want_r)))
            return RETURN_WARN;
    }
    return 0;
}
