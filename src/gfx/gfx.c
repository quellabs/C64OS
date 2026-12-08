/*
 * Drawing (gfx.h): plotting, reading pixels back, filling and clearing.
 * Linked into BASIC and programs, never into the KERNAL.
 */
#include <stddef.h>
#include "gfx/gfx.h"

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
