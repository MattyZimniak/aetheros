/* AetherOS libaether — tests for AmigaDOS patterns. SPDX-License-Identifier: LicenseRef-LCL-1.5 */
#include <aether/dos.h>
#include <stdio.h>
static int fails, checks;
#define T(p, s, want) do { checks++; if (aeth_match(p, s) != (want)) { fails++; printf("FAIL %s vs %s: want %d\n", p, s, want); } } while (0)
int main(void)
{
    T("#?", "anything", 1); T("#?", "", 1);
    T("#?.info", "Disk.info", 1); T("#?.info", "Disk.inf", 0); T("#?.INFO", "disk.info", 1);
    T("?", "a", 1); T("?", "ab", 0); T("a?c", "abc", 1);
    T("(a|b)#?", "beta", 1); T("(a|b)#?", "gamma", 0);
    T("~(#?.info)", "Disk.info", 0); T("~(#?.info)", "Readme", 1);
    T("[a-c]x", "bx", 1); T("[a-c]x", "dx", 0);
    T("#a", "aaa", 1); T("#a", "", 1); T("#ab", "aaab", 1); T("#ab", "aabx", 0);
    T("*.c", "main.c", 1); T("x'?", "x?", 1); T("x'?", "xa", 0);
    T("Lista.txt", "lista.TXT", 1); T("#?(.c|.h)", "dos.h", 1); T("#?(.c|.h)", "dos.o", 0);
    printf("%d/%d checks passed\n", checks - fails, checks);
    return fails ? 1 : 0;
}
