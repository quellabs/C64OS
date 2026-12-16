#include "kernel/console.h"
#include "kernel/task.h"
#include "drivers/keyboard.h"
#include "drivers/sound/sound.h"
#include "drivers/timer.h"
#include "drivers/video/video.h"
#include "lib/grouped.h"
#include "lib/lib.h"
#include "shared/kernal.h"

#define BLINK_TICKS 20 /* cursor phase length in timer ticks (1/3 s at 60 Hz) */
#define NO_ROW      (-1)
#define ALL_ROWS    UINT32_MAX /* a view's bottom: the screen's last row, whatever it is */

static console_t *con; /* the running task's console (console_use) */

/**
 * Sets a console's state to how a task starts: the top-left corner of both
 * kinds of screen, the whole screen for text, and white on black over
 * graphics. The text screen's colours are for console_init.
 *
 * @param c  the state
 */
void console_fresh(console_t *c) {
    memset(c, 0, sizeof *c);
    c->surface     = SCREEN_MODE_TEXT;
    c->view_bottom = ALL_ROWS;
    c->prompt_row  = NO_ROW;

    c->saved[SCREEN_MODE_TEXT].bottom   = ALL_ROWS;
    c->saved[SCREEN_MODE_BITMAP].bottom = ALL_ROWS;
    c->saved[SCREEN_MODE_BITMAP].fg     = 0xFFFFFF;
}

/**
 * Makes a console the one every function here works on: the running task's.
 *
 * @param c  the state; kept in use until the next call
 */
void console_use(console_t *c) {
    con = c;
}

/**
 * Loads a surface's state into the console's variables.
 *
 * @param st  the state
 */
static void load_surface(console_surface_t st) {
    con->col         = st.col;
    con->row         = st.row;
    con->fg          = st.fg;
    con->bg          = st.bg;
    con->reversed    = st.reversed;
    con->view_top    = st.top;
    con->view_bottom = st.bottom;
}

/**
 * The view's bottom row: the screen's last one unless VIEW PRINT set one
 * above it.
 *
 * @return  the row, from 0
 */
static uint32_t last_row(void) {
    uint32_t last = video_rows() - 1;
    return con->view_bottom < last ? con->view_bottom : last;
}

/**
 * Whether the cursor may show. In text mode it always may, as on the C64;
 * over graphics only while a line is being edited, as in FreeBASIC; never
 * while a program has turned it off.
 *
 * @return  true if the cursor may show
 */
static bool cursor_allowed(void) {
    return !con->hidden && (con->surface == SCREEN_MODE_TEXT || con->editing);
}

/**
 * Follows a mode switch (by k_gfx_mode, or a program writing the mode
 * register): puts the old mode's state aside and takes up the new one's.
 * Every console function calls this first.
 */
static void sync_surface(void) {
    uint32_t mode = video_mode();
    if (mode == con->surface) {
        return;
    }

    con->saved[con->surface] =
        (console_surface_t){ con->col,      con->row,      con->fg,         con->bg,
                             con->reversed, con->view_top, con->view_bottom };
    con->surface = mode;
    load_surface(con->saved[mode]);

    /* A cursor on in text mode must not stay on over graphics. */
    con->cursor_on = con->cursor_on && cursor_allowed();
    video_set_cursor(con->col, con->row, con->cursor_on);
}

/**
 * Starts the bitmap's text afresh, after it changed size: top-left corner,
 * in the given colours.
 *
 * @param text        text colour, in the bitmap's colour form
 * @param background  background colour, the same way
 */
void console_reset_bitmap(uint32_t text, uint32_t background) {
    console_surface_t fresh = { 0, 0, text, background, false, 0, ALL_ROWS };

    sync_surface();
    if (con->surface == SCREEN_MODE_BITMAP) {
        load_surface(fresh);
    } else {
        con->saved[SCREEN_MODE_BITMAP] = fresh;
    }
}

/**
 * Whether the cursor is in the top-left corner, as a clear screen leaves it.
 *
 * @return  true if the cursor is in column 0 of row 0
 */
bool console_at_home(void) {
    sync_surface();
    return con->col == 0 && con->row == 0;
}

/**
 * Shows the cursor at the current position (if it may show) and restarts
 * its blink cycle, so it stays solid while typing.
 */
static void update_cursor(void) {
    con->cursor_on   = cursor_allowed();
    con->blink_start = timer_ticks();
    video_set_cursor(con->col, con->row, con->cursor_on);
}

/**
 * Turns the cursor on or off as its blink cycle says; call regularly while
 * waiting for input.
 */
