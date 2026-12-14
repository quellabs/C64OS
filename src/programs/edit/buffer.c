/*
 * The text in a gap buffer: one block of memory with a hole (the gap) at the
 * place of the last change, so typing at one place moves no text. Moving to
 * another place moves the gap there.
 *
 * The block comes from Turbo Vision's heap (tv_alloc), which the views
 * share; when it is full, a bigger one takes the text over.
 */
#include "edit.h"
#include "lib/lib.h"
#include "tvision/tvision.h"

#define INITIAL_CAPACITY (64 * 1024)

/**
 * Sets up an empty buffer.
 *
 * @param b  the buffer
 * @return   false if there is no memory for it
 */
bool buffer_init(buffer_t *b) {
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
 * Empties the buffer; it keeps its memory.
 *
 * @param b  the buffer
 */
void buffer_clear(buffer_t *b) {
    b->gap_start = 0;
    b->gap_end   = b->capacity;
}

/**
 * How many bytes of text the buffer holds.
 *
 * @param b  the buffer
 * @return   the length
 */
size_t buffer_length(const buffer_t *b) {
    return b->capacity - (b->gap_end - b->gap_start);
}

/**
 * The byte at a position.
 *
 * @param b    the buffer
 * @param pos  the position, below buffer_length
 * @return     the byte
 */
char buffer_at(const buffer_t *b, size_t pos) {
    return pos < b->gap_start ? b->data[pos] : b->data[pos + (b->gap_end - b->gap_start)];
}

/**
 * Makes sure the gap holds at least some bytes, growing the block if not.
 *
 * @param b           the buffer
 * @param free_bytes  how many bytes must fit
 * @return            false if there is no memory for that
 */
bool buffer_reserve(buffer_t *b, size_t free_bytes) {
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
 * @param pos  the position, at most buffer_length
 */
static void move_gap(buffer_t *b, size_t pos) {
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
 * @param pos  the position, at most buffer_length
 * @param s    the bytes
 * @param n    how many
 * @return     false if there is no memory for them
 */
bool buffer_insert(buffer_t *b, size_t pos, const char *s, size_t n) {
    if (!buffer_reserve(b, n)) {
        return false;
    }
    move_gap(b, pos);
    memcpy(b->data + b->gap_start, s, n);
    b->gap_start += n;
    return true;
}

/**
 * Deletes bytes from a position on.
 *
 * @param b    the buffer
 * @param pos  the first byte to delete
 * @param n    how many; cut short at the end of the text
 */
void buffer_delete(buffer_t *b, size_t pos, size_t n) {
    size_t length = buffer_length(b);
    if (pos >= length) {
        return;
    }
    if (n > length - pos) {
        n = length - pos;
    }
    move_gap(b, pos);
    b->gap_end += n;
}

/**
 * Empties the buffer and hands out room to read a file straight into.
 *
 * @param b     the buffer
 * @param size  how many bytes will be written there
 * @return      where to write them, or NULL if there is no memory
 */
char *buffer_fill_begin(buffer_t *b, size_t size) {
    buffer_clear(b);
    if (!buffer_reserve(b, size)) {
        return NULL;
    }
    return b->data;
}

/**
 * Takes the bytes written after buffer_fill_begin as the text.
 *
 * @param b     the buffer
 * @param size  how many bytes were written, at most what was asked for
 */
void buffer_fill_end(buffer_t *b, size_t size) {
    b->gap_start = size;
}

/**
 * The text as the two runs of bytes on either side of the gap, for writing
 * it out.
 *
 * @param b           the buffer
 * @param first       receives the start of the text before the gap
 * @param first_len   receives its length
 * @param second      receives the start of the text after the gap
 * @param second_len  receives its length
 */
void buffer_halves(const buffer_t *b, const char **first, size_t *first_len, const char **second,
                   size_t *second_len) {
    *first      = b->data;
    *first_len  = b->gap_start;
    *second     = b->data + b->gap_end;
    *second_len = b->capacity - b->gap_end;
}
