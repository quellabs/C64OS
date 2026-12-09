#include "kernel/console.h"
#include "arch/x86_64/cpu.h"
#include "drivers/keyboard.h"
#include "drivers/timer.h"
#include "drivers/video/video.h"
#include "lib/grouped.h"
#include "lib/lib.h"

#define BLINK_TICKS 20   /* cursor phase length in timer ticks (1/3 s at 60 Hz) */
#define MAX_ROWS    1024 /* rows the line link table can follow */
#define NO_ROW      (-1)
#define ALL_ROWS    UINT32_MAX /* a view's bottom: the screen's last row, whatever it is */

static uint32_t col, row;
static uint32_t fg, bg;   /* colours for new text, 0x00RRGGBB */
static bool     reversed; /* fg and bg are swapped (console_reverse) */

static bool     cursor_on;   /* currently drawn in reverse video */
static bool     editing;     /* the screen editor is reading a line */
static bool     hidden;      /* the program turned the cursor off (console_show_cursor) */
static uint64_t blink_start; /* tick at which the current "on" phase began */

/* The console's state for one kind of screen. Text memory and the bitmap
 * each keep their own cursor and colours, so switching modes and back
 * carries on where it was. The variables above hold the shown one's. */
typedef struct {
    uint32_t col, row, fg, bg;
    bool     reversed;
    uint32_t top, bottom; /* the rows text scrolls in (VIEW PRINT) */
} surface_t;

static uint32_t  surface  = SCREEN_MODE_TEXT; /* which one the variables hold */
static surface_t saved[2] = {
    [SCREEN_MODE_TEXT]   = { 0, 0, 0,        0, false, 0, ALL_ROWS },
    [SCREEN_MODE_BITMAP] = { 0, 0, 0xFFFFFF, 0, false, 0, ALL_ROWS }, /* white on black */
};

/* The shown surface's view: the rows text scrolls in, as FreeBASIC's
 * VIEW PRINT sets them. Text printed on its bottom row scrolls only its
 * rows; the rows outside stay. */
static uint32_t view_top, view_bottom = ALL_ROWS;

/* The line link table, as on the C64: joined[s][r] is true when row r of
 * surface s continues row r - 1, because text ran past the right edge. The
 * rows of one logical line are read together on RETURN. */
static bool joined[2][MAX_ROWS];

/* While the screen editor reads a line: the row it started on, so that the
 * prompt left of it can be left out (NO_ROW once it has scrolled away). */
static int32_t  prompt_row = NO_ROW;
static uint32_t prompt_col;

/**
 * Loads a surface's state into the console's variables.
 *
 * @param st  the state
 */
static void load_surface(surface_t st) {
    col         = st.col;
    row         = st.row;
    fg          = st.fg;
    bg          = st.bg;
    reversed    = st.reversed;
    view_top    = st.top;
    view_bottom = st.bottom;
}

/**
 * The view's bottom row: the screen's last one unless VIEW PRINT set one
 * above it.
 *
 * @return  the row, from 0
 */
static uint32_t last_row(void) {
    uint32_t last = video_rows() - 1;
    return view_bottom < last ? view_bottom : last;
}

/**
 * Whether the cursor may show. In text mode it always may, as on the C64;
 * over graphics only while a line is being edited, as in FreeBASIC; never
 * while a program has turned it off.
 *
 * @return  true if the cursor may show
 */
static bool cursor_allowed(void) {
    return !hidden && (surface == SCREEN_MODE_TEXT || editing);
}

/**
 * Follows a mode switch (by k_gfx_mode, or a program writing the mode
 * register): puts the old mode's state aside and takes up the new one's.
 * Every console function calls this first.
 */
static void sync_surface(void) {
    uint32_t mode = video_mode();
    if (mode == surface) {
        return;
    }

    saved[surface] = (surface_t){ col, row, fg, bg, reversed, view_top, view_bottom };
    surface        = mode;
    load_surface(saved[mode]);

    /* A cursor on in text mode must not stay on over graphics. */
    cursor_on = cursor_on && cursor_allowed();
    video_set_cursor(col, row, cursor_on);
}

