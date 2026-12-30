/*
 * AetherOS libaether — between the bitmap and the outline font code.
 * SPDX-License-Identifier: LicenseRef-LCL-1.5
 */
#ifndef AETHER_FONT_INTERNAL_H
#define AETHER_FONT_INTERNAL_H

struct AFont;
struct ARastPort;

int  font_ft_open(struct AFont *f, const char *path, int pixels);
int  font_ft_open_wh(struct AFont *f, const char *path, int wpixels, int pixels);
void font_ft_close(struct AFont *f);
int  font_ft_length(struct AFont *f, const char *s, int n);
void font_ft_text(struct ARastPort *rp, const char *s, int n);

#endif
