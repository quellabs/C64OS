/*
 * Lines and columns in the text. A line runs up to its LF; the last line
 * has none. Lines are found by scanning, which is fast enough for the text
 * files the editor is for.
 */
#include "edit.h"

/**
 * Where the line holding a position starts.
 *
 * @param b    the text
 * @param pos  the position
 * @return     the line's first position
 */
size_t text_line_start(const buffer_t *b, size_t pos) {
    while (pos > 0 && buffer_at(b, pos - 1) != '\n') {
        pos--;
    }
    return pos;
}

/**
 * Where the line holding a position ends.
 *
 * @param b    the text
 * @param pos  the position
 * @return     the position of the line's LF, or the end of the text
 */
size_t text_line_end(const buffer_t *b, size_t pos) {
    size_t length = buffer_length(b);
    while (pos < length && buffer_at(b, pos) != '\n') {
        pos++;
    }
    return pos;
}

/**
 * The start of the line after the one holding a position.
 *
 * @param b    the text
 * @param pos  the position
 * @return     the next line's start, or NO_POSITION on the last line
 */
size_t text_next_line(const buffer_t *b, size_t pos) {
    size_t end = text_line_end(b, pos);
    return end < buffer_length(b) ? end + 1 : NO_POSITION;
}

/**
 * The start of the line before the one holding a position.
 *
 * @param b    the text
 * @param pos  the position
 * @return     the previous line's start, or NO_POSITION on the first line
 */
size_t text_prev_line(const buffer_t *b, size_t pos) {
    size_t start = text_line_start(b, pos);
    return start > 0 ? text_line_start(b, start - 1) : NO_POSITION;
}

/**
 * The column a byte would take after another column: a tab goes on to the
 * next tab stop, anything else takes one column.
 *
 * @param col  the column before it
 * @param c    the byte
 * @return     the column after it
 */
static size_t advance(size_t col, char c) {
    return c == '\t' ? (col / TAB_WIDTH + 1) * TAB_WIDTH : col + 1;
}

/**
 * The screen column of a position in its line.
 *
 * @param b    the text
 * @param pos  the position
 * @return     the column, from 0
 */
size_t text_column(const buffer_t *b, size_t pos) {
    size_t col = 0;
    for (size_t i = text_line_start(b, pos); i < pos; i++) {
        col = advance(col, buffer_at(b, i));
    }
    return col;
}

/**
 * The position in a line closest to a column, not past the line's end.
 *
 * @param b     the text
 * @param line  the line's start
 * @param col   the column wanted
 * @return      the last position whose column is at most col
 */
size_t text_at_column(const buffer_t *b, size_t line, size_t col) {
    size_t length = buffer_length(b);
    size_t pos    = line;
    size_t at     = 0;

    while (pos < length && buffer_at(b, pos) != '\n') {
        size_t next = advance(at, buffer_at(b, pos));
        if (next > col) {
            break;
        }
        at = next;
        pos++;
    }
    return pos;
}

/**
 * The number of the line holding a position.
 *
 * @param b    the text
 * @param pos  the position
 * @return     the line number, from 1
 */
size_t text_line_number(const buffer_t *b, size_t pos) {
    return text_lines_between(b, 0, pos) + 1;
}

/**
 * How many line ends lie between two positions.
 *
 * @param b     the text
 * @param from  the first position
 * @param to    the position to stop at, not before from
 * @return      the number of LFs in [from, to)
 */
size_t text_lines_between(const buffer_t *b, size_t from, size_t to) {
    size_t lines = 0;
    for (size_t i = from; i < to; i++) {
        if (buffer_at(b, i) == '\n') {
            lines++;
        }
    }
    return lines;
}

/**
 * How many spaces and tabs a line starts with.
 *
 * @param b     the text
 * @param line  the line's start
 * @return      the number of those bytes
 */
size_t text_indent(const buffer_t *b, size_t line) {
    size_t length = buffer_length(b);
    size_t n      = 0;
    while (line + n < length && (buffer_at(b, line + n) == ' ' || buffer_at(b, line + n) == '\t')) {
        n++;
    }
    return n;
}
