/*
 * The preprocessor (preprocessor.h): reading a file line by line, and the
 * text it writes.
 */
#include "basic/preprocessor/pp.h"
#include "lib/lib.h"

/**
 * Sets up a preprocessor, without macros but FreeBASIC's own.
 *
 * @param pp      the preprocessor
 * @param errors  where errors are raised to
 * @param io      for #PRINT and the clock; may be NULL
 * @param out     where the text goes
 * @param room    the room there
 */
void pp_init(preprocessor_t *pp, basic_error_t *errors, basic_io_t *io, char *out, uint64_t room) {
    pp->errors           = errors;
    pp->io               = io;
    pp->out              = out;
    pp->used             = 0;
    pp->limit            = room;
    pp->include          = NULL;
    pp->owner            = NULL;
    pp->macro_count      = 0;
    pp->undefined        = 0;
    pp->unique_count     = 0;
    pp->unique_next      = 0;
    pp->unique_text_used = 0;
    pp->file_bi          = false;
    pp->depth            = 0;
    pp->expanding        = 0;
    pp->unmarked         = 0;
    pp->pending_end      = 0;
    memset(pp->buckets, 0, sizeof pp->buckets);
    memset(pp->included, 0, sizeof pp->included);
    memset(pp->once, 0, sizeof pp->once);
    pp_define_builtins(pp);
}

/**
 * Preprocesses a program, from its own file: the text is pp->out, as long
 * as pp->used. Checked again after an error, it stops where the error was
 * found the first time (pp_raise).
 *
 * @param pp      the preprocessor
 * @param source  the program's file
 */
void pp_program(preprocessor_t *pp, const pp_source_t *source) {
    if (basic_setjmp(&pp->stop) != 0) {
        return;
    }
    pp_run_file(pp, source);
}

/**
 * Takes room at the top of the free room, for good: for the text of a
 * file #INCLUDE names.
 *
 * @param pp    the preprocessor
 * @param size  how much
 * @param line  the line it is for, for an error
 * @return      the room
 */
char *pp_reserve(preprocessor_t *pp, uint64_t size, uint32_t line) {
    if (size > pp->limit - pp->used) {
        pp_raise(pp, BASIC_ERR_OUT_OF_MEMORY, line);
    }
    pp->limit -= size;
    return pp->out + pp->limit;
}

/**
 * Raises an error found while preprocessing, at the place in the text it
 * got to; checked again, stops there instead (pp_program).
 *
 * @param pp    the preprocessor
 * @param code  the error
 * @param line  its line
 */
__attribute__((noreturn)) void pp_raise(preprocessor_t *pp, basic_error_code_t code,
                                        uint32_t line) {
    if (pp->errors->halt) {
        basic_longjmp(&pp->stop, 1);
    }
    pp->errors->position     = pp->out + pp->used;
    pp->errors->preprocessed = pp->errors->position;
    basic_raise(pp->errors, code, line);
}

/**
 * Writes text.
 *
 * @param pp      the preprocessor
 * @param text    the text
 * @param length  its length
 */
void pp_put(preprocessor_t *pp, const char *text, uint32_t length) {
    if (length > pp->limit - pp->used) {
        pp_raise(pp, BASIC_ERR_OUT_OF_MEMORY, pp->line);
    }
    memcpy(pp->out + pp->used, text, length);
    pp->used += length;
}

/**
 * Writes one character.
 *
 * @param pp  the preprocessor
 * @param c   the character
 */
void pp_put_char(preprocessor_t *pp, char c) {
    pp_put(pp, &c, 1);
}

/**
 * Writes a whole number in decimal.
 *
 * @param pp  the preprocessor
 * @param n   the number
 */
void pp_put_number(preprocessor_t *pp, int64_t n) {
    char     text[24];
    uint32_t count = 0;
    uint64_t u     = n < 0 ? 0 - (uint64_t)n : (uint64_t)n;
    do {
        text[count++] = (char)('0' + u % 10);
        u /= 10;
    } while (u > 0);
    if (n < 0) {
        pp_put_char(pp, '-');
    }
    while (count > 0) {
        pp_put_char(pp, text[--count]);
    }
}

