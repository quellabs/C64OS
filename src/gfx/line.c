/*
 * Lines and box outlines (gfx.h), solid or styled: a style is a 16-bit
 * pattern, its top bit for the first pixel, each pixel along the line
 * taking the next bit and the pattern starting over after 16, as
 * FreeBASIC's LINE ... , style draws it. A pixel whose bit is 0 is left
 * as it is.
 *
 * A line is walked from its start to its end by the midpoint rule, the
 * minor axis stepping where the true line lies halfway or further. Its
 * pixels off the surface are counted in the pattern but not drawn, so a
 * line has the same pixels on any surface it is drawn on; a slanted line
 * stops once it has left the surface past its end's column or row.
 */
#include "gfx/gfx.h"

#define STYLE_SOLID 0xFFFFu

/**
 * Whether a pixel of a styled line is drawn: the style's bit for it.
 *
 * @param style  the 16-bit pattern
 * @param step   how many pixels came before it along the line
 * @return       true if its bit is set
 */
static bool style_bit(uint32_t style, uint32_t step) {
    return (style >> (15 - (step & 15))) & 1;
}

/**
 * A coordinate brought onto the surface along one axis.
 *
 * @param v      the coordinate
 * @param limit  the surface's size along the axis
 * @return       v, or the nearest edge
 */
static int32_t onto(int32_t v, uint32_t limit) {
    if (v < 0) {
        return 0;
    }
    return v >= (int32_t)limit ? (int32_t)limit - 1 : v;
}

/**
 * Whether a span along one axis misses the surface entirely, both ends on
 * the same side of it.
 *
 * @param a      one end
 * @param b      the other
 * @param limit  the surface's size along the axis
 * @return       true if no part of it is on the surface
 */
static bool misses(int32_t a, int32_t b, uint32_t limit) {
    return (a < 0 && b < 0) || (a >= (int32_t)limit && b >= (int32_t)limit);
}

/**
 * Walks a line from its start to its end and draws its pixels. Along the
 * major axis it moves one pixel a step; the error term says when the
 * minor axis moves too. A slanted line stops at its end's column or row
 * brought onto the surface.
 *
 * @param s       the surface
 * @param x0      start column
 * @param y0      start row
 * @param x1      end column
 * @param y1      end row
 * @param colour  a palette index at 8 bits, otherwise 0x00RRGGBB
 * @param style   the 16-bit pattern
 */
static void walk(const gfx_surface_t *s, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                 uint32_t colour, uint32_t style) {
    int32_t dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int32_t dy = y1 > y0 ? y1 - y0 : y0 - y1;
    int32_t sx = x1 < x0 ? -1 : 1;
    int32_t sy = y1 < y0 ? -1 : 1;

    /* Past these the walk is done: the end, or for a slanted line its end
     * brought onto the surface, past which only pixels off it are left. */
    bool    slanted = dx && dy;
    int32_t stop_x  = (slanted ? onto(x1, s->width) : x1) + sx;
    int32_t stop_y  = (slanted ? onto(y1, s->height) : y1) + sy;

    bool     shallow = dx >= dy;
    int32_t  major = shallow ? dx : dy, minor = shallow ? dy : dx;
    int32_t  err  = 2 * minor - major;
    uint32_t step = 0;
    for (int32_t x = x0, y = y0; x != stop_x && y != stop_y; step++) {
        if (style_bit(style, step)) {
            gfx_plot(s, x, y, colour);
        }

        /* The minor axis moves where the line is halfway there or more. */
        if (err >= 0) {
            x += shallow ? 0 : sx;
            y += shallow ? sy : 0;
            err -= 2 * major;
        }
        err += 2 * minor;
        x += shallow ? sx : 0;
        y += shallow ? 0 : sy;
    }
}

/**
 * Draws a straight line, both ends included, in a 16-bit style.
 *
 * @param s       the surface
 * @param x0      start column
 * @param y0      start row
 * @param x1      end column
 * @param y1      end row
 * @param colour  a palette index at 8 bits, otherwise 0x00RRGGBB
 * @param style   the pattern, its top bit for the first pixel (0xFFFF:
 *                solid); only its low 16 bits count
 * @return        false, drawing nothing, if a coordinate is out of range
 */
bool gfx_line_styled(const gfx_surface_t *s, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                     uint32_t colour, uint32_t style) {
    if (!gfx_coords_valid(x0, y0, x1, y1)) {
        return false;
    }
    if (!s->pixels || misses(x0, x1, s->width) || misses(y0, y1, s->height)) {
        return true;
    }
    walk(s, x0, y0, x1, y1, colour, style & STYLE_SOLID);
    return true;
}

/**
 * Draws a straight line, both ends included.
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
    return gfx_line_styled(s, x0, y0, x1, y1, colour, STYLE_SOLID);
}

/**
 * Draws a run of pixels in a straight line, one style bit each.
 *
 * @param s       the surface
 * @param x       the first pixel's column
 * @param y       its row
 * @param across  true to run to the right, false to run down
 * @param n       how many pixels
 * @param colour  a palette index at 8 bits, otherwise 0x00RRGGBB
 * @param style   the 16-bit pattern
 * @param step    the pattern's place at the first pixel
 * @return        its place after the last
 */
static uint32_t run(const gfx_surface_t *s, int32_t x, int32_t y, bool across, int32_t n,
                    uint32_t colour, uint32_t style, uint32_t step) {
    for (int32_t i = 0; i < n; i++, step++) {
        if (style_bit(style, step)) {
            gfx_plot(s, across ? x + i : x, across ? y : y + i, colour);
        }
    }
    return step;
}

/**
 * Draws the outline of a box between two corners, in a 16-bit style. As
 * in FreeBASIC the pattern runs on from edge to edge, in this order: the
 * bottom edge left to right, the top edge the same, then the right edge
 * downwards and the left edge the same.
 *
 * @param s       the surface
 * @param x0      one corner's column
 * @param y0      its row
 * @param x1      the other corner's column
 * @param y1      its row
 * @param colour  a palette index at 8 bits, otherwise 0x00RRGGBB
 * @param style   the pattern (0xFFFF: solid)
 * @return        false, drawing nothing, if a coordinate is out of range
 */
bool gfx_box_styled(const gfx_surface_t *s, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                    uint32_t colour, uint32_t style) {
    if (!gfx_coords_valid(x0, y0, x1, y1)) {
        return false;
    }

    /* From the top left corner to the bottom right one. */
    int32_t left = x0 < x1 ? x0 : x1, right = x0 < x1 ? x1 : x0;
    int32_t top = y0 < y1 ? y0 : y1, bottom = y0 < y1 ? y1 : y0;
    int32_t w = right - left + 1, h = bottom - top + 1;

    style &= STYLE_SOLID;
    uint32_t step = run(s, left, bottom, true, w, colour, style, 0);
    step          = run(s, left, top, true, w, colour, style, step);
    step          = run(s, right, top, false, h, colour, style, step);
    run(s, left, top, false, h, colour, style, step);
    return true;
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
    return gfx_box_styled(s, x0, y0, x1, y1, colour, STYLE_SOLID);
}
