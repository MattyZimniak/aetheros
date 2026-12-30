/*
 * AetherOS libaether — tests for ReadArgs.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#include <aether/dos.h>

#include <stdio.h>
#include <string.h>

static int fails, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int ra(const char *tmpl, intptr_t *a, int n, const char *line)
{
    static char buf[512];
    static char *argv[32];
    int argc = 0;
    snprintf(buf, sizeof(buf), "cmd %s", line);
    for (char *t = strtok(buf, " "); t && argc < 31; t = strtok(NULL, " "))
        argv[argc++] = t;
    return aeth_readargs(tmpl, a, n, argc, argv);
}

#define S(x) ((const char *)(x))

int main(void)
{
    intptr_t a[8];
    const char *copy = "FROM/M/A,TO/A,ALL/S,QUIET/S,BUF=BUFFER/K/N";

    CHECK(ra(copy, a, 8, "a b c Work:x") == 0, "copy: %s", aeth_fault());
    char **from = (char **)a[0];
    CHECK(from && !strcmp(from[0], "a") && !strcmp(from[2], "c") && !from[3], "FROM list");
    CHECK(!strcmp(S(a[1]), "Work:x"), "TO takes the last one");

    CHECK(ra(copy, a, 8, "TO Work: a ALL buf=20") == 0, "keyword first: %s", aeth_fault());
    CHECK(!strcmp(S(a[1]), "Work:") && a[2] == 1 && *(long *)a[4] == 20 && !strcmp(((char **)a[0])[0], "a"), "TO, ALL, BUF");

    CHECK(ra(copy, a, 8, "a") != 0, "TO missing");
    CHECK(strstr(aeth_fault(), "FROM") != NULL, "message names FROM: %s", aeth_fault());
    CHECK(ra(copy, a, 8, "a b BUFFER") != 0, "keyword without value");
    CHECK(ra(copy, a, 8, "a b BUF=x") != 0, "bad number");

    CHECK(ra("NAME/A,QUIET/S", a, 8, "x y") != 0, "too many");
    CHECK(ra("DIR,OPT/K,ALL/S,DIRS/S,FILES/S", a, 8, "") == 0 && a[0] == 0, "all optional");
    CHECK(ra("DIR,OPT/K,ALL/S,DIRS/S,FILES/S", a, 8, "Work: opt=a files") == 0 && !strcmp(S(a[0]), "Work:") &&
          !strcmp(S(a[1]), "a") && a[4] == 1, "Dir");
    CHECK(ra("STRING/F,NOLINE/S", a, 8, "Ala ma kota") == 0 && !strcmp(S(a[0]), "Ala ma kota"), "/F: %s", S(a[0]));
    CHECK(ra("TIME/N", a, 8, "5") == 0 && *(long *)a[0] == 5, "/N");

    aeth_freeargs();
    printf("%d/%d checks passed\n", checks - fails, checks);
    return fails ? 1 : 0;
}