/**
 * Moves what was written since a place to the top of the free room, to
 * read it again from there while writing goes on: a macro's text, put
 * together.
 *
 * @param pp      the preprocessor
 * @param from    where it starts in the text written
 * @param length  gets its length
 * @return        where it is now
 */
char *pp_hold(preprocessor_t *pp, uint64_t from, uint32_t *length) {
    uint64_t n = pp->used - from;
    if (n > pp->limit - pp->used) {
        pp_raise(pp, BASIC_ERR_OUT_OF_MEMORY, pp->line);
    }
    pp->limit -= n;
    memmove(pp->out + pp->limit, pp->out + from, n);
    if (pp->pending_end > from) {
        pp->pending_end = 0; /* a name left as it is was moved: it ends nothing written */
    }
    pp->used = from;
    *length  = (uint32_t)n;
    return pp->out + pp->limit;
}

/**
 * Gives back the room of the text held last (pp_hold).
 *
 * @param pp      the preprocessor
 * @param length  its length
 */
void pp_release(preprocessor_t *pp, uint32_t length) {
    pp->limit += length;
}

/**
 * Whether the lines a file is at are read: no #IF around them leaves them
 * out.
 *
 * @param f  the file
 * @return   true if they are
 */
bool pp_active(const pp_file_t *f) {
    return f->depth == 0 || f->levels[f->depth - 1].active;
}

/**
 * Writes a mark that gives the next line's number (BASIC_LINE).
 *
 * @param pp    the preprocessor
 * @param line  the number
 */
static void put_mark(preprocessor_t *pp, uint32_t line) {
    pp_put_char(pp, PP_MARK);
    pp_put_char(pp, 'L');
    pp_put_number(pp, line);
    pp_put_char(pp, ';');
}

/**
 * Reads one line of a file: a directive, a line an #IF leaves out, or a
 * line written with its macros replaced.
 *
 * @param pp  the preprocessor
 * @param f   the file, at the line's start
 */
static void read_line(preprocessor_t *pp, pp_file_t *f) {
    const char *text = f->source->text;
    uint32_t    end  = f->source->length;
    if (f->mark) {
        put_mark(pp, f->mark);
        f->mark = 0;
    }

    /* A directive starts with "#", first on its line. */
    uint32_t at = f->pos;
    while (at < end && (text[at] == ' ' || text[at] == '\t' || text[at] == '\r')) {
        at++;
    }
    if (at < end && text[at] == '#') {
        f->pos = at;
        pp_directive(pp, f);
    } else if (!pp_active(f)) {
        f->pos = pp_skip_line(pp, text, f->pos, end);
    } else {
        f->pos = pp_line(pp, text, f->pos, end);
    }
}

/**
 * Preprocesses a file: the program's, or one #INCLUDE names, at that
 * place. An #IF must end in the file it is in (EXPECTED '#ENDIF', at its
 * end, as fbc says).
 *
 * @param pp      the preprocessor
 * @param source  the file
 */
void pp_run_file(preprocessor_t *pp, const pp_source_t *source) {
    static pp_file_t files[PP_INCLUDES_MAX];
    if (pp->depth == PP_INCLUDES_MAX) {
        pp_raise(pp, BASIC_ERR_RECURSION_TOO_DEEP, pp->line);
    }
    const pp_source_t *outer      = pp->source;
    uint32_t           outer_line = pp->line;
    pp_file_t         *f          = &files[pp->depth++];
    *f         = (pp_file_t){ .source = source, .mark = BASIC_LINE(source->index, 1) };
    pp->source = source;
    pp->line   = f->mark;
    pp->included[source->index]++;
    if (source->file_bi) {
        pp_put(pp, (char[]){ PP_MARK, 'B' }, 2);
        pp->file_bi = true;
    }

    while (f->pos < source->length) {
        read_line(pp, f);
    }
    if (f->depth > 0) {
        pp_raise(pp, BASIC_ERR_EXPECTED_PP_ENDIF, pp->line);
    }

    /* An included file's last line ends before the next file's text. */
    if (outer && source->length > 0 && source->text[source->length - 1] != '\n') {
        pp_put_char(pp, '\n');
    }
    pp->depth--;
    pp->source = outer;
    pp->line   = outer_line;
}