/**
 * Starts the bitmap's text afresh, after it changed size: top-left corner,
 * in the given colours.
 *
 * @param text        text colour, in the bitmap's colour form
 * @param background  background colour, the same way
 */
void console_reset_bitmap(uint32_t text, uint32_t background) {
    surface_t fresh = { 0, 0, text, background, false, 0, ALL_ROWS };

    sync_surface();
    if (surface == SCREEN_MODE_BITMAP) {
        load_surface(fresh);
    } else {
        saved[SCREEN_MODE_BITMAP] = fresh;
    }
}

/**
 * Whether the cursor is in the top-left corner, as a clear screen leaves it.
 *
 * @return  true if the cursor is in column 0 of row 0
 */
bool console_at_home(void) {
    sync_surface();
    return col == 0 && row == 0;
}

/**
 * Shows the cursor at the current position (if it may show) and restarts
 * its blink cycle, so it stays solid while typing.
 */
static void update_cursor(void) {
    cursor_on   = cursor_allowed();
    blink_start = timer_ticks();
    video_set_cursor(col, row, cursor_on);
}

/**
 * Turns the cursor on or off as its blink cycle says; call regularly while
 * waiting for input.
 */
static void blink(void) {
    bool on = cursor_allowed() && ((timer_ticks() - blink_start) / BLINK_TICKS) % 2 == 0;
    if (on != cursor_on) {
        cursor_on = on;
        video_set_cursor(col, row, on);
    }
}

/**
 * Turns the text cursor on or off for good, as FreeBASIC's LOCATE does
 * with its third value: off, it does not show even while a line is typed.
 *
 * @param show  1 to show it, 0 to hide it, anything else to leave it
 * @return      whether it was on before
 */
bool console_show_cursor(int show) {
    bool before = !hidden;
    if (show == 0 || show == 1) {
        sync_surface();
        hidden = show == 0;
        update_cursor();
    }
    return before;
}

/**
 * Hides the cursor, for example on the panic screen.
 */
void console_hide_cursor(void) {
    sync_surface();
    cursor_on = false;
    video_set_cursor(col, row, false);
}

/**
 * Whether a row continues the one above it (the line link table).
 *
 * @param r  the row
 * @return   true if it does
 */
static bool row_joined(uint32_t r) {
    return r > 0 && r < MAX_ROWS && r < video_rows() && joined[surface][r];
}

/**
 * Marks whether a row continues the one above it.
 *
 * @param r   the row
 * @param on  true if it does
 */
static void set_joined(uint32_t r, bool on) {
    if (r < MAX_ROWS) {
        joined[surface][r] = on;
    }
}

/**
 * Scrolls the view's rows (the whole screen unless VIEW PRINT set fewer)
 * up one; the link table and the prompt's row move with them.
 */
static void scroll_up(void) {
    uint32_t top = view_top, last = last_row();
    video_scroll_up(top, last, fg, bg);

    for (uint32_t r = top; r < last && r + 1 < MAX_ROWS; r++) {
        joined[surface][r] = joined[surface][r + 1];
    }
    set_joined(top, false);
    set_joined(last, false);
    if (prompt_row >= (int32_t)top && prompt_row <= (int32_t)last) {
        prompt_row = prompt_row > (int32_t)top ? prompt_row - 1 : NO_ROW;
    }
}

/**
 * Moves to the start of the next row, scrolling the view up on its bottom
 * row. Below the view, on the screen's last row, the view scrolls and the
 * cursor stays. The new row starts a line of its own.
 */
static void newline(void) {
    col = 0;
    if (row != last_row() && row + 1 < video_rows()) {
        row++;
    } else {
        scroll_up();
    }
    set_joined(row, false);
}

/**
 * Whether a row holds only spaces.
 *
 * @param r  the row
 * @return   true if it is empty
 */
