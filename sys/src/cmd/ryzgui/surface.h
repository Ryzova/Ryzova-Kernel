/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef RYZ_SURFACE_H
#define RYZ_SURFACE_H
enum { MaxFrame=65536, MaxWidth=1280, MaxHeight=800, MaxWork=8388608 };
typedef struct Surface Surface;
struct Surface {
    unsigned char *rgb;
    int width, height;
    unsigned frames;
};
int render(Surface *, const unsigned char *, unsigned);
#endif
