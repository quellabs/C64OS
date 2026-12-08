/*
 * Drawing into text memory (shared/screen.h) directly: a cell written shows
 * within one frame. The editor uses the colours the screen had when it
 * started; its bars (the status line, the dialog's title, the entry chosen)
 * are grey with text in the background colour.
 *
 * The editor draws on a page inset from the screen's edges by an empty
 * margin, so its text does not run into the border. Columns and rows here
 * count on that page: column 0 is the page's first.
 *
 * The screen the editor started on is put aside and put back when it quits,
 * with the cursor where it was, so BASIC goes on where it left off.
 */
#include "edit.h"
#include "lib/lib.h"

#define MAX_CELLS   (SCREEN_TEXT_ROOM / sizeof(screen_cell_t))
#define MARGIN_COLS 2        /* empty columns left and right of the page */
#define MARGIN_ROWS 1        /* empty rows above and below the page */
#define BAR_COLOUR  0xAAAAAA /* light grey */

static uint32_t      cols, rows; /* the whole screen's size */
static uint32_t      text_fg, text_bg;
static screen_cell_t saved[MAX_CELLS]; /* the screen as the editor found it */
static int           saved_col, saved_row;

/**
 * Writes one cell of the whole screen, margins included.
 *
 * @param x    column on the screen
 * @param y    row on the screen
 * @param c    the character
 * @param bar  draw it in the bar's colours
 */
static void put_cell(uint32_t x, uint32_t y, char c, bool bar) {
    volatile screen_cell_t *cell = &K_SCREEN_TEXT[y * cols + x];
    cell->ch                     = (unsigned char)c;
    cell->fg                     = bar ? text_bg : text_fg;
    cell->bg                     = bar ? BAR_COLOUR : text_bg;
}

/**
 * Takes the screen's size, puts its text and cursor aside, takes the colours
 * of the cell under the cursor as the editor's colours, and clears the
 * screen in them. The editor works in text mode; the KERNAL gives BASIC its
 * own mode back at the end.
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

    /* Only the page is drawn on from here on: the margins stay empty. */
    for (uint32_t i = 0; i < cols * rows && i < MAX_CELLS; i++) {
        put_cell(i % cols, i / cols, ' ', false);
    }
}

/**
 * The number of columns on the page.
 *
 * @return  columns
 */
uint32_t screen_cols(void) {
    return cols - 2 * MARGIN_COLS;
}

/**
 * The number of rows on the page.
 *
 * @return  rows
 */
uint32_t screen_rows(void) {
    return rows - 2 * MARGIN_ROWS;
}

/**
 * Writes one character cell of the page.
 *
 * @param col  column on the page
 * @param row  row on the page
 * @param c    the character
 * @param bar  draw it in the bar's colours
 */
void screen_put(uint32_t col, uint32_t row, char c, bool bar) {
    if (col >= screen_cols() || row >= screen_rows()) {
        return;
    }
    put_cell(col + MARGIN_COLS, row + MARGIN_ROWS, c, bar);
}

/**
 * Writes a string into a run of cells, padded with spaces or cut short to
 * fill exactly width cells.
 *
 * @param col    first column on the page
 * @param row    row on the page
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
 * Moves the blinking cursor.
 *
 * @param col  column on the page
 * @param row  row on the page
 */
void screen_cursor(uint32_t col, uint32_t row) {
    k_cursor_set((int)(col + MARGIN_COLS), (int)(row + MARGIN_ROWS));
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
