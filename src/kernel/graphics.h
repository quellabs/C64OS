/*
 * Graphics for programs: what the KERNAL_GFX_* calls do, on top of the
 * video chip's bitmap mode (drivers/video/video.h). The KERNAL only sets
 * the display mode, the bitmap's size, depth and pages, and says how the
 * bitmap is laid out; programs draw into it themselves, at SCREEN_BITMAP_BASE,
 * with src/gfx (docs/kernel-boundary.md).
 *
 * Colours are palette indexes at 8 bits, otherwise 0x00RRGGBB. The mode
 * and bitmap size of whoever starts a program are put aside and brought
 * back when it ends, so READY. always comes back as it was.
 */
#ifndef SIXTYFOUR_GRAPHICS_H
#define SIXTYFOUR_GRAPHICS_H

#include <stdint.h>
#include "drivers/video/video.h"
#include "shared/kernal.h"

/* A task's mode and bitmap of before the program it runs started
 * (graphics_suspend). */
typedef struct {
    uint32_t       mode;
    video_bitmap_t bitmap;
} graphics_t;

void graphics_use(graphics_t *g);

int64_t graphics_mode(int32_t mode);
int64_t graphics_set(uint32_t width, uint32_t height, uint32_t depth, uint32_t pages);
void    graphics_info(kernal_gfx_info_t *info);
int64_t graphics_copy_text(uint32_t from, uint32_t to);
int64_t graphics_sync(void);

void graphics_suspend(void);
void graphics_resume(void);

#endif
