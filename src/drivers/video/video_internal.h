/*
 * What the parts of the video chip share: video.c (the framebuffer, text
 * memory and the refresh), bitmap.c (the bitmap, its size, depth and
 * palette, and text drawn into it), display.c (the graphics card),
 * pointer.c (the mouse pointer) and bar.c (the screen bar). Not for the
 * rest of the kernel, which uses video.h.
 */
#ifndef SIXTYFOUR_VIDEO_INTERNAL_H
#define SIXTYFOUR_VIDEO_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>
#include "drivers/video/video.h"
#include "gfx/gfx.h"

#define VIDEO_NO_CELL 0xFFFFFFFFu /* no cursor cell */

/* A rectangle of the framebuffer, in its pixels. */
typedef struct {
    uint32_t x, y, w, h;
} video_rect_t;

screen_regs_t *video_regs(void);
video_rect_t   video_text_area(void);
video_rect_t   video_grid(uint32_t width, uint32_t height, uint32_t *scale);
uint32_t       video_rgb_to_px(uint32_t rgb);
void           video_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t px);
void           video_invalidate(void);
void           video_hold(bool hold);
void           video_map_public(uint64_t base, const void *virt, uint64_t size, uint64_t flags);
bool           video_move_text(const display_t *card, display_mode_t *text);

void         bitmap_use(bitmap_t *b);
void         bitmap_to_front(video_screen_t *s);
void         bitmap_init_palette(void);
bool         bitmap_ready(void);
video_rect_t bitmap_area(void);
void         bitmap_put_regs(screen_regs_t *regs);
void         bitmap_refresh(bool full, uint32_t cursor_col, uint32_t cursor_row, bool cursor);
bool         bitmap_native(void);
void         bitmap_show_native(void);
void         bitmap_cursor_off(void);
void         bitmap_shadow(video_screen_t *s, bool on);
bool         bitmap_shadowed(void);

uint32_t      bitmap_cols(void);
uint32_t      bitmap_rows(void);
void          bitmap_put_char(uint32_t col, uint32_t row, screen_cell_t c);
screen_cell_t bitmap_get_char(uint32_t col, uint32_t row);
void          bitmap_clear_text(uint32_t fg, uint32_t bg);
void          bitmap_clear_rows(uint32_t top, uint32_t bottom, uint32_t fg, uint32_t bg);
void          bitmap_scroll_up(uint32_t top, uint32_t bottom, uint32_t fg, uint32_t bg);

void pointer_forget(void);
void pointer_lift(void);
void pointer_touch(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
void pointer_draw(const gfx_surface_t *s, uint32_t x, uint32_t y, uint32_t scale, uint32_t dark,
                  uint32_t light);

video_rect_t bar_fb_rect(void);
video_rect_t bar_card_rect(void);
int          bar_spans(video_rect_t keep, uint32_t y, uint32_t x, uint32_t w, uint32_t out[2][2]);
void         bar_begin(void);
void         bar_end(bool native, bool full, const gfx_surface_t *fb);
void         bar_forget(void);

bool     display_can_show(uint32_t width, uint32_t height, uint32_t depth);
uint8_t *display_vram(void);
void     display_show_text(void);
void     display_show_bitmap(const video_bitmap_t *bitmap);
void     display_set_palette(const uint32_t *palette);

#endif
