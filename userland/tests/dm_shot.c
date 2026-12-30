/* AetherOS — a screenshot of the display into FILE.ppm (test helper). SPDX-License-Identifier: LicenseRef-LCL-1.5 */
#define _DEFAULT_SOURCE
#include <aether/intuition.h>
#include "../lib/display_proto.h"
#include <stdio.h>
#include <unistd.h>
int aeth_display_test(const struct dmsg *m);
int main(int argc, char **argv)
{
    if (argc < 2 || aeth_intuition_open() < 0)
        return 1;
    struct dmsg m = { .type = DM_SCREENSHOT };
    snprintf(m.text, sizeof(m.text), "%s", argv[1]);
    aeth_display_test(&m);
    usleep(200000);
    return 0;
}
