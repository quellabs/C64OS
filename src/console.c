#include "console.h"
#include "keyboard.h"
#include "video.h"

static uint32_t col, row;
static uint8_t  attr;

static void update_cursor(void)
{
    video_set_cursor(col, row, true);
}

static void newline(void)
{
    col = 0;
    if (++row >= video_info()->rows) {
        video_scroll_up(attr);
        row = video_info()->rows - 1;
    }
}

void console_init(uint8_t fg, uint8_t bg)
{
    attr = ATTR(fg, bg);
    col = row = 0;
}

void console_set_color(uint8_t fg, uint8_t bg)
{
    attr = ATTR(fg, bg);
}

void console_clear(void)
{
    video_clear(attr);
    col = row = 0;
    update_cursor();
}

static void put_raw(char c)
{
    switch (c) {
    case '\n':
        newline();
        break;
    case '\r':
        col = 0;
        break;
    default:
        video_put(col, row, (uint8_t)c, attr);
        if (++col >= video_info()->cols)
            newline();
        break;
    }
}

void console_putc(char c)
{
    put_raw(c);
    update_cursor();
}

void console_puts(const char *s)
{
    while (*s)
        put_raw(*s++);
    update_cursor();
}

void console_put_uint(uint64_t value)
{
    char buf[21];
    int  i = sizeof buf - 1;
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    console_puts(&buf[i]);
}

/* Deletes the character left of the cursor, pulling the rest of the row left. */
static void delete_left(void)
{
    uint32_t cols = video_info()->cols;
    if (col == 0)
        return;
    col--;
    for (uint32_t c = col; c + 1 < cols; c++)
        video_put(c, row, video_get_char(c + 1, row), video_get_attr(c + 1, row));
    video_put(cols - 1, row, ' ', attr);
}

size_t console_read_line(char *buf, size_t size)
{
    const video_info_t *vi = video_info();

    for (;;) {
        int key = keyboard_getkey();

        switch (key) {
        case KEY_RETURN: {
            size_t len = 0;
            for (uint32_t c = 0; c < vi->cols && len + 1 < size; c++)
                buf[len++] = (char)video_get_char(c, row);
            while (len > 0 && buf[len - 1] == ' ')
                len--;
            buf[len] = '\0';
            newline();
            update_cursor();
            return len;
        }
        case KEY_BACKSPACE:
            delete_left();
            break;
        case KEY_LEFT:
            if (col > 0)
                col--;
            else if (row > 0)
                col = vi->cols - 1, row--;
            break;
        case KEY_RIGHT:
            if (++col >= vi->cols) {
                col = 0;
                if (row + 1 < vi->rows)
                    row++;
                else
                    col = vi->cols - 1;
            }
            break;
        case KEY_UP:
            if (row > 0)
                row--;
            break;
        case KEY_DOWN:
            if (row + 1 < vi->rows)
                row++;
            else
                video_scroll_up(attr);
            break;
        case KEY_HOME:
            col = 0;
            break;
        case KEY_CLEAR:     /* ESC clears the screen, like SHIFT+CLR/HOME */
            console_clear();
            break;
        default:
            if (key >= 0x20 && key < 0x7F)
                put_raw((char)key);
            break;
        }
        update_cursor();
    }
}
