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
 */
#ifndef C64OS_VIDEO_H
#define C64OS_VIDEO_H

#include <stdbool.h>
#include <stdint.h>

enum {
    COLOR_BLACK, COLOR_WHITE, COLOR_RED, COLOR_CYAN,
    COLOR_PURPLE, COLOR_GREEN, COLOR_BLUE, COLOR_YELLOW,
    COLOR_ORANGE, COLOR_BROWN, COLOR_LIGHT_RED, COLOR_DARK_GREY,
    COLOR_GREY, COLOR_LIGHT_GREEN, COLOR_LIGHT_BLUE, COLOR_LIGHT_GREY,
};

#define ATTR(fg, bg) ((uint8_t)(((bg) << 4) | ((fg) & 0x0F)))

/* Byte order of a 32-bit pixel in memory. */
typedef enum {
    PIXEL_RGBX,     /* byte 0 = red */
    PIXEL_BGRX,     /* byte 0 = blue */
} pixel_format_t;

/* A linear framebuffer, as handed over by the boot stage. */
typedef struct {
    uint64_t       base;            /* physical address */
    uint32_t       width, height;   /* visible pixels */
    uint32_t       pitch;           /* pixels per scan line (>= width) */
    pixel_format_t format;
} framebuffer_t;

typedef struct {
    uint32_t width, height;     /* framebuffer size in pixels */
    uint32_t cols, rows;        /* text grid size in cells */
    uint32_t scale;             /* glyph magnification (cell = 8*scale pixels) */
} video_info_t;

/* Sets up the text display on fb. Returns false if the screen is too small. */
bool video_init(const framebuffer_t *fb);
const video_info_t *video_info(void);

void    video_set_border(uint8_t color);
void    video_put(uint32_t col, uint32_t row, uint8_t ch, uint8_t attr);
uint8_t video_get_char(uint32_t col, uint32_t row);
uint8_t video_get_attr(uint32_t col, uint32_t row);
void    video_clear(uint8_t attr);
void    video_scroll_up(uint8_t fill_attr);
void    video_set_cursor(uint32_t col, uint32_t row, bool visible);

#endif
