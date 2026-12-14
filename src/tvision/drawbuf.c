/*
 * Draw buffers (TDrawBuffer): a row of cells a view fills and then writes
 * with tv_write_line. Writing past the buffer's end does nothing.
 *
 * Texts with shortcuts mark them with tildes: "~F~ile" shows "File" with
 * F in the highlight colour, and ALT+F chooses it (tv_hot_key).
 */
#include "tvision/tvision.h"

/**
 * Sets one cell of a buffer, if it is inside it.
 *
 * @param b       the buffer
 * @param indent  the cell
 * @param c       the character
 * @param color   its colours
 */
static void set_cell(tv_draw_buffer_t *b, int indent, char c, tv_color_t color) {
    if (indent >= 0 && indent < TV_MAX_VIEW_WIDTH) {
        b->cells[indent] = (tv_cell_t){ (uint8_t)c, color.fg, color.bg, 0 };
    }
}

/**
 * Fills cells with one character.
 *
 * @param b       the buffer
 * @param indent  the first cell
 * @param c       the character
 * @param color   its colours
 * @param count   how many cells
 */
void tv_move_char(tv_draw_buffer_t *b, int indent, char c, tv_color_t color, int count) {
    for (int i = 0; i < count; i++) {
        set_cell(b, indent + i, c, color);
    }
}

/**
 * Writes a text.
 *
 * @param b       the buffer
 * @param indent  its first cell
 * @param s       the text
 * @param color   its colours
 * @return        how many cells it took
 */
int tv_move_str(tv_draw_buffer_t *b, int indent, const char *s, tv_color_t color) {
    int n = 0;
    for (; s[n]; n++) {
        set_cell(b, indent + n, s[n], color);
    }
    return n;
}

/**
 * Writes a text with tildes, which switch between the two colours and take
 * no cell.
 *
 * @param b          the buffer
 * @param indent     its first cell
 * @param s          the text
 * @param normal     the colours outside tildes
 * @param highlight  the colours between them
 * @return           how many cells it took
 */
int tv_move_cstr(tv_draw_buffer_t *b, int indent, const char *s, tv_color_t normal,
                 tv_color_t highlight) {
    bool on = false;
    int  n  = 0;
    for (; *s; s++) {
        if (*s == '~') {
            on = !on;
        } else {
            set_cell(b, indent + n++, *s, on ? highlight : normal);
        }
    }
    return n;
}

/**
 * Copies cells into a buffer.
 *
 * @param b       the buffer
 * @param indent  the first cell
 * @param src     the cells
 * @param count   how many
 */
void tv_move_buf(tv_draw_buffer_t *b, int indent, const tv_cell_t *src, int count) {
    for (int i = 0; i < count; i++) {
        if (indent + i >= 0 && indent + i < TV_MAX_VIEW_WIDTH) {
            b->cells[indent + i] = src[i];
        }
    }
}

/**
 * Sets one cell's character, keeping its colours.
 *
 * @param b       the buffer
 * @param indent  the cell
 * @param c       the character
 */
void tv_put_char(tv_draw_buffer_t *b, int indent, char c) {
    if (indent >= 0 && indent < TV_MAX_VIEW_WIDTH) {
        b->cells[indent].ch = (uint8_t)c;
    }
}

/**
 * Sets one cell's colours, keeping its character.
 *
 * @param b       the buffer
 * @param indent  the cell
 * @param color   the colours
 */
void tv_put_color(tv_draw_buffer_t *b, int indent, tv_color_t color) {
    if (indent >= 0 && indent < TV_MAX_VIEW_WIDTH) {
        b->cells[indent].fg = color.fg;
        b->cells[indent].bg = color.bg;
    }
}

/**
 * How many cells a text with tildes takes.
 *
 * @param s  the text
 * @return   its length without the tildes
 */
size_t tv_cstr_len(const char *s) {
    size_t n = 0;
    for (; *s; s++) {
        n += *s != '~';
    }
    return n;
}

/**
 * The shortcut of a text with tildes: the first character between them.
 *
 * @param s  the text
 * @return   that character in upper case, or 0 if there is none
 */
char tv_hot_key(const char *s) {
    for (; *s; s++) {
        if (*s == '~' && s[1] && s[1] != '~') {
            char c = s[1];
            return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
        }
    }
    return 0;
}
