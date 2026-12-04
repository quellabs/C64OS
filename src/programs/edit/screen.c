/*
 * Drawing into text memory (shared/screen.h) directly: a cell written shows
 * within one frame. The editor uses the colours the screen had when it
 * started, and their reverse for its title and status lines.
 *
 * The screen the editor started on is put aside and put back when it quits,
 * with the cursor where it was, so BASIC goes on where it left off.
 */
#include "edit.h"
#include "lib/lib.h"

#define MAX_CELLS (SCREEN_TEXT_ROOM / sizeof(screen_cell_t))

static uint32_t      cols, rows;
static uint32_t      text_fg, text_bg;
static screen_cell_t saved[MAX_CELLS]; /* the screen as the editor found it */
static int           saved_col, saved_row;

/**
 * Takes the screen's size, puts its text and cursor aside, and takes the
 * colours of the cell under the cursor as the editor's colours. The editor
 * works in text mode; the KERNAL gives BASIC its own mode back at the end.
 */
void screen_init(void) {
    k_gfx_mode(SCREEN_MODE_TEXT);
    k_cursor_get(&saved_col, &saved_row);
    cols = K_SCREEN_REGS->cols;
    rows = K_SCREEN_REGS->rows;

    for (uint32_t i = 0; i < cols * rows && i < MAX_CELLS; i++) {
        saved[i].ch = K_SCREEN_TEXT[i].ch;
        saved[i].fg = K_SCREEN_TEXT[i].fg;
        saved[i].bg = K_SCREEN_TEXT[i].bg;
    }

    const screen_cell_t *cell = &saved[(uint32_t)saved_row * cols + (uint32_t)saved_col];
    text_fg                   = cell->fg;
    text_bg                   = cell->bg;
}

/**
 * The number of text columns.
 *
 * @return  columns
 */
uint32_t screen_cols(void) {
    return cols;
}

/**
 * The number of text rows.
 *
 * @return  rows
 */
uint32_t screen_rows(void) {
    return rows;
}

/**
 * Writes one character cell.
 *
 * @param col      column
 * @param row      row
 * @param c        the character
 * @param reverse  draw it with the colours swapped
 */
void screen_put(uint32_t col, uint32_t row, char c, bool reverse) {
    if (col >= cols || row >= rows) {
        return;
    }
    volatile screen_cell_t *cell = &K_SCREEN_TEXT[row * cols + col];
    cell->ch                     = (unsigned char)c;
    cell->fg                     = reverse ? text_bg : text_fg;
    cell->bg                     = reverse ? text_fg : text_bg;
}

/**
 * Writes a string into a run of cells, padded with spaces or cut short to
 * fill exactly width cells.
 *
 * @param col      first column
 * @param row      row
 * @param s        the string
 * @param width    cells to fill
 * @param reverse  draw it with the colours swapped
 */
void screen_text(uint32_t col, uint32_t row, const char *s, uint32_t width, bool reverse) {
    for (uint32_t i = 0; i < width; i++) {
        screen_put(col + i, row, *s ? *s++ : ' ', reverse);
    }
}

/**
 * Moves the blinking cursor.
 *
 * @param col  column
 * @param row  row
 */
void screen_cursor(uint32_t col, uint32_t row) {
    k_cursor_set((int)col, (int)row);
}

/**
 * Puts back the screen the editor started on, and the cursor where it was.
 */
void screen_restore(void) {
    for (uint32_t i = 0; i < cols * rows && i < MAX_CELLS; i++) {
        K_SCREEN_TEXT[i].ch = saved[i].ch;
        K_SCREEN_TEXT[i].fg = saved[i].fg;
        K_SCREEN_TEXT[i].bg = saved[i].bg;
    }
    k_cursor_set(saved_col, saved_row);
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
