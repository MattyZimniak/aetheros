/*
 * AetherOS libaether — time: the time zone (SYS:Locale/zoneinfo, chosen in Prefs/Time), setting the
 * clock (and the hardware clock, in UTC), and the time from the internet (SNTP).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#ifndef AETHER_TIMEPREFS_H
#define AETHER_TIMEPREFS_H

#include <time.h>

/* the zone ("Europe/Warsaw") into use: /run/aether/localtime, which /etc/localtime points to */
int  aeth_set_zone(const char *zone);
/* the clock, and the hardware clock (RTC, UTC) */
int  aeth_set_clock(time_t t);
/* the time from an NTP server (NULL: pool.ntp.org); *offset = how far the clock was off, in
 * seconds; the clock is set when set_it. 0 = done */
int  aeth_ntp(const char *server, int set_it, double *offset);

#endif
