#include "kernel/console.h"
#include "arch/x86_64/cpu.h"
#include "drivers/keyboard.h"
#include "drivers/timer.h"
#include "drivers/video/video.h"

#define BLINK_TICKS 20 /* cursor phase length in timer ticks (1/3 s at 60 Hz) */

static uint32_t col, row;
static uint32_t fg, bg;   /* colours for new text, 0x00RRGGBB */
static bool     reversed; /* fg and bg are swapped (console_reverse) */

static bool     cursor_on;   /* currently drawn in reverse video */
static bool     editing;     /* the screen editor is reading a line */
static uint64_t blink_start; /* tick at which the current "on" phase began */

/* The console's state for one kind of screen. Text memory and the bitmap
 * each keep their own cursor and colours, so switching modes and back
 * carries on where it was. The variables above hold the shown one's. */
typedef struct {
    uint32_t col, row, fg, bg;
    bool     reversed;
} surface_t;

static uint32_t  surface  = SCREEN_MODE_TEXT; /* which one the variables hold */
static surface_t saved[2] = {
    [SCREEN_MODE_BITMAP] = { 0, 0, 0xFFFFFF, 0, false }, /* white on black */
};

/**
 * Loads a surface's state into the console's variables.
 *
 * @param st  the state
 */
static void load_surface(surface_t st) {
    col      = st.col;
    row      = st.row;
    fg       = st.fg;
    bg       = st.bg;
    reversed = st.reversed;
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

    saved[surface] = (surface_t){ col, row, fg, bg, reversed };
    surface        = mode;
    load_surface(saved[mode]);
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
    surface_t fresh = { 0, 0, text, background, false };

    sync_surface();
    if (surface == SCREEN_MODE_BITMAP) {
        load_surface(fresh);
    } else {
        saved[SCREEN_MODE_BITMAP] = fresh;
    }
}

/**
 * Whether the cursor may show. In text mode it always may, as on the C64;
 * over graphics only while a line is being edited, as in FreeBASIC.
 *
 * @return  true if the cursor may show
 */
static bool cursor_allowed(void) {
    return surface == SCREEN_MODE_TEXT || editing;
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
 * Hides the cursor, for example on the panic screen.
 */
void console_hide_cursor(void) {
    sync_surface();
    cursor_on = false;
    video_set_cursor(col, row, false);
}

/**
 * Moves to the start of the next row, scrolling the screen up at the bottom.
 */
static void newline(void) {
    col = 0;
    if (++row >= video_rows()) {
        video_scroll_up(fg, bg);
        row = video_rows() - 1;
    }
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
            newline();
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
    char buf[32];
    int  i = sizeof buf - 1;
    int  n = 0;

    /* The digits from the right, with a comma before every third. */
    buf[i] = '\0';
    do {
        if (n > 0 && n % 3 == 0) {
            buf[--i] = ',';
        }
        buf[--i] = (char)('0' + value % 10);
        value /= 10;
        n++;
    } while (value);

    /* Spaces in front, up to the width. */
    while (i > 0 && (int)(sizeof buf - 1) - i < width) {
        buf[--i] = ' ';
    }
    console_puts(&buf[i]);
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
 * the row left.
 *
 * @param from  the column to delete
 */
static void delete_at(uint32_t from) {
    uint32_t cols = video_cols();
    for (uint32_t c = from; c + 1 < cols; c++) {
        screen_cell_t next = video_get(c + 1, row);
        video_put(c, row, next.ch, next.fg, next.bg);
    }
    video_put(cols - 1, row, ' ', fg, bg);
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
 * Copies the text of the cursor's row, for RETURN, and moves to the next
 * row.
 *
 * @param buf    receives the text, trailing spaces stripped, NUL-terminated
 * @param size   size of buf in bytes
 * @param first  the column the text starts at
 * @return       length of the text in buf
 */
static size_t take_row(char *buf, size_t size, uint32_t first) {
    uint32_t cols = video_cols();

    size_t len = 0;
    for (uint32_t c = first; c < cols && len + 1 < size; c++) {
        buf[len++] = (char)video_get(c, row).ch;
    }
    while (len > 0 && buf[len - 1] == ' ') {
        len--;
    }
    buf[len] = '\0';

    newline();
    update_cursor();
    return len;
}

/**
 * Moves the cursor for a cursor key. LEFT and RIGHT wrap to the row above
 * and below; DOWN on the bottom row scrolls the screen up; END goes to just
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
    } else if (key == KEY_DOWN && row + 1 < rows) {
        row++;
    } else if (key == KEY_DOWN) {
        video_scroll_up(fg, bg);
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
 * Runs the screen editor until RETURN: the cursor can move anywhere, and the
 * line returned is whatever text is on the cursor's row, as on the C64. The
 * cursor blinks while waiting for keys.
 *
 * @param buf         receives the row's text, trailing spaces stripped,
 *                    NUL-terminated
 * @param size        size of buf in bytes
 * @param from_start  leave out what was left of the cursor when editing
 *                    began (a prompt), if RETURN is pressed on that row
 * @return            length of the text in buf
 */
static size_t edit_line(char *buf, size_t size, bool from_start) {
    sync_surface();
    uint32_t start_col = col, start_row = row;
    editing = true;
    update_cursor();

    for (;;) {
        int key = console_getkey();
        if (key == KEY_RETURN) {
            editing = false;
            return take_row(buf, size, from_start && row == start_row ? start_col : 0);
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
 * Lets the user edit a line on screen and returns the text of the row the
 * cursor is on when RETURN is pressed (see edit_line).
 *
 * @param buf   receives the row's text, trailing spaces stripped, NUL-terminated
 * @param size  size of buf in bytes
 * @return      length of the text in buf
 */
size_t console_read_line(char *buf, size_t size) {
    return edit_line(buf, size, false);
}

/**
 * Like console_read_line, but without the text left of the cursor (such as
 * a prompt printed just before), as the C64's INPUT does.
 *
 * @param buf   receives the text, trailing spaces stripped, NUL-terminated
 * @param size  size of buf in bytes
 * @return      length of the text in buf
 */
size_t console_read_input(char *buf, size_t size) {
    return edit_line(buf, size, true);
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