static bool row_empty(uint32_t r) {
    for (uint32_t c = 0; c < video_cols(); c++) {
        if (video_get(c, r).ch != ' ') {
            return false;
        }
    }
    return true;
}

/**
 * Opens an empty row: the rows from r on move down one (the view's bottom
 * row is lost), as the C64 did when a line being typed grew onto another
 * row.
 *
 * @param r  the row to empty
 */
static void open_row(uint32_t r) {
    uint32_t cols = video_cols(), end = r <= last_row() ? last_row() : video_rows() - 1;

    for (uint32_t to = end; to > r; to--) {
        for (uint32_t c = 0; c < cols; c++) {
            screen_cell_t cell = video_get(c, to - 1);
            video_put(c, to, cell.ch, cell.fg, cell.bg);
        }
        set_joined(to, row_joined(to - 1));
    }
    for (uint32_t c = 0; c < cols; c++) {
        video_put(c, r, ' ', fg, bg);
    }
    set_joined(r, false);
    prompt_row = prompt_row >= (int32_t)r ? prompt_row + 1 : prompt_row;
}

/**
 * Goes on at the start of the next row after the right edge: that row
 * continues the line. While a line is typed, a row below that holds another
 * line is moved down first, so the two do not run together.
 */
static void wrap(void) {
    uint32_t next = row + 1;
    if (editing && next < video_rows() && !row_joined(next) && !row_empty(next)) {
        open_row(next);
    }
    newline();
    set_joined(row, true);
}

/**
 * Sets the console's colours and moves to the top-left corner. Does not clear
 * the screen.
 *
 * @param text        text colour, 0x00RRGGBB
 * @param background  background colour, 0x00RRGGBB
 */
void console_init(uint32_t text, uint32_t background) {
    fg  = text;
    bg  = background;
    col = row = 0;
}

/**
 * Sets the colours for text printed from now on.
 *
 * @param text        text colour, 0x00RRGGBB
 * @param background  background colour, 0x00RRGGBB
 */
void console_set_color(uint32_t text, uint32_t background) {
    sync_surface();
    fg       = text;
    bg       = background;
    reversed = false;
}

/**
 * Clears the screen in the current colours and moves to the top-left corner.
 */
void console_clear(void) {
    sync_surface();
    video_clear(fg, bg);
    memset(joined[surface], 0, sizeof joined[surface]);
    prompt_row = NO_ROW;
    col = row = 0;
    update_cursor();
}

/**
 * Prints one character without updating the cursor. Handles '\n' and '\r';
 * wraps to the next row at the right edge.
 *
 * @param c  the character
 */
static void put_raw(char c) {
    switch (c) {
    case '\n':
        newline();
        break;
    case '\r':
        col = 0;
        break;
    default:
        video_put(col, row, (uint8_t)c, fg, bg);
        if (++col >= video_cols()) {
            wrap();
        }
        break;
    }
}

/**
 * Prints one character.
 *
 * @param c  the character; '\n' starts a new row, '\r' returns to column 0
 */
void console_putc(char c) {
    sync_surface();
    put_raw(c);
    update_cursor();
}

/**
 * Prints a string.
 *
 * @param s  NUL-terminated string; '\n' starts a new row
 */
void console_puts(const char *s) {
    sync_surface();
    while (*s) {
        put_raw(*s++);
    }
    update_cursor();
}

/**
 * Prints a number in decimal.
 *
 * @param value  the number
 */
void console_put_uint(uint64_t value) {
    char buf[21];
    int  i = sizeof buf - 1;

    /* The digits from the right. */
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    console_puts(&buf[i]);
}

/**
 * Prints a number with thousands separators: 16777216 becomes 16,777,216.
 *
 * @param value  the number
 * @param width  minimum width: shorter numbers get leading spaces (0: none)
 */
void console_put_grouped(uint64_t value, int width) {
    char buf[GROUPED_MAX];
    console_puts(format_grouped(value, width, buf));
}

