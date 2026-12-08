/*
 * Pixel formats (gfx.h): colours turned into pixel values and back, and
 * pixels read and written in a row of bitmap memory. The one part of
 * src/gfx the KERNAL links in, for its video driver; the drawing is
 * linked only into BASIC and programs (docs/kernel-boundary.md).
 */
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
