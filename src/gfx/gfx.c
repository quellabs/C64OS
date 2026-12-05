#include <stddef.h>
#include "gfx/gfx.h"

/**
 * Turns a colour as programs give it into a pixel value for a depth. A
 * 32-bit pixel keeps the colour's top byte, FreeBASIC's alpha
 * (&HFF000000 from RGB), which the screen does not show.
 *
 * @param depth   bits per pixel: 8, 16 or 32
 * @param colour  a palette index at 8 bits, otherwise 0xAARRGGBB
 * @return        the value to store in a pixel
 */
uint32_t gfx_encode(uint32_t depth, uint32_t colour) {
    if (depth == 8) {
        return colour & 0xFF;
    }
    if (depth == 16) {
        return ((colour >> 8) & 0xF800) | ((colour >> 5) & 0x07E0) | ((colour >> 3) & 0x001F);
    }
    return colour;
}

/**
 * Turns a stored pixel value back into a colour as programs use it. A
 * 16-bit pixel's low colour bits are filled from its high ones, so white
 * stays white.
 *
 * @param depth  bits per pixel: 8, 16 or 32
 * @param value  the pixel, as stored
 * @return       a palette index at 8 bits, 0xAARRGGBB at 32, otherwise
 *               0x00RRGGBB
 */
uint32_t gfx_decode(uint32_t depth, uint32_t value) {
    if (depth != 16) {
        return value;
    }

    /* RGB565: red in the top 5 bits, green 6, blue the low 5. */
    uint32_t r = (value >> 11) & 0x1F, g = (value >> 5) & 0x3F, b = value & 0x1F;
    r = (r << 3) | (r >> 2);
    g = (g << 2) | (g >> 4);
    b = (b << 3) | (b >> 2);
    return (r << 16) | (g << 8) | b;
}

/**
 * Reads one pixel from a row of bitmap memory.
 *
 * @param row    the row's first byte
 * @param x      the column
 * @param depth  bits per pixel: 8, 16 or 32
 * @return       the pixel, as stored
 */
uint32_t gfx_read_raw(const uint8_t *row, uint32_t x, uint32_t depth) {
    if (depth == 8) {
        return row[x];
    }
    if (depth == 16) {
        return ((const uint16_t *)row)[x];
    }
    return ((const uint32_t *)row)[x];
}

/**
 * Writes one pixel into a row of bitmap memory.
 *
 * @param row    the row's first byte
 * @param x      the column
 * @param depth  bits per pixel: 8, 16 or 32
 * @param value  the pixel, as gfx_encode made it
 */
void gfx_write_raw(uint8_t *row, uint32_t x, uint32_t depth, uint32_t value) {
    if (depth == 8) {
        row[x] = (uint8_t)value;
    } else if (depth == 16) {
        ((uint16_t *)row)[x] = (uint16_t)value;
    } else {
        ((uint32_t *)row)[x] = value;
    }
}

/**
 * Whether two points lie within +/-GFX_COORD_MAX.
 *
 * @param x0  first column
 * @param y0  first row
 * @param x1  second column
 * @param y1  second row
 * @return    true if all four coordinates do
 */
bool gfx_coords_valid(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
    const int32_t m = GFX_COORD_MAX;
    return x0 >= -m && x0 <= m && y0 >= -m && y0 <= m && x1 >= -m && x1 <= m && y1 >= -m && y1 <= m;
}

/**
 * Whether a point lies on the surface.
 *
 * @param s  the surface
 * @param x  column
 * @param y  row
 * @return   true if it does, and the surface has pixels
 */
static bool on_surface(const gfx_surface_t *s, int32_t x, int32_t y) {
    return s->pixels && x >= 0 && y >= 0 && (uint32_t)x < s->width && (uint32_t)y < s->height;
}

/**
 * Sets one pixel. A pixel off the surface is ignored.
 *
 * @param s       the surface
 * @param x       column
 * @param y       row
 * @param colour  a palette index at 8 bits, otherwise 0x00RRGGBB
 */
void gfx_plot(const gfx_surface_t *s, int32_t x, int32_t y, uint32_t colour) {
    if (on_surface(s, x, y)) {
        gfx_write_raw(s->pixels + (size_t)y * s->pitch, (uint32_t)x, s->depth,
                      gfx_encode(s->depth, colour));
    }
}

/**
 * The colour of one pixel.
 *
 * @param s  the surface
 * @param x  column
 * @param y  row
 * @return   a palette index at 8 bits, otherwise 0x00RRGGBB; -1 off the
 *           surface
 */
