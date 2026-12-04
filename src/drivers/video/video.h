/*
 * Video "chip": a character display drawn on a linear 32-bit framebuffer
 * (found by the boot stage; on UEFI machines via GOP).
 *
 * Like the C64's VIC-II, the display is driven by two memories:
 *   screen RAM - one character code per cell
 *   colour RAM - one attribute per cell: foreground in the low nibble,
 *                background in the high nibble (palette indices 0-15)
 * plus a border colour and a hardware cursor. Unlike the C64, the grid size
 * follows the screen resolution: glyphs are 8x8 pixels, scaled up by a whole
 * factor so the screen has roughly 45 text rows whatever the resolution.
 *
 * Also like the VIC-II, there is a bitmap mode. Bitmap RAM holds one
 * 0x00RRGGBB colour per pixel and covers the text area in unscaled pixels
 * (8x8 per cell, drawn at the same scale as the text). The mode selects which
 * memory the text area shows; the other keeps its contents and can still be
 * written, so switching back brings it back as it was. The border shows in
 * both modes.
 */
#ifndef C64OS_VIDEO_H
#define C64OS_VIDEO_H

#include <stdbool.h>
#include <stdint.h>
#include "shared/boot_info.h" /* framebuffer_t, pixel_format_t */

enum {
    COLOR_BLACK,
    COLOR_WHITE,
    COLOR_RED,
    COLOR_CYAN,
    COLOR_PURPLE,
    COLOR_GREEN,
    COLOR_BLUE,
    COLOR_YELLOW,
    COLOR_ORANGE,
    COLOR_BROWN,
    COLOR_LIGHT_RED,
    COLOR_DARK_GREY,
    COLOR_GREY,
    COLOR_LIGHT_GREEN,
    COLOR_LIGHT_BLUE,
    COLOR_LIGHT_GREY,
};

#define VIDEO_COORD_MAX 65535 /* video_line's coordinates lie within +/- this */

#define ATTR(fg, bg) ((uint8_t)(((bg) << 4) | ((fg) & 0x0F)))

typedef enum {
    VIDEO_MODE_TEXT,   /* the text area shows screen and colour RAM */
    VIDEO_MODE_BITMAP, /* the text area shows bitmap RAM */
} video_mode_t;

typedef struct {
    uint32_t width, height;               /* framebuffer size in pixels */
    uint32_t cols, rows;                  /* text grid size in cells */
    uint32_t scale;                       /* glyph magnification (cell = 8*scale pixels) */
    uint32_t bitmap_width, bitmap_height; /* bitmap size in logical pixels */
} video_info_t;

bool                video_init(const framebuffer_t *fb);
bool                video_bitmap_init(void);
const video_info_t *video_info(void);

bool         video_set_mode(video_mode_t mode);
video_mode_t video_mode(void);

void    video_set_border(uint8_t color);
void    video_put(uint32_t col, uint32_t row, uint8_t ch, uint8_t attr);
uint8_t video_get_char(uint32_t col, uint32_t row);
uint8_t video_get_attr(uint32_t col, uint32_t row);
void    video_clear(uint8_t attr);
void    video_scroll_up(uint8_t fill_attr);
void    video_set_cursor(uint32_t col, uint32_t row, bool visible);

void     video_plot(uint32_t x, uint32_t y, uint32_t rgb);
uint32_t video_get_pixel(uint32_t x, uint32_t y);
void     video_bitmap_clear(uint32_t rgb);
bool     video_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t rgb);

#endif
