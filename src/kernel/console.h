/*
 * Screen editor: a cursor-driven text console on top of the video chip.
 * As on the C64, the screen itself is the editing buffer: the cursor can move
 * anywhere, and console_read_line returns whatever text is on the cursor's row.
 *
 * It works on whatever the screen shows: text memory, or the bitmap, where
 * characters are drawn with the 8x8 font. Each keeps its own cursor and
 * colours. Over graphics the cursor only shows while a line is edited.
 */
#ifndef SIXTYFOUR_CONSOLE_H
#define SIXTYFOUR_CONSOLE_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

void console_init(uint32_t text, uint32_t background);
void console_clear(void);
void console_set_color(uint32_t text, uint32_t background);
void console_putc(char c);
void console_puts(const char *s);
void console_put_uint(uint64_t value);
void console_put_grouped(uint64_t value, int width);
void console_reverse(bool on);
void console_put_hex(uint64_t value, int digits);
void console_hide_cursor(void);
bool console_show_cursor(int show);
bool console_at_home(void);
void console_reset_bitmap(uint32_t text, uint32_t background);

size_t console_read_line(char *buf, size_t size);
size_t console_read_input(char *buf, size_t size, bool *stopped, bool stay);
int    console_getkey(void);
void   console_get_cursor(uint32_t *out_col, uint32_t *out_row);
bool   console_set_cursor(uint32_t new_col, uint32_t new_row);
bool   console_set_view(uint32_t top, uint32_t bottom);
bool   console_clear_rows(uint32_t top, uint32_t bottom);
void   console_reset_views(void);

#endif
