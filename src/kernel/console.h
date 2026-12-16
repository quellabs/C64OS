/*
 * Screen editor: a cursor-driven text console on top of the video chip.
 * As on the C64, the screen itself is the editing buffer: the cursor can move
 * anywhere, and console_read_line returns whatever text is on the cursor's row.
 *
 * It works on whatever the screen shows: text memory, or the bitmap, where
 * characters are drawn with the 8x8 font. Each keeps its own cursor and
 * colours. Over graphics the cursor only shows while a line is edited.
 *
 * Every task has a console of its own (console_t in its task_t); the functions
 * work on the one console_use named last.
 */
#ifndef SIXTYFOUR_CONSOLE_H
#define SIXTYFOUR_CONSOLE_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define CONSOLE_MAX_ROWS 1024 /* rows the line link table can follow */

/* The console's state for one kind of screen. Text memory and the bitmap
 * each keep their own cursor and colours, so switching modes and back
 * carries on where it was. */
typedef struct {
    uint32_t col, row, fg, bg;
    bool     reversed;
    uint32_t top, bottom; /* the rows text scrolls in (VIEW PRINT) */
} console_surface_t;

/* A task's console. Its fields are for console.c. */
typedef struct {
    uint32_t col, row;
    uint32_t fg, bg;   /* colours for new text, 0x00RRGGBB */
    bool     reversed; /* fg and bg are swapped (console_reverse) */

    bool     cursor_on;   /* currently drawn in reverse video */
    bool     editing;     /* the screen editor is reading a line */
    bool     hidden;      /* the program turned the cursor off (console_show_cursor) */
    uint64_t blink_start; /* tick at which the current "on" phase began */

    /* Which kind of screen (SCREEN_MODE_*) the fields above and the view
     * below are of, and the state of the one not shown. */
    uint32_t          surface;
    console_surface_t saved[2];

    /* The shown surface's view: the rows text scrolls in, as FreeBASIC's
     * VIEW PRINT sets them. Text printed on its bottom row scrolls only its
     * rows; the rows outside stay. */
    uint32_t view_top, view_bottom;

    /* The line link table, as on the C64: joined[s][r] is true when row r of
     * surface s continues row r - 1, because text ran past the right edge.
     * The rows of one logical line are read together on RETURN. */
    bool joined[2][CONSOLE_MAX_ROWS];

    /* While the screen editor reads a line: the row it started on, so that
     * the prompt left of it can be left out (-1 once it has scrolled away). */
    int32_t  prompt_row;
    uint32_t prompt_col;
} console_t;

void console_fresh(console_t *c);
void console_use(console_t *c);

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
int    console_read_input(char *buf, size_t size, uint32_t flags, size_t *length);
int    console_getkey(void);
void   console_get_cursor(uint32_t *out_col, uint32_t *out_row);
bool   console_set_cursor(uint32_t new_col, uint32_t new_row);
bool   console_set_view(uint32_t top, uint32_t bottom);
bool   console_clear_rows(uint32_t top, uint32_t bottom);
void   console_reset_views(void);

#endif
