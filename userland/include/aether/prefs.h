/*
 * AetherOS libaether — settings files: ENV:Sys/NAME.prefs (in use) and ENVARC:Sys/NAME.prefs
 * (kept over restarts), as lines "key=value" with ";" comments.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 *
 * Prefs programs: Save writes both, Use only ENV:, Cancel nothing. Programs that use a setting
 * read ENV: (aether-display watches ENV:Sys and applies input settings at once).
 */
#ifndef AETHER_PREFS_H
#define AETHER_PREFS_H

#include <stddef.h>

struct aeth_prefs
{
    int    n;
    char **key, **val;
    char  *comment;            /* the header comment kept when saving */
};

/* ENV: first, ENVARC: if ENV: has none; an empty set if neither */
struct aeth_prefs *aeth_prefs_load(const char *name);
const char *aeth_prefs_get(const struct aeth_prefs *p, const char *key, const char *def);
long        aeth_prefs_int(const struct aeth_prefs *p, const char *key, long def);
void        aeth_prefs_set(struct aeth_prefs *p, const char *key, const char *val);
void        aeth_prefs_setint(struct aeth_prefs *p, const char *key, long val);
/* ENV: always, ENVARC: too when archive; mode 0600 when the file holds secrets. 0 = done */
int         aeth_prefs_save(const struct aeth_prefs *p, const char *name, int archive, int secret);
void        aeth_prefs_free(struct aeth_prefs *p);

/* a whole file in ENV:/ENVARC: (Sys/NAME) at once, for formats of other programs */
int aeth_prefs_write_raw(const char *name, const char *text, int archive, int secret);

#endif
