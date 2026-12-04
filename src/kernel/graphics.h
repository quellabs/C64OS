/*
 * Graphics for programs: what the KERNAL_GFX_* calls do, on top of the
 * video chip's bitmap mode (drivers/video/video.h).
 *
 * Besides the display mode it keeps a pen: the colour that plots and lines
 * are drawn in, like the text colour k_color sets. A running program has
 * its own pen; the mode and pen of whoever started it are put aside and
 * brought back when it ends, so READY. always comes back in text mode.
 */
#ifndef C64OS_GRAPHICS_H
#define C64OS_GRAPHICS_H

#include <stdint.h>
#include "shared/kernal.h"

int64_t graphics_mode(int32_t mode);
void    graphics_info(kernal_gfx_info_t *info);
void    graphics_pen(uint32_t rgb);
void    graphics_plot(int32_t x, int32_t y);
int64_t graphics_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1);
void    graphics_clear(uint32_t rgb);
int64_t graphics_pixel(int32_t x, int32_t y);

void graphics_suspend(void);
void graphics_resume(void);

#endif