/**
 * Switches reverse video on or off for the text that follows, like the
 * C64's RVS ON and RVS OFF: text and background colours swap.
 *
 * @param on  true for reverse video
 */
void console_reverse(bool on) {
    sync_surface();
    if (on != reversed) {
        uint32_t t = fg;
        fg         = bg;
        bg         = t;
        reversed   = on;
    }
}

/**
 * Prints a number in hexadecimal, with leading zeros.
 *
 * @param value   the number
 * @param digits  how many digits, 1-16 (anything else means 16)
 */
void console_put_hex(uint64_t value, int digits) {
    char buf[17];
    if (digits < 1 || digits > 16) {
        digits = 16;
    }

    /* Fill from the right, four bits per digit. */
    buf[digits] = '\0';
    for (int i = digits - 1; i >= 0; i--, value >>= 4) {
        buf[i] = "0123456789ABCDEF"[value & 0xF];
    }
    console_puts(buf);
}

/**
 * Removes the character at a column of the current row, pulling the rest of
 * the logical line left: each row that continues it gives its first
 * character to the end of the row before.
 *
 * @param from  the column to delete
 */
static void delete_at(uint32_t from) {
    uint32_t cols = video_cols();

    for (uint32_t r = row;; r++, from = 0) {
        for (uint32_t c = from; c + 1 < cols; c++) {
            screen_cell_t next = video_get(c + 1, r);
            video_put(c, r, next.ch, next.fg, next.bg);
        }

        /* The last column: from the next row of the line, or a space. */
        if (!row_joined(r + 1)) {
            video_put(cols - 1, r, ' ', fg, bg);
            return;
        }
        screen_cell_t first = video_get(0, r + 1);
        video_put(cols - 1, r, first.ch, first.fg, first.bg);
    }
}

/**
 * Waits for the next key, blinking the cursor and sleeping between timer ticks.
 *
 * @return  an ASCII character or a KEY_* code
 */
int console_getkey(void) {
    sync_surface();
    for (;;) {
        int key = keyboard_trygetkey();
        if (key != KEY_NONE) {
            return key;
        }
        blink();
        cpu_halt(); /* the 60 Hz timer guarantees we wake up again soon */
    }
}

/**
 * Moves the cursor off the line RETURN took: to a column of a row, or, past
 * the row's last column, to the start of the next row (scrolling at the
 * bottom).
 *
 * @param r  the row
 * @param c  the column; the row's width or more for the next row
 */
static void leave_line(uint32_t r, uint32_t c) {
    row = r;
    if (c < video_cols()) {
        col = c;
    } else {
        newline();
    }
    update_cursor();
}

/**
 * Copies the text of the logical line the cursor is on, for RETURN: its
 * first row and every row joined to it. Then moves to the row after it, or
 * to stay just after the text.
 *
 * @param buf         receives the text, trailing spaces stripped, NUL-terminated
 * @param size        size of buf in bytes
 * @param from_start  leave out the prompt, if the line is the one editing
 *                    began on
 * @param stay        leave the cursor just after the text (see leave_line)
 * @return            length of the text in buf
 */
static size_t take_line(char *buf, size_t size, bool from_start, bool stay) {
    uint32_t cols = video_cols(), start = row, end = row;
    while (row_joined(start)) {
        start--;
    }
    while (row_joined(end + 1)) {
        end++;
    }

    /* The rows one after the other; spaces at the very end go. */
    size_t   len   = 0;
    uint32_t first = from_start && prompt_row == (int32_t)start ? prompt_col : 0;
    uint32_t after = first, after_row = start; /* just after the last character */
    for (uint32_t r = start; r <= end; r++, first = 0) {
        for (uint32_t c = first; c < cols && len + 1 < size; c++) {
            buf[len++] = (char)video_get(c, r).ch;
            if (buf[len - 1] != ' ') {
                after     = c + 1;
                after_row = r;
            }
        }
    }
    while (len > 0 && buf[len - 1] == ' ') {
        len--;
    }
    buf[len] = '\0';

    leave_line(stay ? after_row : end, stay ? after : cols);
    return len;
}

