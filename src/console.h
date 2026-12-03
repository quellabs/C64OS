/*
 * Screen editor: a cursor-driven text console on top of the video chip.
 * As on the C64, the screen itself is the editing buffer: the cursor can move
 * anywhere, and console_read_line returns whatever text is on the cursor's row.
 */
#ifndef C64OS_CONSOLE_H
#define C64OS_CONSOLE_H

#include <stdint.h>
#include <stddef.h>

void console_init(uint8_t fg, uint8_t bg);
void console_clear(void);
void console_set_color(uint8_t fg, uint8_t bg);
void console_putc(char c);
void console_puts(const char *s);
void console_put_uint(uint64_t value);

/* Runs the screen editor until RETURN; copies the cursor's row (trailing spaces
 * stripped) into buf, NUL-terminated. Returns the length. */
size_t console_read_line(char *buf, size_t size);

#endif