static void blink(void) {
    bool on = cursor_allowed() && ((timer_ticks() - con->blink_start) / BLINK_TICKS) % 2 == 0;
    if (on != con->cursor_on) {
        con->cursor_on = on;
        video_set_cursor(con->col, con->row, on);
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
    bool before = !con->hidden;
    if (show == 0 || show == 1) {
        sync_surface();
        con->hidden = show == 0;
        update_cursor();
    }
    return before;
}

/**
 * Hides the cursor, for example on the panic screen.
 */
void console_hide_cursor(void) {
    sync_surface();
    con->cursor_on = false;
    video_set_cursor(con->col, con->row, false);
}

/**
 * Whether a row continues the one above it (the line link table).
 *
 * @param r  the row
 * @return   true if it does
 */
static bool row_joined(uint32_t r) {
    return r > 0 && r < CONSOLE_MAX_ROWS && r < video_rows() && con->joined[con->surface][r];
}

/**
 * Marks whether a row continues the one above it.
 *
 * @param r   the row
 * @param on  true if it does
 */
static void set_joined(uint32_t r, bool on) {
    if (r < CONSOLE_MAX_ROWS) {
        con->joined[con->surface][r] = on;
    }
}

/**
 * Scrolls the view's rows (the whole screen unless VIEW PRINT set fewer)
 * up one; the link table and the prompt's row move with them.
 */
static void scroll_up(void) {
    uint32_t top = con->view_top, last = last_row();
    video_scroll_up(top, last, con->fg, con->bg);

    for (uint32_t r = top; r < last && r + 1 < CONSOLE_MAX_ROWS; r++) {
        con->joined[con->surface][r] = con->joined[con->surface][r + 1];
    }
    set_joined(top, false);
    set_joined(last, false);
    if (con->prompt_row >= (int32_t)top && con->prompt_row <= (int32_t)last) {
        con->prompt_row = con->prompt_row > (int32_t)top ? con->prompt_row - 1 : NO_ROW;
    }
}

/**
 * Moves to the start of the next row, scrolling the view up on its bottom
 * row. Below the view, on the screen's last row, the view scrolls and the
 * cursor stays. The new row starts a line of its own.
 */
static void newline(void) {
    con->col = 0;
    if (con->row != last_row() && con->row + 1 < video_rows()) {
        con->row++;
    } else {
        scroll_up();
    }
    set_joined(con->row, false);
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
        video_put(c, r, ' ', con->fg, con->bg);
    }
    set_joined(r, false);
    con->prompt_row = con->prompt_row >= (int32_t)r ? con->prompt_row + 1 : con->prompt_row;
}

/**
 * Goes on at the start of the next row after the right edge: that row
 * continues the line. While a line is typed, a row below that holds another
 * line is moved down first, so the two do not run together.
 */
static void wrap(void) {
    uint32_t next = con->row + 1;
    if (con->editing && next < video_rows() && !row_joined(next) && !row_empty(next)) {
        open_row(next);
    }
    newline();
    set_joined(con->row, true);
}

/**
 * Sets the console's colours and moves to the top-left corner. Does not clear
 * the screen.
 *
 * @param text        text colour, 0x00RRGGBB
 * @param background  background colour, 0x00RRGGBB
 */
void console_init(uint32_t text, uint32_t background) {
    con->fg  = text;
    con->bg  = background;
    con->col = con->row = 0;
}

/**
 * Sets the colours for text printed from now on.
 *
 * @param text        text colour, 0x00RRGGBB
 * @param background  background colour, 0x00RRGGBB
 */
void console_set_color(uint32_t text, uint32_t background) {
    sync_surface();
    con->fg       = text;
    con->bg       = background;
    con->reversed = false;
}

/**
 * Clears the screen in the current colours and moves to the top-left corner.
 */
