#include "kernel/graphics.h"
#include "drivers/video/video.h"

#define PEN_DEFAULT 0xFFFFFF /* white */

static uint32_t pen = PEN_DEFAULT;

/* The caller's mode and pen while a program runs (graphics_suspend). */
static video_mode_t saved_mode;
static uint32_t     saved_pen;

/**
 * KERNAL_GFX_MODE: shows text or the bitmap.
 *
 * @param mode  KERNAL_MODE_TEXT or KERNAL_MODE_BITMAP
 * @return      0, KERNAL_ERR_BAD_ARGUMENT for another value, or
 *              KERNAL_ERR_NO_MEMORY if there is no bitmap RAM
 */
int64_t graphics_mode(int32_t mode) {
    if (mode != KERNAL_MODE_TEXT && mode != KERNAL_MODE_BITMAP) {
        return KERNAL_ERR_BAD_ARGUMENT;
    }

    video_mode_t video = mode == KERNAL_MODE_BITMAP ? VIDEO_MODE_BITMAP : VIDEO_MODE_TEXT;
    return video_set_mode(video) ? 0 : KERNAL_ERR_NO_MEMORY;
}

/**
 * KERNAL_GFX_INFO: describes the screen.
 *
 * @param info  receives the bitmap and text sizes and the mode
 */
void graphics_info(kernal_gfx_info_t *info) {
    const video_info_t *vi = video_info();

    info->width  = vi->bitmap_width;
    info->height = vi->bitmap_height;
    info->cols   = vi->cols;
    info->rows   = vi->rows;
    info->mode   = video_mode() == VIDEO_MODE_BITMAP ? KERNAL_MODE_BITMAP : KERNAL_MODE_TEXT;
}

/**
 * KERNAL_GFX_PEN: sets the colour for plots and lines.
 *
 * @param rgb  colour as 0x00RRGGBB; the top byte is ignored
 */
void graphics_pen(uint32_t rgb) {
    pen = rgb & 0xFFFFFF;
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
 * @param rgb  colour as 0x00RRGGBB
 */
void graphics_clear(uint32_t rgb) {
    video_bitmap_clear(rgb);
}

/**
 * KERNAL_GFX_PIXEL: the colour of one pixel of the bitmap.
 *
 * @param x  column
 * @param y  row
 * @return   colour as 0x00RRGGBB, or KERNAL_ERR_BAD_ARGUMENT outside the bitmap
 */
int64_t graphics_pixel(int32_t x, int32_t y) {
    const video_info_t *vi = video_info();

    if (x < 0 || y < 0 || (uint32_t)x >= vi->bitmap_width || (uint32_t)y >= vi->bitmap_height) {
        return KERNAL_ERR_BAD_ARGUMENT;
    }
    return video_get_pixel((uint32_t)x, (uint32_t)y);
}

/**
 * Puts the caller's mode and pen aside for a program about to start. The
 * program keeps the screen as it is and starts with a white pen.
 */
void graphics_suspend(void) {
    saved_mode = video_mode();
    saved_pen  = pen;
    pen        = PEN_DEFAULT;
}

/**
 * Brings back the mode and pen graphics_suspend put aside, after the
 * program ended (exited or crashed).
 */
void graphics_resume(void) {
    pen = saved_pen;
    if (video_mode() != saved_mode) {
        video_set_mode(saved_mode);
    }
}
