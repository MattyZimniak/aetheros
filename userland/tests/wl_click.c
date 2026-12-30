/* AetherOS — a click at a screen point (test helper). SPDX-License-Identifier: LicenseRef-LCL-1.5 */
#include <aether/intuition.h>
#include "../lib/display_proto.h"
#include <stdlib.h>
#include <unistd.h>
int aeth_display_test(const struct dmsg *m);
int main(int argc, char **argv)
{
    if (argc < 3 || aeth_intuition_open() < 0)
        return 1;
    int x = atoi(argv[1]), y = atoi(argv[2]);
    for (int b = 0; b < 3; b++)
    {
        struct dmsg m = { .type = DM_INJECT_MOUSE, .a = x, .b = y, .c = b == 1 };
        aeth_display_test(&m);
        usleep(30000);
    }
    return 0;
}
