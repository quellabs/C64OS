/*
 * The whole screen for the file dialog, until it becomes a Turbo Vision
 * dialog: it writes into Turbo Vision's screen buffer (tv_screen) and
 * reads keys straight from the platform, so the views are not drawn over
 * it meanwhile. Its text is in the editor's colours, its bars in the
 * status line's. The first key after it asks Turbo Vision to draw the
 * views again.
 */
#include "edit.h"
#include "lib/lib.h"
#include "tvision/tvision.h"

#define TEXT_COLOR 13 /* the classic theme's blue window text: yellow on blue */
#define BAR_COLOR  2  /* the status line's: black on grey */

/**
 * The number of columns on the screen.
 *
 * @return  columns
 */
uint32_t screen_cols(void) {
    return (uint32_t)tv_screen.cols;
}

/**
 * The number of rows on the screen.
 *
 * @return  rows
 */
uint32_t screen_rows(void) {
    return (uint32_t)tv_screen.rows;
}

/**
 * Writes one character cell, if it is on the screen.
 *
 * @param col  column
 * @param row  row
 * @param c    the character
 * @param bar  draw it in the bar's colours
 */
void screen_put(uint32_t col, uint32_t row, char c, bool bar) {
    if (col >= screen_cols() || row >= screen_rows() || !tv_screen.cells) {
        return;
    }
    tv_color_t color                           = tv_theme_color(bar ? BAR_COLOR : TEXT_COLOR);
    tv_screen.cells[row * screen_cols() + col] = (tv_cell_t){ (uint8_t)c, color.fg, color.bg, 0 };
}

/**
 * Writes a string into a run of cells, padded with spaces or cut short to
 * fill exactly width cells.
 *
 * @param col    first column
 * @param row    row
 * @param s      the string
 * @param width  cells to fill
 * @param bar    draw it in the bar's colours
 */
void screen_text(uint32_t col, uint32_t row, const char *s, uint32_t width, bool bar) {
    for (uint32_t i = 0; i < width; i++) {
        screen_put(col + i, row, *s ? *s++ : ' ', bar);
    }
}

/**
 * Moves the cursor.
 *
 * @param col  column
 * @param row  row
 */
void screen_cursor(uint32_t col, uint32_t row) {
    tv_screen.cursor    = tv_point((int)col, (int)row);
    tv_screen.cursor_on = true;
}

/**
 * Shows what was written and waits for a key. The views are drawn again
 * at the next event, after the dialog.
 *
 * @return  the key
 */
int screen_getkey(void) {
    tv_platform->show(tv_screen.cells, tv_screen.cols, tv_screen.rows, tv_screen.cursor, true);
    int key = tv_platform->get_key();
    while (key == KEY_NONE) {
        tv_platform->wait();
        key = tv_platform->get_key();
    }
    tv_screen.dirty = true;
    return key;
}

/**
 * Writes a number in decimal.
 *
 * @param out    receives the digits, NUL-terminated (21 bytes are enough)
 * @param value  the number
 * @return       the number of digits
 */
size_t format_number(char *out, uint64_t value) {
    char   digits[21];
    size_t n = 0;
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);

    for (size_t i = 0; i < n; i++) {
        out[i] = digits[n - 1 - i];
    }
    out[n] = 0;
    return n;
}

/**
 * Appends a string to another, cut short so the result fits.
 *
 * @param dst   the string to append to, NUL-terminated
 * @param size  size of dst in bytes
 * @param src   the string to append
 */
void text_append(char *dst, size_t size, const char *src) {
    size_t len = strlen(dst);
    while (*src && len + 1 < size) {
        dst[len++] = *src++;
    }
    dst[len] = 0;
}
