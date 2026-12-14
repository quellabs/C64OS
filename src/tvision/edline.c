/*
 * Lines and columns in an editor's text (TEditor's lineStart, lineEnd,
 * nextLine, prevLine, charPos and charPtr). A line runs up to its LF;
 * columns are screen columns, a tab reaching to the next multiple of the
 * tab width. TV_NO_POS stands for "no such line".
 */
#include "tvision/tvision.h"

/**
 * The start of the line a position is in.
 *
 * @param b    the text
 * @param pos  the position
 * @return     the line's first byte
 */
size_t tv_line_start(const tv_edit_buffer_t *b, size_t pos) {
    while (pos > 0 && tv_buf_at(b, pos - 1) != '\n') {
        pos--;
    }
    return pos;
}

/**
 * The end of the line a position is in.
 *
 * @param b    the text
 * @param pos  the position
 * @return     the position of its LF, or the text's end
 */
size_t tv_line_end(const tv_edit_buffer_t *b, size_t pos) {
    size_t length = tv_buf_length(b);
    while (pos < length && tv_buf_at(b, pos) != '\n') {
        pos++;
    }
    return pos;
}

/**
 * The start of the next line.
 *
 * @param b    the text
 * @param pos  a position in a line
 * @return     the next line's start, or TV_NO_POS after the last line
 */
size_t tv_next_line(const tv_edit_buffer_t *b, size_t pos) {
    size_t end = tv_line_end(b, pos);
    return end < tv_buf_length(b) ? end + 1 : TV_NO_POS;
}

/**
 * The start of the line before.
 *
 * @param b    the text
 * @param pos  a position in a line
 * @return     the line before's start, or TV_NO_POS on the first line
 */
size_t tv_prev_line(const tv_edit_buffer_t *b, size_t pos) {
    size_t start = tv_line_start(b, pos);
    return start > 0 ? tv_line_start(b, start - 1) : TV_NO_POS;
}

/**
 * Moves a line start up or down by some lines, stopping at the first or
 * last line (TEditor::lineMove).
 *
 * @param b      the text
 * @param line   a line's start
 * @param count  lines down, negative for up
 * @return       the line's start it gets to
 */
size_t tv_line_move(const tv_edit_buffer_t *b, size_t line, long count) {
    for (; count < 0; count++) {
        size_t prev = tv_prev_line(b, line);
        if (prev == TV_NO_POS) {
            break;
        }
        line = prev;
    }
    for (; count > 0; count--) {
        size_t next = tv_next_line(b, line);
        if (next == TV_NO_POS) {
            break;
        }
        line = next;
    }
    return line;
}

/**
 * The column after a character.
 *
 * @param col  the column it is in
 * @param c    the character
 * @param tab  the tab width
 * @return     the next column
 */
size_t tv_next_column(size_t col, char c, size_t tab) {
    return c == '\t' ? (col / tab + 1) * tab : col + 1;
}

/**
 * The screen column of a position (TEditor::charPos).
 *
 * @param b    the text
 * @param pos  the position
 * @param tab  the tab width
 * @return     its column, from 0
 */
size_t tv_column(const tv_edit_buffer_t *b, size_t pos, size_t tab) {
    size_t col = 0;
    for (size_t i = tv_line_start(b, pos); i < pos; i++) {
        col = tv_next_column(col, tv_buf_at(b, i), tab);
    }
    return col;
}

/**
 * The position at a column of a line, or the line's end if it is shorter
 * (TEditor::charPtr). A column inside a tab gives the tab.
 *
 * @param b     the text
 * @param line  the line's start
 * @param col   the column
 * @param tab   the tab width
 * @return      the position
 */
size_t tv_at_column(const tv_edit_buffer_t *b, size_t line, size_t col, size_t tab) {
    size_t length = tv_buf_length(b);
    size_t pos = line, at = 0;
    while (pos < length && tv_buf_at(b, pos) != '\n') {
        size_t next = tv_next_column(at, tv_buf_at(b, pos), tab);
        if (next > col) {
            break;
        }
        at = next;
        pos++;
    }
    return pos;
}

/**
 * How many line ends there are between two positions.
 *
 * @param b     the text
 * @param from  the first position
 * @param to    the position after the last
 * @return      the number of LFs in [from, to)
 */
size_t tv_lines_between(const tv_edit_buffer_t *b, size_t from, size_t to) {
    size_t lines = 0;
    for (size_t i = from; i < to; i++) {
        lines += tv_buf_at(b, i) == '\n';
    }
    return lines;
}

/**
 * How many spaces and tabs a line starts with.
 *
 * @param b     the text
 * @param line  the line's start
 * @return      their number
 */
size_t tv_line_indent(const tv_edit_buffer_t *b, size_t line) {
    size_t length = tv_buf_length(b);
    size_t n      = 0;
    while (line + n < length && (tv_buf_at(b, line + n) == ' ' || tv_buf_at(b, line + n) == '\t')) {
        n++;
    }
    return n;
}
