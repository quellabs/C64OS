/*
 * The editor's text (TEditor's buffer): a gap buffer on the heap. The text
 * is data[0 .. gap_start) followed by data[gap_end .. capacity); an insert
 * or delete moves the gap to where it happens, so typing costs little.
 * Positions are byte offsets into the text, which keeps LF line ends.
 * Besides the buffer, the lines and columns in it: columns are screen
 * columns, with a tab up to the next multiple of the tab width.
 */
#include "tvision/tvision.h"
#include "lib/lib.h"

#define INITIAL_CAPACITY (64 * 1024)

/**
 * Makes an empty buffer.
 *
 * @param b  the buffer
 * @return   false without memory
 */
bool tv_buf_init(tv_edit_buffer_t *b) {
    b->data = tv_alloc(INITIAL_CAPACITY);
    if (!b->data) {
        return false;
    }
    b->capacity  = INITIAL_CAPACITY;
    b->gap_start = 0;
    b->gap_end   = INITIAL_CAPACITY;
    return true;
}

/**
 * Empties the buffer; its memory stays.
 *
 * @param b  the buffer
 */
void tv_buf_clear(tv_edit_buffer_t *b) {
    b->gap_start = 0;
    b->gap_end   = b->capacity;
}

/**
 * The text's length.
 *
 * @param b  the buffer
 * @return   bytes
 */
size_t tv_buf_length(const tv_edit_buffer_t *b) {
    return b->capacity - (b->gap_end - b->gap_start);
}

/**
 * The byte at a position.
 *
 * @param b    the buffer
 * @param pos  the position, below the length
 * @return     the byte
 */
char tv_buf_at(const tv_edit_buffer_t *b, size_t pos) {
    return pos < b->gap_start ? b->data[pos] : b->data[pos + (b->gap_end - b->gap_start)];
}

/**
 * Makes room for at least some bytes more, growing the buffer if needed.
 *
 * @param b           the buffer
 * @param free_bytes  how many bytes must fit in the gap
 * @return            false without memory (the buffer is as it was)
 */
static bool reserve(tv_edit_buffer_t *b, size_t free_bytes) {
    if (b->gap_end - b->gap_start >= free_bytes) {
        return true;
    }

    /* Grow by at least half again, so typing does not grow it each time. */
    size_t extra = free_bytes + b->capacity / 2;
    char  *data  = tv_alloc(b->capacity + extra);
    if (!data) {
        return false;
    }

    /* The text before the gap stays at the start, the text after it moves
     * to the new end; the gap widens. */
    size_t tail = b->capacity - b->gap_end;
    memcpy(data, b->data, b->gap_start);
    memcpy(data + b->gap_end + extra, b->data + b->gap_end, tail);
    tv_free(b->data);
    b->data = data;
    b->gap_end += extra;
    b->capacity += extra;
    return true;
}

/**
 * Moves the gap so that it starts at a position.
 *
 * @param b    the buffer
 * @param pos  the position
 */
static void move_gap(tv_edit_buffer_t *b, size_t pos) {
    size_t gap = b->gap_end - b->gap_start;
    if (pos < b->gap_start) {
        /* Text between pos and the gap moves up behind it. */
        memmove(b->data + pos + gap, b->data + pos, b->gap_start - pos);
    } else if (pos > b->gap_start) {
        /* Text after the gap, up to pos, moves down in front of it. */
        memmove(b->data + b->gap_start, b->data + b->gap_end, pos - b->gap_start);
    }
    b->gap_start = pos;
    b->gap_end   = pos + gap;
}

/**
 * Inserts bytes at a position.
 *
 * @param b    the buffer
 * @param pos  the position, at most the length
 * @param s    the bytes
 * @param n    how many
 * @return     false without memory
 */
bool tv_buf_insert(tv_edit_buffer_t *b, size_t pos, const char *s, size_t n) {
    if (!reserve(b, n)) {
        return false;
    }
    move_gap(b, pos);
    memcpy(b->data + b->gap_start, s, n);
    b->gap_start += n;
    return true;
}

/**
 * Deletes bytes from a position, no further than the end.
 *
 * @param b    the buffer
 * @param pos  the position
 * @param n    how many
 */
void tv_buf_delete(tv_edit_buffer_t *b, size_t pos, size_t n) {
    size_t length = tv_buf_length(b);
    if (pos >= length) {
        return;
    }
    n = n > length - pos ? length - pos : n;
    move_gap(b, pos);
    b->gap_end += n;
}

/**
 * Copies bytes out of the text.
 *
 * @param b    the buffer
 * @param pos  the first
 * @param n    how many, within the text
 * @param out  where to
 */
void tv_buf_copy(const tv_edit_buffer_t *b, size_t pos, size_t n, char *out) {
    for (size_t i = 0; i < n; i++) {
        out[i] = tv_buf_at(b, pos + i);
    }
}

/**
 * Empties the buffer and gives room for a text to be put straight in, as
 * a file is read (TFileEditor::loadFile). tv_buf_fill_end says how much
 * was put.
 *
 * @param b     the buffer
 * @param size  the room needed
 * @return      where to put the text, or NULL without memory
 */
char *tv_buf_fill_begin(tv_edit_buffer_t *b, size_t size) {
    tv_buf_clear(b);
    return reserve(b, size) ? b->data : NULL;
}

/**
 * Ends tv_buf_fill_begin: the text is that many bytes.
 *
 * @param b     the buffer
 * @param size  the bytes put
 */
void tv_buf_fill_end(tv_edit_buffer_t *b, size_t size) {
    b->gap_start = size;
}

/**
 * The text in its two runs, before and after the gap, as for writing it
 * to a file.
 *
 * @param b           the buffer
 * @param first       receives the first run
 * @param first_len   its length
 * @param second      receives the second run
 * @param second_len  its length
 */
void tv_buf_halves(const tv_edit_buffer_t *b, const char **first, size_t *first_len,
                   const char **second, size_t *second_len) {
    *first      = b->data;
    *first_len  = b->gap_start;
    *second     = b->data + b->gap_end;
    *second_len = b->capacity - b->gap_end;
}
