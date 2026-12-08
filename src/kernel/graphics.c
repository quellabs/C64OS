#include "kernel/graphics.h"
#include "drivers/video/video.h"
#include "kernel/console.h"

/* The caller's mode and bitmap while a program runs (graphics_suspend). */
static uint32_t       saved_mode;
static video_bitmap_t saved_bitmap;

/**
 * KERNAL_GFX_MODE: shows text or the bitmap.
 *
 * @param mode  SCREEN_MODE_TEXT or SCREEN_MODE_BITMAP
 * @return      0, KERNAL_ERR_BAD_ARGUMENT for another value, or
 *              KERNAL_ERR_NO_MEMORY if there is no bitmap
 */
int64_t graphics_mode(int32_t mode) {
    if (mode != SCREEN_MODE_TEXT && mode != SCREEN_MODE_BITMAP) {
        return KERNAL_ERR_BAD_ARGUMENT;
    }
    return video_set_mode((uint32_t)mode) ? 0 : KERNAL_ERR_NO_MEMORY;
}

/**
 * Makes a new bitmap and starts the bitmap's text afresh in white on black,
 * the colours FreeBASIC starts with (white is palette entry 15 at 8 bits).
 *
 * @param width   pixels across
 * @param height  pixels down
 * @param depth   bits per pixel: 8, 16 or 32
 * @param native  in the graphics card's memory, as a mode of its own, if
 *                the card can show it
 * @return        false if there is not enough memory (the old bitmap stays)
 */
static bool new_bitmap(uint32_t width, uint32_t height, uint32_t depth, bool native) {
    if (!video_set_bitmap(width, height, depth, native)) {
        return false;
    }
    console_reset_bitmap(depth == 8 ? 15 : 0xFFFFFF, 0);
    return true;
}

/**
 * KERNAL_GFX_SET: gives the bitmap a new size and depth, like FreeBASIC's
 * SCREENRES. The new bitmap is black, an 8-bit one has the default
 * palette, and the bitmap's text starts white on black. What
 * the screen shows does not change: k_gfx_mode shows the bitmap.
 *
 * @param width   pixels across, SCREEN_BITMAP_MIN to SCREEN_BITMAP_MAX
 * @param height  pixels down, the same
 * @param depth   bits per pixel: 8, 16 or 32
 * @return        0, KERNAL_ERR_BAD_ARGUMENT, or KERNAL_ERR_NO_MEMORY (the
 *                old bitmap stays)
 */
int64_t graphics_set(uint32_t width, uint32_t height, uint32_t depth) {
    if (!video_bitmap_valid(width, height, depth)) {
        return KERNAL_ERR_BAD_ARGUMENT;
    }
    return new_bitmap(width, height, depth, true) ? 0 : KERNAL_ERR_NO_MEMORY;
}

/**
 * KERNAL_GFX_INFO: describes the screen.
 *
 * @param info  receives the bitmap and text sizes, the depth and the mode
 */
void graphics_info(kernal_gfx_info_t *info) {
    const video_info_t   *vi = video_info();
    const video_bitmap_t *bm = video_bitmap();

    info->width  = bm->width;
    info->height = bm->height;
    info->cols   = vi->cols;
    info->rows   = vi->rows;
    info->mode   = video_mode();
    info->depth  = bm->depth;
    info->pitch  = bm->pitch;
}

/**
 * Puts the caller's mode and bitmap size aside for a program about to
 * start. The program keeps the screen as it is.
 */
void graphics_suspend(void) {
    saved_mode   = video_mode();
    saved_bitmap = *video_bitmap();
}

/**
 * Brings back what graphics_suspend put aside, after the program ended
 * (exited or crashed). A bitmap the program resized comes back at the
 * caller's size, cleared.
 */
void graphics_resume(void) {
    const video_bitmap_t *bm = video_bitmap();
    bool changed = bm->width != saved_bitmap.width || bm->height != saved_bitmap.height
                   || bm->depth != saved_bitmap.depth || bm->native != saved_bitmap.native;
    if (changed && saved_bitmap.width) {
        new_bitmap(saved_bitmap.width, saved_bitmap.height, saved_bitmap.depth,
                   saved_bitmap.native);
    }
    video_set_mode(saved_mode);
}
