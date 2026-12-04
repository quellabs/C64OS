#include "kernel/graphics.h"
#include "drivers/video/video.h"
#include "kernel/console.h"

static uint32_t pen = 0xFFFFFF; /* white, for the first bitmap: 32-bit */

/* The caller's mode, pen and bitmap while a program runs (graphics_suspend). */
static uint32_t       saved_mode;
static uint32_t       saved_pen;
static video_bitmap_t saved_bitmap;

/**
 * The colour FreeBASIC starts drawing and printing in: white, which is
 * palette entry 15 at 8 bits.
 *
 * @return  white in the bitmap's colour form
 */
static uint32_t default_pen(void) {
    return video_bitmap()->depth == 8 ? 15 : 0xFFFFFF;
}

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
 * Makes a new bitmap and starts the pen and the bitmap's text afresh in
 * white on black.
 *
 * @param width   pixels across
 * @param height  pixels down
 * @param depth   bits per pixel: 8, 16 or 32
 * @return        false if there is not enough memory (the old bitmap stays)
 */
static bool new_bitmap(uint32_t width, uint32_t height, uint32_t depth) {
    if (!video_set_bitmap(width, height, depth)) {
        return false;
    }
    pen = default_pen();
    console_reset_bitmap(pen, 0);
    return true;
}

/**
 * KERNAL_GFX_SET: gives the bitmap a new size and depth, like FreeBASIC's
 * SCREENRES. The new bitmap is black, an 8-bit one has the default
 * palette, and the pen and the bitmap's text start white on black. What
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
    return new_bitmap(width, height, depth) ? 0 : KERNAL_ERR_NO_MEMORY;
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
 * KERNAL_GFX_PEN: sets the colour for plots and lines.
 *
 * @param colour  a palette index at 8 bits, otherwise 0x00RRGGBB
 */
void graphics_pen(uint32_t colour) {
    pen = colour;
}

/**
 * KERNAL_GFX_PLOT: sets one pixel to the pen colour. Pixels outside the
 * bitmap are ignored.
 *
 * @param x  column
 * @param y  row
 */
void graphics_plot(int32_t x, int32_t y) {
    /* Negative values become huge ones, which video_plot ignores. */
    video_plot((uint32_t)x, (uint32_t)y, pen);
}

/**
 * KERNAL_GFX_LINE: draws a line in the pen colour, both ends included.
 * The part outside the bitmap is not drawn.
 *
 * @param x0  start column
 * @param y0  start row
 * @param x1  end column
 * @param y1  end row
 * @return    0, or KERNAL_ERR_BAD_ARGUMENT if a coordinate is beyond
 *            +/-VIDEO_COORD_MAX
 */
int64_t graphics_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
    return video_line(x0, y0, x1, y1, pen) ? 0 : KERNAL_ERR_BAD_ARGUMENT;
}

/**
 * KERNAL_GFX_CLEAR: fills the whole bitmap with one colour.
 *
 * @param colour  a palette index at 8 bits, otherwise 0x00RRGGBB
 */
void graphics_clear(uint32_t colour) {
    video_bitmap_clear(colour);
}

/**
 * KERNAL_GFX_PIXEL: the colour of one pixel of the bitmap.
 *
 * @param x  column
 * @param y  row
 * @return   a palette index at 8 bits, otherwise 0x00RRGGBB; or
 *           KERNAL_ERR_BAD_ARGUMENT outside the bitmap
 */
int64_t graphics_pixel(int32_t x, int32_t y) {
    const video_bitmap_t *bm = video_bitmap();

    if (x < 0 || y < 0 || (uint32_t)x >= bm->width || (uint32_t)y >= bm->height) {
        return KERNAL_ERR_BAD_ARGUMENT;
    }
    return video_get_pixel((uint32_t)x, (uint32_t)y);
}

/**
 * Puts the caller's mode, pen and bitmap size aside for a program about to
 * start. The program keeps the screen as it is and starts with a white pen.
 */
void graphics_suspend(void) {
    saved_mode   = video_mode();
    saved_pen    = pen;
    saved_bitmap = *video_bitmap();
    pen          = default_pen();
}

/**
 * Brings back what graphics_suspend put aside, after the program ended
 * (exited or crashed). A bitmap the program resized comes back at the
 * caller's size, cleared.
 */
void graphics_resume(void) {
    const video_bitmap_t *bm = video_bitmap();
    bool changed             = bm->width != saved_bitmap.width || bm->height != saved_bitmap.height
                               || bm->depth != saved_bitmap.depth;
    if (changed && saved_bitmap.width) {
        new_bitmap(saved_bitmap.width, saved_bitmap.height, saved_bitmap.depth);
    }

    pen = saved_pen;
    video_set_mode(saved_mode);
}