/**
 * Moves the cursor for a cursor key. LEFT and RIGHT wrap to the row above
 * and below; DOWN on the view's bottom row scrolls it up; END goes to just
 * after the row's last character.
 *
 * @param key  KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN, KEY_HOME or KEY_END
 */
static void move_cursor(int key) {
    uint32_t cols = video_cols(), rows = video_rows();
    if (key == KEY_LEFT && col > 0) {
        col--;
    } else if (key == KEY_LEFT && row > 0) {
        col = cols - 1;
        row--;
    } else if (key == KEY_RIGHT && col + 1 < cols) {
        col++;
    } else if (key == KEY_RIGHT && row + 1 < rows) {
        col = 0;
        row++;
    } else if (key == KEY_UP && row > 0) {
        row--;
    } else if (key == KEY_DOWN && row != last_row() && row + 1 < rows) {
        row++;
    } else if (key == KEY_DOWN) {
        scroll_up();
    } else if (key == KEY_HOME) {
        col = 0;
    } else if (key == KEY_END) {
        uint32_t end = cols;
        while (end > 0 && video_get(end - 1, row).ch == ' ') {
            end--;
        }
        col = end < cols ? end : cols - 1;
    }
}

/**
 * Handles a key that changes the screen: BACKSPACE, DELETE, CLEAR, or a
 * character to type. Other keys are ignored.
 *
 * @param key  the key
 */
static void edit_key(int key) {
    switch (key) {
    case KEY_BACKSPACE:
        if (col > 0) {
            delete_at(--col);
        } else if (row_joined(row)) {
            row--;
            col = video_cols() - 1;
            delete_at(col);
        }
        break;
    case KEY_DELETE:
        delete_at(col);
        break;
    case KEY_CLEAR: /* ESC clears the screen, like SHIFT+CLR/HOME */
        console_clear();
        break;
    default:
        if (key >= 0x20 && key < 0x7F) {
            put_raw((char)key);
        }
        break;
    }
}

/**
 * Handles keys in the screen editor, moving the cursor and editing the
 * screen, until one that ends the editing is pressed.
 *
 * @param stop  whether STOP (CTRL+ESC) ends the editing too
 * @return      the key that ended it: KEY_RETURN or KEY_STOP
 */
static int next_end_key(bool stop) {
    for (;;) {
        int key = console_getkey();
        if (key == KEY_RETURN || (key == KEY_STOP && stop)) {
            return key;
        }

        if (key == KEY_LEFT || key == KEY_RIGHT || key == KEY_UP || key == KEY_DOWN
            || key == KEY_HOME || key == KEY_END) {
            move_cursor(key);
        } else {
            edit_key(key);
        }
        update_cursor();
    }
}

/**
 * Runs the screen editor until RETURN: the cursor can move anywhere, and the
 * line returned is whatever logical line the cursor is on (one row, or
 * several joined where text ran past the right edge), as on the C64. The
 * cursor blinks while waiting for keys.
 *
 * @param buf         receives the line's text, trailing spaces stripped,
 *                    NUL-terminated
 * @param size        size of buf in bytes
 * @param from_start  leave out what was left of the cursor when editing
 *                    began (a prompt), if RETURN is pressed on that line
 * @param stopped     if not NULL, STOP (CTRL+ESC) ends the editing too: buf
 *                    is then empty and this is set; NULL ignores STOP
 * @param stay        leave the cursor just after the text, not on the next row
 * @return            length of the text in buf
 */
