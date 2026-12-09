#include "kernel/graphics.h"
#include "drivers/video/video.h"
#include "arch/x86_64/cpu.h"
#include "drivers/timer.h"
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
 * @param pages   how many pages
 * @param native  in the graphics card's memory, as a mode of its own, if
 *                the card can show it
 * @return        false if there is not enough memory (the old bitmap stays)
 */
static bool new_bitmap(uint32_t width, uint32_t height, uint32_t depth, uint32_t pages,
                       bool native) {
    if (!video_set_bitmap(width, height, depth, pages, native)) {
        return false;
    }
    console_reset_bitmap(depth == 8 ? 15 : 0xFFFFFF, 0);
    return true;
}

/**
 * KERNAL_GFX_SET: gives the bitmap a new size, depth and number of pages,
 * like FreeBASIC's SCREENRES. The new pages are black, an 8-bit bitmap has
 * the default palette, page 0 is both the work and the visible page, and
 * the bitmap's text starts white on black. What the screen shows does not
 * change: k_gfx_mode shows the bitmap.
 *
 * @param width   pixels across, SCREEN_BITMAP_MIN to SCREEN_BITMAP_MAX
 * @param height  pixels down, the same
 * @param depth   bits per pixel: 8, 16 or 32
 * @param pages   1 to SCREEN_PAGES_MAX, all within SCREEN_BITMAP_ROOM
 * @return        0, KERNAL_ERR_BAD_ARGUMENT, or KERNAL_ERR_NO_MEMORY (the
 *                old bitmap stays)
 */
int64_t graphics_set(uint32_t width, uint32_t height, uint32_t depth, uint32_t pages) {
    if (!video_bitmap_valid(width, height, depth, pages)) {
        return KERNAL_ERR_BAD_ARGUMENT;
    }
    return new_bitmap(width, height, depth, pages, true) ? 0 : KERNAL_ERR_NO_MEMORY;
}

/**
 * KERNAL_GFX_COPY: copies a rectangle of one page of the bitmap onto the
 * same place of another, and all of the text drawn into it, as
 * FreeBASIC's SCREENCOPY.
 *
 * @param from  the page copied
 * @param to    the page copied onto
 * @param at    the rectangle's top left corner: x | y << 32
 * @param size  its size, width | height << 32; 0 for the whole page
 * @return      0, or KERNAL_ERR_BAD_ARGUMENT if either is not a page or
 *              the rectangle is not on it
 */
int64_t graphics_copy(uint32_t from, uint32_t to, uint64_t at, uint64_t size) {
    bool done = video_copy_page(from, to, (uint32_t)at, (uint32_t)(at >> 32), (uint32_t)size,
                                (uint32_t)(size >> 32));
    return done ? 0 : KERNAL_ERR_BAD_ARGUMENT;
}

/**
 * KERNAL_GFX_SYNC: waits for the next frame: the screen has been brought
 * up to date with screen memory (a visible page set before is shown) and
 * a new frame's time begins, as FreeBASIC's SCREENSYNC.
 *
 * @return  0
 */
int64_t graphics_sync(void) {
    uint64_t now = timer_ticks();
    while (timer_ticks() == now) {
        cpu_halt(); /* the tick's refresh runs before the halt ends */
    }
    return 0;
}

/**
 * KERNAL_GFX_INFO: describes the screen.
 *
 * @param info  receives the bitmap and text sizes, the depth and the mode
 */
void graphics_info(kernal_gfx_info_t *info) {
    const video_info_t   *vi = video_info();
    const video_bitmap_t *bm = video_bitmap();

    info->width     = bm->width;
    info->height    = bm->height;
    info->cols      = vi->cols;
    info->rows      = vi->rows;
    info->mode      = video_mode();
    info->depth     = bm->depth;
    info->pitch     = bm->pitch;
    info->pages     = bm->pages;
    info->page_size = bm->page_size;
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
    bool changed             = bm->width != saved_bitmap.width || bm->height != saved_bitmap.height
                               || bm->depth != saved_bitmap.depth || bm->pages != saved_bitmap.pages
                               || bm->native != saved_bitmap.native;
    if (changed && saved_bitmap.width) {
        new_bitmap(saved_bitmap.width, saved_bitmap.height, saved_bitmap.depth, saved_bitmap.pages,
                   saved_bitmap.native);
    }
    video_set_mode(saved_mode);
}
