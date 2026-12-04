/*
 * Video "chip": draws screen memory (shared/screen.h) onto a linear 32-bit
 * framebuffer (found by the boot stage; on UEFI machines via GOP).
 *
 * Screen memory is plain RAM: registers, text memory with a character and
 * two colours per cell, and a bitmap with one colour per pixel. The kernel
 * writes it through the functions below, programs write it directly at its
 * public addresses, and video_refresh, run on every timer tick, compares it
 * with what is on screen and redraws what changed. Nothing is drawn at the
 * moment of writing.
 *
 * The text grid follows the screen resolution: glyphs are 8x8 pixels, scaled
 * up by a whole factor so the screen has roughly 45 text rows whatever the
 * resolution. The bitmap covers the same area in unscaled pixels (8x8 per
 * cell). The mode register selects which of the two the screen shows; the
 * other keeps its contents and can still be written. The border shows in
 * both modes.
 */
#ifndef C64OS_VIDEO_H
#define C64OS_VIDEO_H

#include <stdbool.h>
#include <stdint.h>
#include "shared/boot_info.h" /* framebuffer_t, pixel_format_t */
#include "shared/screen.h"

/* The kernel's own colours (0x00RRGGBB); any other colour works as well. */
#define COLOR_BLACK      0x000000
#define COLOR_WHITE      0xFFFFFF
#define COLOR_RED        0x68372B
#define COLOR_BLUE       0x352879
#define COLOR_LIGHT_BLUE 0x6C5EB5

#define VIDEO_COORD_MAX 65535 /* video_line's coordinates lie within +/- this */

typedef struct {
    uint32_t width, height;               /* framebuffer size in pixels */
    uint32_t cols, rows;                  /* text grid size in cells */
    uint32_t scale;                       /* glyph magnification (cell = 8*scale pixels) */
    uint32_t bitmap_width, bitmap_height; /* bitmap size in logical pixels */
} video_info_t;

bool                video_init(const framebuffer_t *fb);
void                video_map(void);
void                video_refresh(void);
const video_info_t *video_info(void);

void     video_set_border(uint32_t rgb);
bool     video_set_mode(uint32_t mode);
uint32_t video_mode(void);

void          video_put(uint32_t col, uint32_t row, uint32_t ch, uint32_t fg, uint32_t bg);
screen_cell_t video_get(uint32_t col, uint32_t row);
void          video_clear(uint32_t fg, uint32_t bg);
void          video_scroll_up(uint32_t fg, uint32_t bg);
void          video_set_cursor(uint32_t col, uint32_t row, bool visible);

void     video_plot(uint32_t x, uint32_t y, uint32_t rgb);
uint32_t video_get_pixel(uint32_t x, uint32_t y);
void     video_bitmap_clear(uint32_t rgb);
bool     video_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t rgb);

#endif
