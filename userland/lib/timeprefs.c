/*
 * AetherOS libaether — time (see include/aether/timeprefs.h).
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#define _GNU_SOURCE
#include <aether/timeprefs.h>
#include <aether/dos.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <linux/rtc.h>
#include <netdb.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

int aeth_set_zone(const char *zone)
{
    char host[AETHER_PATH_MAX], apath[300], link[AETHER_PATH_MAX + 32];
    /* only names of the zone list: no "..", no absolute paths */
    if (!zone || !*zone || strstr(zone, "..") || zone[0] == '/')
        return -1;
    snprintf(apath, sizeof(apath), "LOCALE:zoneinfo/%s", zone);
    if (aeth_resolve(apath, ARF_EXISTING, host, sizeof(host)) < 0)
        return -1;
    snprintf(link, sizeof(link), "%s/localtime.new", aeth_rundir());
    unlink(link);
    if (symlink(host, link) < 0)
        return -1;
    char final[AETHER_PATH_MAX];
    snprintf(final, sizeof(final), "%s/localtime", aeth_rundir());
    if (rename(link, final) < 0)
        return -1;
    tzset();
    return 0;
}

static void rtc_write(time_t t)
{
    /* the hardware clock keeps UTC */
    int fd = open("/dev/rtc0", O_WRONLY | O_CLOEXEC);
    if (fd >= 0)
    {
        struct tm tm;
        gmtime_r(&t, &tm);
        struct rtc_time rt = { tm.tm_sec, tm.tm_min, tm.tm_hour, tm.tm_mday, tm.tm_mon, tm.tm_year, 0, 0, 0 };
        ioctl(fd, RTC_SET_TIME, &rt);
        close(fd);
    }
}

int aeth_set_clock(time_t t)
{
    struct timespec ts = { t, 0 };
    if (clock_settime(CLOCK_REALTIME, &ts) < 0)
        return -1;
    rtc_write(t);
    return 0;
}

/* SNTP (RFC 4330): one request, the server's transmit time and the round trip */
int aeth_ntp(const char *server, int set_it, double *offset)
{
    struct addrinfo hints = { .ai_family = AF_UNSPEC, .ai_socktype = SOCK_DGRAM }, *res = NULL;
    if (getaddrinfo(server ? server : "pool.ntp.org", "123", &hints, &res) != 0 || !res)
        return -1;
    int rc = -1;
    for (struct addrinfo *a = res; a && rc < 0; a = a->ai_next)
    {
        int fd = socket(a->ai_family, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        if (fd < 0)
            continue;
        unsigned char pkt[48] = { 0x23 };          /* LI 0, version 4, mode 3 (client) */
        struct timeval t0, t3;
        gettimeofday(&t0, NULL);
        if (sendto(fd, pkt, sizeof(pkt), 0, a->ai_addr, a->ai_addrlen) == sizeof(pkt))
        {
            struct pollfd pf = { fd, POLLIN, 0 };
            if (poll(&pf, 1, 3000) > 0 && recv(fd, pkt, sizeof(pkt), 0) == sizeof(pkt) && (pkt[1] != 0))
            {
                gettimeofday(&t3, NULL);
                uint32_t sec = (uint32_t)pkt[40] << 24 | (uint32_t)pkt[41] << 16 | (uint32_t)pkt[42] << 8 | pkt[43];
                uint32_t frac = (uint32_t)pkt[44] << 24 | (uint32_t)pkt[45] << 16 | (uint32_t)pkt[46] << 8 | pkt[47];
                double server_t = (double)sec - 2208988800.0 + frac / 4294967296.0;
                double local_t0 = t0.tv_sec + t0.tv_usec / 1e6, local_t3 = t3.tv_sec + t3.tv_usec / 1e6;
                /* the server's time half a round trip ago */
                double now = server_t + (local_t3 - local_t0) / 2;
                if (offset)
                    *offset = now - local_t3;
                rc = 0;
                if (set_it)
                {
                    struct timeval tv = { (time_t)now, (suseconds_t)((now - (time_t)now) * 1e6) };
                    if (settimeofday(&tv, NULL) == 0)
                        rtc_write(tv.tv_sec);
                    else
                        rc = -1;
                }
            }
        }
        close(fd);
    }
    freeaddrinfo(res);
    return rc;
}
