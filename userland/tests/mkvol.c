/* AetherOS test helper: volumes and assigns as aether-init makes them. SPDX-License-Identifier: LicenseRef-LCL-1.5 */
#include <aether/dos.h>
#include <stdio.h>
int main(int argc, char **argv)
{
    char p[512];
    const char *t = argv[1];
    snprintf(p, sizeof(p), "%s/sys", t);  aeth_volume_add("System", p); aeth_assign("SYS", p, ASSIGN_SET);
    snprintf(p, sizeof(p), "%s/sys/C", t); aeth_assign("C", p, ASSIGN_SET);
    snprintf(p, sizeof(p), "%s/sys/S", t); aeth_assign("S", p, ASSIGN_SET);
    snprintf(p, sizeof(p), "%s/sys/Libs", t); aeth_assign("LIBS", p, ASSIGN_SET);
    snprintf(p, sizeof(p), "%s/sys/Prefs/Env-Archive", t); aeth_assign("ENVARC", p, ASSIGN_SET);
    snprintf(p, sizeof(p), "%s/ram", t);  aeth_volume_add("Ram Disk", p); aeth_assign("RAM", p, ASSIGN_SET);
    snprintf(p, sizeof(p), "%s/ram/T", t); aeth_assign("T", p, ASSIGN_SET);
    snprintf(p, sizeof(p), "%s/ram/Env", t); aeth_assign("ENV", p, ASSIGN_SET);
    snprintf(p, sizeof(p), "%s/work", t); aeth_volume_add("Work", p);
    return 0;
}
