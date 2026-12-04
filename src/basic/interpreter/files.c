/*
 * Files opened with OPEN (docs/basic.md, "Drives and files"). Drives are
 * read-only for now, so files open FOR INPUT only, and are read through a
 * buffer by INPUT # and LINE INPUT # (print.c). EOF, LOF and FREEFILE tell
 * about them; CLOSE closes them, and so does the end of a program.
 */
#include "basic/interpreter/runtime.h"

#define FILE_NUMBER_MAX 255
#define TEXT_CHUNK      256 /* bytes of a line gathered before making a string */

/* Text being read from a file: the string so far, and a chunk to add. */
typedef struct {
    char            chunk[TEXT_CHUNK];
    uint32_t        length;
    basic_string_t *done;
} text_t;

static basic_string_t *text_finish(interp_t *in, text_t *t, uint32_t line);

/**
 * The open file with a number.
 *
 * @param in      the interpreter
 * @param number  its number
 * @return        the file, or NULL if none is open with that number
 */
static basic_file_t *find(interp_t *in, int64_t number) {
    for (uint32_t i = 0; i < FILES_MAX; i++) {
        if (in->files[i].number != 0 && in->files[i].number == number) {
            return &in->files[i];
        }
    }
    return NULL;
}

/**
 * The open file a file number stands for.
 *
 * @param in      the interpreter
 * @param number  the number's expression
 * @return        the file; raises BAD FILE NUMBER if none is open with it
 */
basic_file_t *file_for(interp_t *in, const ast_node_t *number) {
    basic_file_t *f = find(in, eval_integer(in, number));
    if (!f) {
        interp_raise(in, BASIC_ERR_BAD_FILE_NUMBER, number->line);
    }
    return f;
}

/**
 * Closes a file.
 *
 * @param in  the interpreter
 * @param f   the file
 */
static void close_file(interp_t *in, basic_file_t *f) {
    in->io->close(in->io, f->handle);
    f->number = 0;
}

/**
 * Closes every file, DIR()'s search, and a file TYPE or DIR left open
 * when stopped (at the end of a program, CLR, NEW).
 *
 * @param in  the interpreter
 */
void interp_close_files(interp_t *in) {
    for (uint32_t i = 0; i < FILES_MAX; i++) {
        if (in->files[i].number != 0) {
            close_file(in, &in->files[i]);
        }
    }
    if (in->dir_handle > 0) {
        in->io->close(in->io, in->dir_handle);
        in->dir_handle = 0;
    }
}

/**
 * Runs OPEN name FOR INPUT AS #n.
 *
 * @param in    the interpreter
 * @param node  the OPEN
 */
void exec_open(interp_t *in, const ast_node_t *node) {
    char path[KERNAL_NAME_MAX + 1];
    eval_path(in, node->a, path);
    int64_t number = eval_integer(in, node->b);
    if (number < 1 || number > FILE_NUMBER_MAX) {
        interp_raise(in, BASIC_ERR_BAD_FILE_NUMBER, node->line);
    }
    if (find(in, number)) {
        interp_raise(in, BASIC_ERR_FILE_ALREADY_OPEN, node->line);
    }
    basic_file_t *f = in->files;
    while (f < in->files + FILES_MAX && f->number != 0) {
        f++;
    }
    if (f == in->files + FILES_MAX) {
        interp_raise(in, BASIC_ERR_TOO_MANY_FILES, node->line);
    }

    /* It must be a file; its size is for EOF and LOF. */
    kernal_file_info_t info;
    int64_t            r = in->io->stat(in->io, path, &info);
    if (r == 0 && (info.attributes & KERNAL_ATTR_DIRECTORY)) {
        r = KERNAL_ERR_IS_DIRECTORY;
    }
    int64_t handle = r < 0 ? r : in->io->open(in->io, path);
    if (handle < 0) {
        kernal_error(in, handle, node->line);
    }
    *f = (basic_file_t){ .number = (uint32_t)number, .handle = handle, .size = info.size };
}

/**
 * Runs CLOSE: the files named, or all of them. A number that is not open
 * is passed over.
 *
 * @param in    the interpreter
 * @param node  the CLOSE
 */
void exec_close(interp_t *in, const ast_node_t *node) {
    if (!node->a) {
        interp_close_files(in);
        return;
    }
    for (const ast_node_t *n = node->a; n; n = n->next) {
        basic_file_t *f = find(in, eval_integer(in, n));
        if (f) {
            close_file(in, f);
        }
    }
}

/**
 * Whether a file has been read to its end.
 *
 * @param f  the file
 * @return   true at the end
 */
static bool at_end(const basic_file_t *f) {
    return f->position >= f->size;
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
    if (f->next < f->buffered) {
        return f->buffer[f->next];
    }
    if (at_end(f)) {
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
 * @return      the line; raises INPUT PAST END OF FILE at the end
 */
basic_string_t *file_read_line(interp_t *in, basic_file_t *f, uint32_t line) {
    if (at_end(f)) {
        interp_raise(in, BASIC_ERR_INPUT_PAST_END_OF_FILE, line);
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
 * @return      the value's text; raises INPUT PAST END OF FILE at the end
 */
basic_string_t *file_read_field(interp_t *in, basic_file_t *f, uint32_t line) {
    skip_blanks(in, f, true, line);
    int c = peek_byte(in, f, line);
    if (c < 0) {
        interp_raise(in, BASIC_ERR_INPUT_PAST_END_OF_FILE, line);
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

/**
 * EOF(n), LOF(n) and FREEFILE.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      EOF: -1 at the end, else 0; LOF: the size in bytes;
 *              FREEFILE: the lowest number not open
 */
double file_function(interp_t *in, const ast_node_t *node) {
    if (node->op == TOK_FREEFILE) {
        int64_t n = 1;
        while (n <= FILE_NUMBER_MAX && find(in, n)) {
            n++;
        }
        return (double)n;
    }
    const basic_file_t *f = file_for(in, node->a);
    if (node->op == TOK_LOF) {
        return (double)f->size;
    }
    return at_end(f) ? -1 : 0;
}
