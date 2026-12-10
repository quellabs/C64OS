/*
 * The mouse pointer: drawn over what the monitor shows, after the refresh.
 * What was under it is kept, and put back before anything else draws there
 * (pointer_touch) or it goes elsewhere. Only the refresh draws on the
 * monitor while there is a pointer (see bitmap_shadow), so nothing can
 * change under it unseen.
 */
#include "drivers/video/video_internal.h"

#define WIDTH     12
#define HEIGHT    19
#define SCALE_MAX 4

/* X is dark, . is light; its point is top left. */
// clang-format off
static const char image[HEIGHT][WIDTH + 1] = {
    "X           ",
    "XX          ",
    "X.X         ",
    "X..X        ",
    "X...X       ",
    "X....X      ",
    "X.....X     ",
    "X......X    ",
    "X.......X   ",
    "X........X  ",
    "X.........X ",
    "X......XXXXX",
    "X...X..X    ",
    "X..XX..X    ",
    "X.X  X..X   ",
    "XX   X..X   ",
    "X     X..X  ",
    "      X..X  ",
    "       XX   ",
};
// clang-format on

/* Where it is drawn now, and what was there, pixel by pixel. */
static bool          drawn;
static gfx_surface_t on;
static uint32_t      at_x, at_y, at_scale;
static uint32_t      under[WIDTH * HEIGHT * SCALE_MAX * SCALE_MAX];

/**
 * Forgets that the pointer is drawn: all the monitor shows is about to be
 * drawn afresh.
 */
void pointer_forget(void) {
    drawn = false;
}

/**
 * Takes the pointer off the monitor.
 */
void pointer_lift(void) {
    if (!drawn) {
        return;
    }
    drawn = false;
    for (uint32_t y = 0; y < HEIGHT * at_scale && at_y + y < on.height; y++) {
        uint8_t *row = on.pixels + (size_t)(at_y + y) * on.pitch;
        for (uint32_t x = 0; x < WIDTH * at_scale && at_x + x < on.width; x++) {
            if (image[y / at_scale][x / at_scale] != ' ') {
                gfx_write_raw(row, at_x + x, on.depth, under[y * WIDTH * at_scale + x]);
            }
        }
    }
}

/**
 * Takes the pointer off the monitor if it is where something is about to be
 * drawn.
 *
 * @param x  the place's left edge, in the monitor's pixels
 * @param y  its top edge
 * @param w  its width
 * @param h  its height
 */
void pointer_touch(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    if (drawn && x < at_x + WIDTH * at_scale && at_x < x + w && y < at_y + HEIGHT * at_scale
        && at_y < y + h) {
        pointer_lift();
    }
}

/**
 * Draws the pointer, unless it is there already.
 *
 * @param s      what the monitor shows
 * @param x      where its point is
 * @param y      the same
 * @param scale  how many times its size it is drawn
 * @param dark   its edge, as a pixel
 * @param light  its inside, as a pixel
 */
void pointer_draw(const gfx_surface_t *s, uint32_t x, uint32_t y, uint32_t scale, uint32_t dark,
                  uint32_t light) {
    scale = scale < 1 ? 1 : scale > SCALE_MAX ? SCALE_MAX : scale;
    if (drawn && x == at_x && y == at_y) {
        return;
    }
    pointer_lift();

    on       = *s;
    at_x     = x;
    at_y     = y;
    at_scale = scale;
    drawn    = true;
    for (uint32_t i = 0; i < HEIGHT * scale && y + i < on.height; i++) {
        uint8_t *row = on.pixels + (size_t)(y + i) * on.pitch;
        for (uint32_t j = 0; j < WIDTH * scale && x + j < on.width; j++) {
            char c = image[i / scale][j / scale];
            if (c != ' ') {
                under[i * WIDTH * scale + j] = gfx_read_raw(row, x + j, on.depth);
                gfx_write_raw(row, x + j, on.depth, c == 'X' ? dark : light);
            }
        }
    }
}
