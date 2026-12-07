/*
 * Reading text from files opened FOR INPUT (docs/basic.md, "Drives and
 * files"): LINE INPUT #'s lines and INPUT #'s values, read through the
 * file's buffer (files.c opens and closes the files).
 */
#include "basic/interpreter/runtime.h"

#define TEXT_CHUNK 256 /* bytes of a line gathered before making a string */

/* Text being read from a file: the string so far, and a chunk to add. */
typedef struct {
    char            chunk[TEXT_CHUNK];
    uint32_t        length;
    basic_string_t *done;
} text_t;

static basic_string_t *text_finish(interp_t *in, text_t *t, uint32_t line);

/**
 * Checks that a file is open for reading.
 *
 * @param in    the interpreter
 * @param f     the file
 * @param line  the program line, for the error
 */
static void check_reading(interp_t *in, const basic_file_t *f, uint32_t line) {
    if (!f->readable) {
        interp_raise(in, BASIC_ERR_BAD_FILE_MODE, line);
    }
}

/**
 * Looks at the next byte of a file without taking it, reading more into
 * its buffer when it runs out.
 *
 * @param in    the interpreter
 * @param f     the file
 * @param line  the program line, for errors
 * @return      the byte, or -1 at the end
 */
static int peek_byte(interp_t *in, basic_file_t *f, uint32_t line) {
    if (f->pending) {
        file_settle(in, f, line); /* a binary file's bytes to write go first */
    }
    if (f->next < f->buffered) {
        return f->buffer[f->next];
    }
    if (file_at_end(f)) {
        return -1;
    }

    int64_t got = in->io->read(in->io, f->handle, f->buffer, FILE_BUFFER);
    if (got < 0) {
        kernal_error(in, got, line);
    }
    f->buffered = (uint32_t)got;
    f->next     = 0;
    if (got == 0) {
        f->size = f->position; /* shorter than it said: the end is here */
        return -1;
    }
    return f->buffer[0];
}

/**
 * Takes the next byte of a file.
 *
 * @param in    the interpreter
 * @param f     the file
 * @param line  the program line, for errors
 * @return      the byte, or -1 at the end
 */
static int take_byte(interp_t *in, basic_file_t *f, uint32_t line) {
    int c = peek_byte(in, f, line);
    if (c >= 0) {
        f->next++;
        f->position++;
    }
    return c;
}

/**
 * Adds a character to text being read, moving full chunks into the
 * string so far.
 *
 * @param in    the interpreter
 * @param t     the text
 * @param c     the character
 * @param line  the program line, for errors
 */
static void text_add(interp_t *in, text_t *t, char c, uint32_t line) {
    if (t->length == TEXT_CHUNK) {
        t->done   = text_finish(in, t, line);
        t->length = 0;
    }
    t->chunk[t->length++] = c;
}

/**
 * The text read so far as a string.
 *
 * @param in    the interpreter
 * @param t     the text
 * @param line  the program line, for errors
 * @return      the string, with one user
 */
static basic_string_t *text_finish(interp_t *in, text_t *t, uint32_t line) {
    basic_string_t *piece = string_new(in->heap, t->chunk, t->length, line);
    if (!t->done) {
        return piece;
    }
    basic_string_t *whole = string_join(in->heap, t->done, piece, line);
    string_release(in->heap, t->done);
    string_release(in->heap, piece);
    t->done = NULL;
    return whole;
}

/**
 * Reads LINE INPUT #'s line: up to a line end (LF or CR LF), which is
 * taken but not kept.
 *
 * @param in    the interpreter
 * @param f     the file
 * @param line  the program line, for errors
 * @return      the line; raises END OF FILE at the end
 */
basic_string_t *file_read_line(interp_t *in, basic_file_t *f, uint32_t line) {
    check_reading(in, f, line);
    if (file_at_end(f)) {
        interp_raise(in, BASIC_ERR_END_OF_FILE, line);
    }

    text_t t = { .length = 0, .done = NULL };
    for (int c = take_byte(in, f, line); c >= 0 && c != '\n'; c = take_byte(in, f, line)) {
        if (c != '\r') {
            text_add(in, &t, (char)c, line);
        }
    }
    return text_finish(in, &t, line);
}

/**
 * Passes over blanks, and line ends too when asked, in a file.
 *
 * @param in         the interpreter
 * @param f          the file
 * @param line_ends  pass over CR and LF as well
 * @param line       the program line, for errors
 */
static void skip_blanks(interp_t *in, basic_file_t *f, bool line_ends, uint32_t line) {
    for (;;) {
        int  c     = peek_byte(in, f, line);
        bool blank = c == ' ' || c == '\t' || (line_ends && (c == '\r' || c == '\n'));
        if (!blank) {
            return;
        }
        take_byte(in, f, line);
    }
}

/**
 * Reads INPUT #'s next value: between quotes, or up to a comma or line
 * end, without the blanks around it. The comma or line end after it is
 * taken too.
 *
 * @param in    the interpreter
 * @param f     the file
 * @param line  the program line, for errors
 * @return      the value's text; raises END OF FILE at the end
 */
basic_string_t *file_read_field(interp_t *in, basic_file_t *f, uint32_t line) {
    check_reading(in, f, line);
    skip_blanks(in, f, true, line);
    int c = peek_byte(in, f, line);
    if (c < 0) {
        interp_raise(in, BASIC_ERR_END_OF_FILE, line);
    }

    /* Between quotes, or up to the comma with the blanks before it kept
     * for now and dropped below. */
    text_t t      = { .length = 0, .done = NULL };
    bool   quoted = c == '"';
    if (quoted) {
        take_byte(in, f, line);
    }
    uint32_t kept = 0; /* the length without trailing blanks, in this chunk */
    for (c = peek_byte(in, f, line); c >= 0; c = peek_byte(in, f, line)) {
        if (quoted ? c == '"' : (c == ',' || c == '\r' || c == '\n')) {
            break;
        }
        take_byte(in, f, line);
        text_add(in, &t, (char)c, line);
        kept = quoted || (c != ' ' && c != '\t') ? t.length : kept;
    }
    t.length = kept < t.length && !t.done ? kept : t.length;

    /* Past the closing quote and the separator. */
    if (quoted) {
        take_byte(in, f, line);
    }
    skip_blanks(in, f, false, line);
    c = peek_byte(in, f, line);
    if (c == ',' || c == '\r' || c == '\n') {
        take_byte(in, f, line);
        if (c == '\r' && peek_byte(in, f, line) == '\n') {
            take_byte(in, f, line);
        }
    }
    return text_finish(in, &t, line);
}