static size_t edit_line(char *buf, size_t size, bool from_start, bool *stopped, bool stay) {
    sync_surface();
    prompt_row = (int32_t)row;
    prompt_col = col;
    editing    = true;
    update_cursor();

    if (stopped) {
        *stopped = false;
    }

    /* Edit until RETURN, or STOP when it is wanted. */
    int key       = next_end_key(stopped != NULL);
    editing       = false;
    size_t length = take_line(buf, size, from_start, stay);

    /* STOP leaves the line as RETURN would, but hands back nothing. */
    if (key == KEY_STOP && stopped) {
        buf[0]   = '\0';
        *stopped = true;
        return 0;
    }
    return length;
}

/**
 * Lets the user edit a line on screen and returns the text of the line the
 * cursor is on when RETURN is pressed (see edit_line).
 *
 * @param buf   receives the line's text, trailing spaces stripped, NUL-terminated
 * @param size  size of buf in bytes
 * @return      length of the text in buf
 */
size_t console_read_line(char *buf, size_t size) {
    return edit_line(buf, size, false, NULL, false);
}

/**
 * Like console_read_line, but without the text left of the cursor (such as
 * a prompt printed just before), as the C64's INPUT does.
 *
 * @param buf      receives the text, trailing spaces stripped, NUL-terminated
 * @param size     size of buf in bytes
 * @param stopped  if not NULL, STOP (CTRL+ESC) ends the editing too and sets
 *                 this (buf is then empty); NULL ignores STOP
 * @param stay     leave the cursor just after the text, not on the next row
 * @return         length of the text in buf
 */
size_t console_read_input(char *buf, size_t size, bool *stopped, bool stay) {
    return edit_line(buf, size, true, stopped, stay);
}

/**
 * Where the cursor is.
 *
 * @param out_col  receives the column, from 0
 * @param out_row  receives the row, from 0
 */
void console_get_cursor(uint32_t *out_col, uint32_t *out_row) {
    sync_surface();
    *out_col = col;
    *out_row = row;
}

/**
 * Moves the cursor.
 *
 * @param new_col  column, from 0
 * @param new_row  row, from 0
 * @return         false (and the cursor stays) if the position is off screen
 */
bool console_set_cursor(uint32_t new_col, uint32_t new_row) {
    sync_surface();
    if (new_col >= video_cols() || new_row >= video_rows()) {
        return false;
    }
    col = new_col;
    row = new_row;
    update_cursor();
    return true;
}

/**
 * Keeps text to some rows of the screen shown, as FreeBASIC's VIEW PRINT:
 * text printed on the bottom one scrolls only these rows. The cursor does
 * not move.
 *
 * @param top     the first row, from 0
 * @param bottom  the last
 * @return        false (and nothing changes) if they are not rows of the
 *                screen, top first
 */
bool console_set_view(uint32_t top, uint32_t bottom) {
    sync_surface();
    if (top > bottom || bottom >= video_rows()) {
        return false;
    }
    view_top    = top;
    view_bottom = bottom;
    return true;
}

/**
 * Clears some rows of the screen shown, in the current colours, and moves
 * to the start of the first, as FreeBASIC's CLS 2 does with VIEW PRINT's.
 *
 * @param top     the first row, from 0
 * @param bottom  the last
 * @return        false (and nothing changes) if they are not rows of the
 *                screen, top first
 */
bool console_clear_rows(uint32_t top, uint32_t bottom) {
    sync_surface();
    if (top > bottom || bottom >= video_rows()) {
        return false;
    }

    video_clear_rows(top, bottom, fg, bg);
    for (uint32_t r = top; r <= bottom && r < MAX_ROWS; r++) {
        joined[surface][r] = false;
    }
    if (prompt_row >= (int32_t)top && prompt_row <= (int32_t)bottom) {
        prompt_row = NO_ROW;
    }
    col = 0;
    row = top;
    update_cursor();
    return true;
}

/**
 * Lets text use every row again, of text memory and of the bitmap, as a
 * program that set a view ends.
 */
void console_reset_views(void) {
    sync_surface();
    view_top    = 0;
    view_bottom = ALL_ROWS;
    for (int s = 0; s < 2; s++) {
        saved[s].top    = 0;
        saved[s].bottom = ALL_ROWS;
    }
}
