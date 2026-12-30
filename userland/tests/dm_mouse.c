/* AetherOS — move the pointer and set the buttons (test helper): dm_mouse X Y [MASK]
 * (MASK: 1 left, 2 right, 4 middle). SPDX-License-Identifier: LicenseRef-LCL-1.5 */
#include <aether/intuition.h>
#include "../lib/display_proto.h"
#include <stdlib.h>
int aeth_display_test(const struct dmsg *m);
int main(int argc, char **argv)
{
    if (argc < 3 || aeth_intuition_open() < 0)
        return 1;
    struct dmsg m = { .type = DM_INJECT_MOUSE, .a = atoi(argv[1]), .b = atoi(argv[2]), .c = argc > 3 ? atoi(argv[3]) : 0 };
    aeth_display_test(&m);
    return 0;
}