int64_t gfx_point(const gfx_surface_t *s, int32_t x, int32_t y) {
    if (!on_surface(s, x, y)) {
        return -1;
    }
    uint32_t v = gfx_read_raw(s->pixels + (size_t)y * s->pitch, (uint32_t)x, s->depth);
    return gfx_decode(s->depth, v);
}

/**
 * Draws a straight line, both ends included, with Bresenham's algorithm.
 *
 * @param s       the surface
 * @param x0      start column
 * @param y0      start row
 * @param x1      end column
 * @param y1      end row
 * @param colour  a palette index at 8 bits, otherwise 0x00RRGGBB
 * @return        false, drawing nothing, if a coordinate is out of range
 */
bool gfx_line(const gfx_surface_t *s, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
              uint32_t colour) {
    if (!gfx_coords_valid(x0, y0, x1, y1)) {
        return false;
    }

    /* The error term tracks how far the drawn pixels are from the true line;
     * each step moves along x, along y or both, whichever keeps it smallest. */
    int32_t dx  = x1 > x0 ? x1 - x0 : x0 - x1;
    int32_t dy  = -(y1 > y0 ? y1 - y0 : y0 - y1);
    int32_t sx  = x0 < x1 ? 1 : -1;
    int32_t sy  = y0 < y1 ? 1 : -1;
    int32_t err = dx + dy;
    for (;;) {
        gfx_plot(s, x0, y0, colour);
        if (x0 == x1 && y0 == y1) {
            return true;
        }
        int32_t e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

/**
 * Draws the outline of a box between two corners.
 *
 * @param s       the surface
 * @param x0      one corner's column
 * @param y0      its row
 * @param x1      the other corner's column
 * @param y1      its row
 * @param colour  a palette index at 8 bits, otherwise 0x00RRGGBB
 * @return        false, drawing nothing, if a coordinate is out of range
 */
bool gfx_box(const gfx_surface_t *s, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
             uint32_t colour) {
    if (!gfx_coords_valid(x0, y0, x1, y1)) {
        return false;
    }
    gfx_line(s, x0, y0, x1, y0, colour);
    gfx_line(s, x1, y0, x1, y1, colour);
    gfx_line(s, x1, y1, x0, y1, colour);
    gfx_line(s, x0, y1, x0, y0, colour);
    return true;
}

/**
 * Narrows a span of coordinates to the part on the surface.
 *
 * @param a      one end, becomes the lower end on the surface
 * @param b      the other end, becomes the upper end on the surface
 * @param limit  the surface's size along this axis
 * @return       false if no part of the span is on the surface
 */
static bool clip_span(int32_t *a, int32_t *b, uint32_t limit) {
    int32_t lo = *a < *b ? *a : *b;
    int32_t hi = *a < *b ? *b : *a;
    if (hi < 0 || lo >= (int32_t)limit) {
        return false;
    }
    *a = lo < 0 ? 0 : lo;
    *b = hi >= (int32_t)limit ? (int32_t)limit - 1 : hi;
    return true;
}

/**
 * Fills a box between two corners, both included.
 *
 * @param s       the surface
 * @param x0      one corner's column
 * @param y0      its row
 * @param x1      the other corner's column
 * @param y1      its row
 * @param colour  a palette index at 8 bits, otherwise 0x00RRGGBB
 * @return        false, drawing nothing, if a coordinate is out of range
 */
bool gfx_fill(const gfx_surface_t *s, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
              uint32_t colour) {
    if (!gfx_coords_valid(x0, y0, x1, y1)) {
        return false;
    }

    /* Only the part on the surface is visited, row by row. */
    if (!s->pixels || !clip_span(&x0, &x1, s->width) || !clip_span(&y0, &y1, s->height)) {
        return true;
    }
    uint32_t v = gfx_encode(s->depth, colour);
    for (int32_t y = y0; y <= y1; y++) {
        uint8_t *row = s->pixels + (size_t)y * s->pitch;
        for (int32_t x = x0; x <= x1; x++) {
            gfx_write_raw(row, (uint32_t)x, s->depth, v);
        }
    }
    return true;
}

/**
 * Fills the whole surface with one colour.
 *
 * @param s       the surface
 * @param colour  a palette index at 8 bits, otherwise 0x00RRGGBB
 */
void gfx_clear(const gfx_surface_t *s, uint32_t colour) {
    gfx_fill(s, 0, 0, (int32_t)s->width - 1, (int32_t)s->height - 1, colour);
}
