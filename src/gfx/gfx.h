/*
 * Drawing into a bitmap: plotting, lines, boxes, clearing, reading pixels
 * back. Plain code over memory the caller already has, with no KERNAL calls,
 * so it runs in the program itself (docs/kernel-boundary.md): BASIC and
 * native programs link it in, and draw straight into the screen bitmap at
 * SCREEN_BITMAP_BASE without a ring switch per pixel. The KERNAL links
 * only pixels.c, for the pixel formats its video chip shares with it; it
 * draws nothing.
 *
 * A surface describes the bitmap: where its pixels are, its size, depth and
 * pitch, as KERNAL_GFX_INFO gives them. Pixels are laid out as in
 * shared/screen.h: an 8-bit pixel is a palette index, a 16-bit one RGB565,
 * a 32-bit one 0x00RRGGBB. Colours are given and read back as programs use
 * them: a palette index at 8 bits, otherwise 0x00RRGGBB.
 *
 * Whatever falls outside the surface is not drawn, so shapes may lie partly
 * off it; coordinates must lie within +/-GFX_COORD_MAX, which keeps the
 * arithmetic from overflowing and the loops short.
 */
#ifndef SIXTYFOUR_GFX_H
#define SIXTYFOUR_GFX_H

#include <stdbool.h>
#include <stdint.h>

#define GFX_COORD_MAX 65535

/* The EGA's 16 text colours, 0x00RRGGBB: black, blue, green, cyan, red,
 * magenta, brown, light grey, then their bright versions (colors.c). */
#define GFX_EGA_COLORS 16
extern const uint32_t gfx_ega_colors[GFX_EGA_COLORS];

typedef struct {
    uint8_t *pixels;        /* the top row's first byte; NULL: no bitmap */
    uint32_t width, height; /* in pixels */
    uint32_t depth;         /* bits per pixel: 8, 16 or 32 */
    uint32_t pitch;         /* bytes per row */
} gfx_surface_t;

uint32_t gfx_encode(uint32_t depth, uint32_t colour);
uint32_t gfx_decode(uint32_t depth, uint32_t value);
uint32_t gfx_read_raw(const uint8_t *row, uint32_t x, uint32_t depth);
void     gfx_write_raw(uint8_t *row, uint32_t x, uint32_t depth, uint32_t value);

bool    gfx_coords_valid(int32_t x0, int32_t y0, int32_t x1, int32_t y1);
void    gfx_plot(const gfx_surface_t *s, int32_t x, int32_t y, uint32_t colour);
int64_t gfx_point(const gfx_surface_t *s, int32_t x, int32_t y);
bool    gfx_line(const gfx_surface_t *s, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                 uint32_t colour);
bool    gfx_box(const gfx_surface_t *s, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                uint32_t colour);
bool    gfx_line_styled(const gfx_surface_t *s, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                        uint32_t colour, uint32_t style);
bool    gfx_box_styled(const gfx_surface_t *s, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                       uint32_t colour, uint32_t style);
bool    gfx_fill(const gfx_surface_t *s, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                 uint32_t colour);
void    gfx_clear(const gfx_surface_t *s, uint32_t colour);

#endif