void console_clear(void) {
    sync_surface();
    video_clear(con->fg, con->bg);
    memset(con->joined[con->surface], 0, sizeof con->joined[con->surface]);
    con->prompt_row = NO_ROW;
    con->col = con->row = 0;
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
        con->col = 0;
        break;
    default:
        video_put(con->col, con->row, (uint8_t)c, con->fg, con->bg);
        if (++con->col >= video_cols()) {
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
    if (on != con->reversed) {
        uint32_t t    = con->fg;
        con->fg       = con->bg;
        con->bg       = t;
        con->reversed = on;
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

    for (uint32_t r = con->row;; r++, from = 0) {
        for (uint32_t c = from; c + 1 < cols; c++) {
            screen_cell_t next = video_get(c + 1, r);
            video_put(c, r, next.ch, next.fg, next.bg);
        }

        /* The last column: from the next row of the line, or a space. */
        if (!row_joined(r + 1)) {
            video_put(cols - 1, r, ' ', con->fg, con->bg);
            return;
        }
        screen_cell_t first = video_get(0, r + 1);
        video_put(cols - 1, r, first.ch, first.fg, first.bg);
    }
}

/**
 * Waits for the next key, blinking the cursor and letting other tasks run.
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
        tasks_wait();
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
    con->row = r;
    if (c < video_cols()) {
        con->col = c;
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
    uint32_t cols = video_cols(), start = con->row, end = start;
    while (row_joined(start)) {
        start--;
    }
    while (row_joined(end + 1)) {
        end++;
    }

    /* The rows one after the other; spaces at the very end go. */
    size_t   len   = 0;
    uint32_t first = from_start && con->prompt_row == (int32_t)start ? con->prompt_col : 0;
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
    if (key == KEY_LEFT && con->col > 0) {
        con->col--;
    } else if (key == KEY_LEFT && con->row > 0) {
        con->col = cols - 1;
        con->row--;
    } else if (key == KEY_RIGHT && con->col + 1 < cols) {
        con->col++;
    } else if (key == KEY_RIGHT && con->row + 1 < rows) {
        con->col = 0;
        con->row++;
    } else if (key == KEY_UP && con->row > 0) {
        con->row--;
    } else if (key == KEY_DOWN && con->row != last_row() && con->row + 1 < rows) {
        con->row++;
    } else if (key == KEY_DOWN) {
        scroll_up();
    } else if (key == KEY_HOME) {
        con->col = 0;
    } else if (key == KEY_END) {
        uint32_t end = cols;
        while (end > 0 && video_get(end - 1, con->row).ch == ' ') {
            end--;
        }
        con->col = end < cols ? end : cols - 1;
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
        if (con->col > 0) {
            delete_at(--con->col);
        } else if (row_joined(con->row)) {
            con->row--;
            con->col = video_cols() - 1;
            delete_at(con->col);
        }
        break;
    case KEY_DELETE:
        delete_at(con->col);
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
 * Whether only spaces follow the cursor on its logical line: on the rest
 * of its row and on every row joined after it.
 *
 * @return  true if nothing follows the cursor
 */
static bool nothing_after_cursor(void) {
    uint32_t cols = video_cols(), c = con->col;
    for (uint32_t r = con->row;; r++, c = 0) {
        for (; c < cols; c++) {
            if (video_get(c, r).ch != ' ') {
                return false;
            }
        }
        if (!row_joined(r + 1)) {
            return true;
        }
    }
}

/**
 * Copies the text of the cursor's logical line up to the cursor, for TAB:
 * from the line's first row, or from after the prompt on the row editing
 * began on. The cursor stays where it is.
 *
 * @param buf   receives the text, NUL-terminated
 * @param size  size of buf in bytes
 * @return      length of the text in buf
 */
static size_t take_before(char *buf, size_t size) {
    uint32_t cols = video_cols(), start = con->row;
    while (row_joined(start)) {
        start--;
    }

    /* Whole rows down to the cursor's, then that row up to the cursor. */
    size_t   len   = 0;
    uint32_t first = con->prompt_row == (int32_t)start ? con->prompt_col : 0;
    for (uint32_t r = start; r <= con->row; r++, first = 0) {
        uint32_t stop = r == con->row ? con->col : cols;
        for (uint32_t c = first; c < stop && len + 1 < size; c++) {
            buf[len++] = (char)video_get(c, r).ch;
        }
    }
    buf[len] = '\0';
    return len;
}

/**
 * Handles keys in the screen editor, moving the cursor and editing the
 * screen, until one that ends the editing is pressed.
 *
 * @param flags  KERNAL_READLINE_STOP lets STOP (CTRL+ESC) end the editing;
 *               KERNAL_READLINE_TAB lets TAB end it at the end of a line
 * @return       the key that ended it: KEY_RETURN, KEY_STOP or KEY_TAB
 */
static int next_end_key(uint32_t flags) {
    for (;;) {
        int key = console_getkey();
        if (key == KEY_STOP) {
            sound_silence(); /* music may be playing while a line is typed */
        }
        if (key == KEY_RETURN || (key == KEY_STOP && (flags & KERNAL_READLINE_STOP))) {
            return key;
        }

        /* TAB hands the line back to be completed, but only from its end. */
        if (key == KEY_TAB && (flags & KERNAL_READLINE_TAB) && nothing_after_cursor()) {
            return key;
        }

        /* Nothing is selected here: SHIFT with a cursor key moves as without. */
        key = keys_without_shift(key);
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
 * Starts the editing: a new line starts at the cursor, so whatever is left
 * of it is a prompt; a line TAB ended goes on, with its prompt, and the
 * text given is typed in first, as if from the keyboard.
 *
 * @param text   what to type, for KERNAL_READLINE_MORE
 * @param flags  KERNAL_READLINE_* (shared/kernal.h)
 */
static void begin_editing(const char *text, uint32_t flags) {
    sync_surface();
    con->editing = true;
    if (flags & KERNAL_READLINE_MORE) {
        for (; *text; text++) {
            if (*text >= 0x20 && *text < 0x7F) {
                put_raw(*text);
            }
        }
    } else {
        con->prompt_row = (int32_t)con->row;
        con->prompt_col = con->col;
    }
    update_cursor();
}

/**
 * Runs the screen editor until RETURN: the cursor can move anywhere, and the
 * line returned is whatever logical line the cursor is on (one row, or
 * several joined where text ran past the right edge), as on the C64. The
 * cursor blinks while waiting for keys.
 *
 * @param buf         receives the line's text, trailing spaces stripped,
 *                    NUL-terminated; for TAB the text up to the cursor. With
 *                    KERNAL_READLINE_MORE it holds the text to type first
 * @param size        size of buf in bytes
 * @param from_start  leave out what was left of the cursor when editing
 *                    began (a prompt), if RETURN is pressed on that line
 * @param flags       KERNAL_READLINE_* (shared/kernal.h): STOP and TAB end
 *                    the editing too, STAY leaves the cursor just after the
 *                    text, MORE goes on with the line TAB ended
 * @param length      receives the length of the text in buf
 * @return            the key that ended it: KEY_RETURN, KEY_STOP or KEY_TAB
 */
static int edit_line(char *buf, size_t size, bool from_start, uint32_t flags, size_t *length) {
    begin_editing(buf, flags);
    int key      = next_end_key(flags);
    con->editing = false;

    /* TAB leaves the cursor where it is: the line is not done. */
    if (key == KEY_TAB) {
        *length = take_before(buf, size);
        return key;
    }

    /* STOP leaves the line as RETURN would, but hands back nothing. */
    *length = take_line(buf, size, from_start, (flags & KERNAL_READLINE_STAY) != 0);
    if (key == KEY_STOP) {
        buf[0]  = '\0';
        *length = 0;
    }
    return key;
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
    size_t length;
    edit_line(buf, size, false, 0, &length);
    return length;
}

/**
 * Like console_read_line, but without the text left of the cursor (such as
 * a prompt printed just before), as the C64's INPUT does.
 *
 * @param buf     receives the text, trailing spaces stripped, NUL-terminated;
 *                with KERNAL_READLINE_MORE it holds the text to type first
 * @param size    size of buf in bytes
 * @param flags   KERNAL_READLINE_* (see edit_line)
 * @param length  receives the length of the text in buf
 * @return        the key that ended the editing: KEY_RETURN, KEY_STOP or KEY_TAB
 */
int console_read_input(char *buf, size_t size, uint32_t flags, size_t *length) {
    return edit_line(buf, size, true, flags, length);
}

/**
 * Where the cursor is.
 *
 * @param out_col  receives the column, from 0
 * @param out_row  receives the row, from 0
 */
void console_get_cursor(uint32_t *out_col, uint32_t *out_row) {
    sync_surface();
    *out_col = con->col;
    *out_row = con->row;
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
    con->col = new_col;
    con->row = new_row;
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
    con->view_top    = top;
    con->view_bottom = bottom;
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

    video_clear_rows(top, bottom, con->fg, con->bg);
    for (uint32_t r = top; r <= bottom && r < CONSOLE_MAX_ROWS; r++) {
        con->joined[con->surface][r] = false;
    }
    if (con->prompt_row >= (int32_t)top && con->prompt_row <= (int32_t)bottom) {
        con->prompt_row = NO_ROW;
    }
    con->col = 0;
    con->row = top;
    update_cursor();
    return true;
}

/**
 * Lets text use every row again, of text memory and of the bitmap, as a
 * program that set a view ends.
 */
void console_reset_views(void) {
    sync_surface();
    con->view_top    = 0;
    con->view_bottom = ALL_ROWS;
    for (int s = 0; s < 2; s++) {
        con->saved[s].top    = 0;
        con->saved[s].bottom = ALL_ROWS;
    }
}
