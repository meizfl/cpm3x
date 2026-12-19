/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM3X_FB_H
#define CPM3X_FB_H
#include "cpm3x.h"
typedef struct {
    volatile uint32_t *pixels;
    size_t width,height,pitch,x,y;
} cpm_framebuffer;
/* Pitch is in pixels. Buffer is borrowed, format is 32-bit RGB. */
int cpm_fb_init(cpm_framebuffer *,volatile uint32_t *,size_t width,size_t height,size_t pitch);
int cpm_fb_write(cpm_framebuffer *,const void *,size_t);
#endif
