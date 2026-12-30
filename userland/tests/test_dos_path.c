/*
 * AetherOS libaether — tests for AmigaDOS paths.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/dos.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails, checks;
static char base[256];

#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void mk(const char *rel, int dir)
{
    char p[512];
    snprintf(p, sizeof(p), "%s/%s", base, rel);
    if (dir)
        mkdir(p, 0755);
    else
    {
        FILE *f = fopen(p, "w");
        if (f)
            fclose(f);
    }
}

static void expect(const char *apath, int flags, const char *rel)
{
    char out[AETHER_PATH_MAX], want[512];
    int r = aeth_resolve(apath, flags, out, sizeof(out));
    if (!rel)
    {
        CHECK(r < 0, "%s: expected failure, got %s", apath, r == 0 ? out : "?");
        return;
    }
    snprintf(want, sizeof(want), "%s/%s", base, rel);
    CHECK(r == 0 && !strcmp(out, want), "%s: want %s, got %s (%s)", apath, want, r == 0 ? out : "-", r == 0 ? "ok" : strerror(errno));
}

static int count_cb(char kind, const char *name, const char *host, void *user)
{
    (void)name; (void)host;
    int *c = user;
    c[kind == 'V' ? 0 : 1]++;
    return 0;
}

int main(void)
{
    char run[300], out[AETHER_PATH_MAX];

    snprintf(base, sizeof(base), "/tmp/aeth-test-%d", (int)getpid());
    mkdir(base, 0755);
    snprintf(run, sizeof(run), "%s/run", base);
    setenv("AETHER_RUN", run, 1);

    /* SYS: and Work: volumes, a few directories */
    mk("sys", 1); mk("sys/C", 1); mk("sys/C/Dir", 0); mk("sys/Libs", 1); mk("sys/Prefs", 1);
    mk("sys/Prefs/Env-Archive", 1); mk("sys/S", 1); mk("sys/S/Startup-Sequence", 0);
    mk("work", 1); mk("work/Projekty", 1); mk("work/Projekty/Lista.txt", 0);
    mk("extra", 1); mk("extra/xyz.library", 0);
    {
        char p[512];
        snprintf(p, sizeof(p), "%s/sys", base);  CHECK(aeth_volume_add("System", p) == 0, "volume System");
        snprintf(p, sizeof(p), "%s/work", base); CHECK(aeth_volume_add("Work", p) == 0, "volume Work");
        snprintf(p, sizeof(p), "%s/sys", base);  CHECK(aeth_assign("SYS", p, ASSIGN_SET) == 0, "assign SYS");
        snprintf(p, sizeof(p), "%s/sys/C", base); CHECK(aeth_assign("C", p, ASSIGN_SET) == 0, "assign C");
        snprintf(p, sizeof(p), "%s/sys/Libs", base); CHECK(aeth_assign("LIBS", p, ASSIGN_SET) == 0, "assign LIBS");
        snprintf(p, sizeof(p), "%s/extra", base); CHECK(aeth_assign("LIBS", p, ASSIGN_ADD) == 0, "assign LIBS ADD");
        snprintf(p, sizeof(p), "%s/sys/Prefs/Env-Archive", base); CHECK(aeth_assign("ENVARC", p, ASSIGN_SET) == 0, "assign ENVARC");
    }

    /* volumes and assigns, any case */
    expect("Work:Projekty/Lista.txt", ARF_EXISTING, "work/Projekty/Lista.txt");
    expect("work:projekty/lista.TXT", ARF_EXISTING, "work/Projekty/Lista.txt");
    expect("SYS:C/Dir", ARF_EXISTING, "sys/C/Dir");
    expect("c:dir", ARF_EXISTING, "sys/C/Dir");
    expect("System:S/Startup-Sequence", ARF_EXISTING, "sys/S/Startup-Sequence");
    expect("Work:", ARF_EXISTING, "work");
    expect("Nowhere:x", 0, NULL);
    expect("Work:Brak", ARF_EXISTING, NULL);
    expect("Work:Nowy.txt", 0, "work/Nowy.txt");                 /* new file keeps its case */
    expect("Work:Brak/Nowy.txt", 0, NULL);                       /* its directory must exist */

    /* multi-assign: LIBS: is searched in order */
    expect("LIBS:xyz.library", ARF_EXISTING, "extra/xyz.library");
    expect("LIBS:new.library", ARF_PARENT, "sys/Libs/new.library");

    /* '/' = parent: never above a volume root, but an assign may reach its parent */
    expect("Work:Projekty/", ARF_EXISTING, "work/Projekty");
    expect("Work:Projekty//Projekty/Lista.txt", ARF_EXISTING, "work/Projekty/Lista.txt");
    expect("Work:/", 0, NULL);
    expect("C:/S/Startup-Sequence", ARF_EXISTING, "sys/S/Startup-Sequence");
    expect("Work:Projekty/../x", 0, NULL);

    /* relative paths and ':' = root of the current volume */
    {
        char p[512];
        snprintf(p, sizeof(p), "%s/work/Projekty", base);
        CHECK(chdir(p) == 0, "chdir");
        expect("Lista.txt", ARF_EXISTING, "work/Projekty/Lista.txt");
        expect("/Projekty", ARF_EXISTING, "work/Projekty");
        expect(":Projekty/Lista.txt", ARF_EXISTING, "work/Projekty/Lista.txt");
    }

    /* back to Amiga form */
    {
        char p[512];
        snprintf(p, sizeof(p), "%s/work/Projekty/Lista.txt", base);
        CHECK(aeth_to_amiga(p, out, sizeof(out)) == 0 && !strcmp(out, "Work:Projekty/Lista.txt"), "to_amiga: %s", out);
        snprintf(p, sizeof(p), "%s/sys", base);
        CHECK(aeth_to_amiga(p, out, sizeof(out)) == 0 && !strcmp(out, "System:"), "to_amiga root: %s", out);
    }

    /* listing, removal */
    {
        int c[2] = { 0, 0 };
        aeth_devices(count_cb, c);
        CHECK(c[0] == 2 && c[1] == 5, "devices: %d volumes, %d assign dirs", c[0], c[1]);
        CHECK(aeth_assign("libs", NULL, ASSIGN_REMOVE) == 0, "assign remove");
        expect("LIBS:xyz.library", ARF_EXISTING, NULL);
        CHECK(aeth_assign("bad:name", "/x", ASSIGN_SET) < 0 && errno == EINVAL, "bad name");
    }

    printf("%d/%d checks passed\n", checks - fails, checks);
    {
        char cmd[400];
        snprintf(cmd, sizeof(cmd), "rm -r -- '%s'", base);
        if (chdir("/") == 0 && system(cmd) != 0)
            fprintf(stderr, "cleanup failed\n");
    }
    return fails ? 1 : 0;
}
