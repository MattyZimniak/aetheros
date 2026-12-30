/*
 * AetherOS C:Eval — integer arithmetic, as AmigaDOS Eval.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 *   Eval 3 + 4 * 2          -> 11
 *   Eval VALUE1/A,OP,VALUE2/M,TO/K,LFORMAT/K   (operators: + - * / mod & | ^ << >> ~ and parentheses)
 *   Numbers: decimal, 0x / #x hexadecimal, #o / 0 octal, 'c character.
 */
#define _GNU_SOURCE
#include <aether/dos.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char *p;
static int err;

static long expr(void);

static void ws(void) { while (*p == ' ' || *p == '\t') p++; }

static long number(void)
{
    ws();
    if (*p == '(')
    {
        p++;
        long v = expr();
        ws();
        if (*p == ')') p++; else err = 1;
        return v;
    }
    if (*p == '-') { p++; return -number(); }
    if (*p == '~') { p++; return ~number(); }
    if (*p == '\'' && p[1]) { long v = (unsigned char)p[1]; p += 2; return v; }
    char *e;
    long v;
    if (*p == '#' && (p[1] == 'x' || p[1] == 'X')) v = strtol(p + 2, &e, 16);
    else if (*p == '#' && (p[1] == 'o' || p[1] == 'O')) v = strtol(p + 2, &e, 8);
    else v = strtol(p, &e, 0);
    if (e == p) err = 1;
    p = e;
    return v;
}

static long term(void)
{
    long v = number();
    for (;;)
    {
        ws();
        if (*p == '*') { p++; v *= number(); }
        else if (*p == '/') { p++; long d = number(); if (!d) { err = 2; return 0; } v /= d; }
        else if (!strncasecmp(p, "mod", 3)) { p += 3; long d = number(); if (!d) { err = 2; return 0; } v %= d; }
        else return v;
    }
}

static long sum(void)
{
    long v = term();
    for (;;)
    {
        ws();
        if (*p == '+') { p++; v += term(); }
        else if (*p == '-') { p++; v -= term(); }
        else return v;
    }
}

static long expr(void)
{
    long v = sum();
    for (;;)
    {
        ws();
        if (!strncmp(p, "<<", 2)) { p += 2; v <<= sum(); }
        else if (!strncmp(p, ">>", 2)) { p += 2; v >>= sum(); }
        else if (*p == '&') { p++; v &= sum(); }
        else if (*p == '|') { p++; v |= sum(); }
        else if (*p == '^') { p++; v ^= sum(); }
        else return v;
    }
}

int main(int argc, char **argv)
{
    char line[1024] = "";
    const char *to = NULL, *fmt = NULL;
    for (int i = 1; i < argc; i++)
    {
        if (!strcasecmp(argv[i], "TO") && i + 1 < argc) { to = argv[++i]; continue; }
        if (!strcasecmp(argv[i], "LFORMAT") && i + 1 < argc) { fmt = argv[++i]; continue; }
        strncat(line, argv[i], sizeof(line) - strlen(line) - 2);
        strncat(line, " ", sizeof(line) - strlen(line) - 1);
    }
    p = line;
    long v = expr();
    ws();
    if (err || *p)
    {
        fprintf(stderr, err == 2 ? "Eval: dzielenie przez zero\n" : "Eval: błąd w wyrażeniu\n");
        return RETURN_ERROR;
    }
    FILE *f = stdout;
    if (to)
    {
        char host[AETHER_PATH_MAX];
        if (aeth_resolve(to, ARF_PARENT, host, sizeof(host)) < 0 || !(f = fopen(host, "w")))
            return RETURN_ERROR;
    }
    if (fmt)
    {
        /* LFORMAT: %N decimal, %X hex, %O octal, %C character, *N newline */
        for (const char *q = fmt; *q; q++)
        {
            if (*q == '%' && q[1])
            {
                q++;
                switch (*q | 0x20)
                {
                case 'n': fprintf(f, "%ld", v); break;
                case 'x': fprintf(f, "%lX", v); break;
                case 'o': fprintf(f, "%lo", v); break;
                case 'c': fputc((int)v, f); break;
                default: fputc(*q, f);
                }
            }
            else if (*q == '*' && (q[1] == 'N' || q[1] == 'n')) { fputc('\n', f); q++; }
            else fputc(*q, f);
        }
    }
    else
        fprintf(f, "%ld\n", v);
    if (f != stdout)
        fclose(f);
    return 0;
}
