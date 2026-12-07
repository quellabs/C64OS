/*
 * Files FOR BINARY and FOR RANDOM (docs/basic.md, "Binary and random
 * files"): GET # reads bytes into a variable, PUT # writes a value's bytes,
 * SEEK # moves the position, and LOC() and SEEK() tell where it is. A
 * RANDOM file is read and written in records of its LEN; positions count
 * from 1, in bytes for the others and in records for it. The text
 * statements share the file's buffer (files.c): file_settle empties it
 * before a GET, PUT or SEEK, so that the drive's position is the file's.
 */
#include "basic/interpreter/runtime.h"
#include "basic/visitors/visitors.h"
#include "lib/lib.h"

#define ZEROS 256 /* bytes of zeros written at a time to fill a gap */

/* The bytes GET fills or PUT writes, and what they are. */
typedef struct {
    uint8_t        *at;
    uint64_t        bytes;
    const symbol_t *sym;   /* the variable, array or field, for its STRINGs; NULL if none */
    uint64_t        count; /* how many values of sym's type there are */
} span_t;

/**
 * Empties a file's buffer, so that the drive's position is the file's:
 * bytes waiting to be written go out, bytes read ahead are dropped. Then
 * the drive is put at the position, or at the end if the position lies
 * past it (file_place fills the gap when something is written there).
 *
 * @param in    the interpreter
 * @param f     the file
 * @param line  the program line, for errors
 */
void file_settle(interp_t *in, basic_file_t *f, uint32_t line) {
    int64_t r = file_flush(in, f);
    if (r < 0) {
        kernal_error(in, r, line);
    }
    f->buffered = 0;
    f->next     = 0;

    uint64_t to = f->position < f->size ? f->position : f->size;
    r           = in->io->seek(in->io, f->handle, to);
    if (r < 0) {
        kernal_error(in, r, line);
    }
}

/**
 * Makes ready to write at a file's position: the buffer emptied
 * (file_settle), and a position past the end reached by writing zeros up
 * to it, as fbc fills the gap.
 *
 * @param in    the interpreter
 * @param f     the file
 * @param line  the program line, for errors
 */
void file_place(interp_t *in, basic_file_t *f, uint32_t line) {
    static const uint8_t zeros[ZEROS];
    file_settle(in, f, line);
    while (f->size < f->position) {
        uint64_t gap = f->position - f->size;
        int64_t  r   = in->io->write_file(in->io, f->handle, zeros, gap < ZEROS ? gap : ZEROS);
        if (r <= 0) {
            kernal_error(in, r < 0 ? r : KERNAL_ERR_DISK_FULL, line);
        }
        f->size += (uint64_t)r;
    }
}

/**
 * The bytes of a whole array, a(): its elements, in order.
 *
 * @param in    the interpreter
 * @param node  the array's NAME or MEMBER
 * @return      the span
 */
static span_t array_span(interp_t *in, const ast_node_t *node) {
    _Alignas(8) uint8_t room[ARRAY_VIEW_ROOM];
    place_t             whole = array_place(in, node);
    const fb_array_t   *a     = array_view(in->heap, whole, (fb_array_t *)room);
    return (span_t){ .at    = a->ptr,
                     .bytes = a->ptr ? (uint64_t)a->size : 0,
                     .sym   = whole.sym,
                     .count = a->ptr ? array_count(a) : 0 };
}

/**
 * The bytes of a string place, as fbc reads and writes them: a STRING's
 * text, all its LEN; a STRING * n's n characters; a ZSTRING * n's n - 1,
 * the room for its text; what a ZSTRING PTR points to up to its NUL.
 *
 * @param in    the interpreter
 * @param node  the place
 * @return      the span
 */
static span_t string_span(interp_t *in, const ast_node_t *node) {
    place_t         p   = target_place(in, node);
    const symbol_t *sym = p.sym;
    if (node->kind == AST_DEREF) {
        cell_t   text = zstring_read(in, p.at, node->line);
        uint64_t n    = string_length(text.string);
        cell_clear(in->heap, &text);
        return (span_t){ .at = p.at, .bytes = n };
    }
    if (sym->width) {
        uint64_t n = (sym->flags & SYM_ZSTRING) ? sym->width - 1 : sym->width;
        return (span_t){ .at = p.at, .bytes = n };
    }
    const fb_string_t *d = descriptor_at(in->heap, p.at);
    return (span_t){ .at = (uint8_t *)d->data, .bytes = (uint64_t)d->length };
}

/**
 * The bytes of a place GET fills or PUT writes: an array's elements, a
 * string's characters (string_span), or the bytes of a number or record,
 * count values of it from there on if a count is given.
 *
 * @param in     the interpreter
 * @param node   the place
 * @param count  how many values; 0 for one, not counted
 * @return       the span, its memory checked
 */
static span_t place_span(interp_t *in, const ast_node_t *node, uint64_t count) {
    if (node->symbol && node->symbol->kind == SYM_ARRAY && !node->a && node->kind != AST_DEREF) {
        return array_span(in, node);
    }
    if (node->type == TYPE_STRING) {
        return string_span(in, node);
    }

    /* A number or record: count of them, each the size of its type. */
    place_t  p    = target_place(in, node);
    uint64_t size = p.sym->size;
    uint64_t n    = count ? count : 1;
    pointer_check(in, (uint64_t)(uintptr_t)p.at, size * n, node->line);
    return (span_t){ .at = p.at, .bytes = size * n, .sym = p.sym, .count = n };
}

/**
 * Whether the bytes GET reads into a span replace STRINGs or arrays that
 * the span's values hold in the heap.
 *
 * @param s  the span
 * @return   true if they do
 */
static bool span_heaped(const span_t *s) {
    return s->sym && s->count && memory_holds_heap(s->sym);
}

/**
 * Makes the STRINGs and arrays that bytes read into a span name its own,
 * as copies (a file holds addresses that may be anyone's, or no longer
 * be: what is not the program's reads as empty), then gives back what the
 * span held before.
 *
 * @param in    the interpreter
 * @param s     the span, read into
 * @param old   its bytes from before
 * @param line  the program line, for errors
 */
static void span_own(interp_t *in, const span_t *s, uint8_t *old, uint32_t line) {
    uint64_t size = s->bytes / s->count;
    for (uint64_t i = 0; i < s->count; i++) {
        memory_deepen(in->heap, s->at + i * size, s->sym, false, line);
    }
    for (uint64_t i = 0; i < s->count; i++) {
        memory_release(in->heap, old + i * size, s->sym, false);
    }
    heap_free(in->heap, old);
}

/**
 * Reads up to a span's bytes from a file's position into it, the rest of
 * the span cleared, as fbc's GET leaves what lies past the end.
 *
 * @param in    the interpreter
 * @param f     the file, settled
 * @param s     the span
 * @param line  the program line, for errors
 * @return      the bytes read
 */
static uint64_t read_span(interp_t *in, basic_file_t *f, const span_t *s, uint32_t line) {
    uint64_t got = 0;
    while (got < s->bytes && f->position + got < f->size) {
        int64_t r = in->io->read(in->io, f->handle, s->at + got, s->bytes - got);
        if (r < 0) {
            kernal_error(in, r, line);
        }
        if (r == 0) {
            break;
        }
        got += (uint64_t)r;
    }
    memset(s->at + got, 0, (size_t)(s->bytes - got));
    return got;
}

/**
 * Runs the reading of GET: into the span from the file's position, which
 * moves past what was read. What the place held in the heap is made the
 * program's own again (span_own).
 *
 * @param in    the interpreter
 * @param f     the file, its position set
 * @param s     the span
 * @param line  the program line, for errors
 * @return      the bytes read
 */
static uint64_t get_span(interp_t *in, basic_file_t *f, const span_t *s, uint32_t line) {
    file_settle(in, f, line);
    uint8_t *old = NULL;
    if (span_heaped(s)) {
        old = heap_alloc_owned(in->heap, (size_t)s->bytes, line);
        memcpy(old, s->at, (size_t)s->bytes);
    }

    uint64_t got = s->bytes ? read_span(in, f, s, line) : 0;
    f->position += got;
    if (old) {
        span_own(in, s, old, line);
    }
    return got;
}

/**
 * Runs the writing of PUT: the span's bytes at the file's position, which
 * moves past them.
 *
 * @param in    the interpreter
 * @param f     the file, its position set
 * @param s     the span
 * @param line  the program line, for errors
 */
static void put_span(interp_t *in, basic_file_t *f, const span_t *s, uint32_t line) {
    file_place(in, f, line);
    uint64_t done = 0;
    while (done < s->bytes) {
        int64_t r = in->io->write_file(in->io, f->handle, s->at + done, s->bytes - done);
        if (r <= 0) {
            kernal_error(in, r < 0 ? r : KERNAL_ERR_DISK_FULL, line);
        }
        done += (uint64_t)r;
    }
    f->position += done;
    f->size = f->position > f->size ? f->position : f->size;
}

/**
 * Writes PUT's value when it is no place: a number of the type its
 * expression has, a string's characters, a record's bytes.
 *
 * @param in    the interpreter
 * @param f     the file, its position set
 * @param node  the value
 * @return      the bytes written
 */
static uint64_t put_value(interp_t *in, basic_file_t *f, const ast_node_t *node) {
    _Alignas(8) uint8_t number[8];
    cell_t              value = eval(in, node);
    span_t              s     = { .at = number };
    if (value.tag == CELL_STRING) {
        s = (span_t){ .at = (uint8_t *)value.string->text, .bytes = value.string->length };
    } else if (value.tag == CELL_RECORD) {
        s = (span_t){ .at = value.record->bytes, .bytes = value.record->type->size };
    } else {
        token_type_t kind = numeric_keyword(node);
        number_write(number, kind, value);
        s.bytes = numeric_bytes(kind);
    }
    put_span(in, f, &s, node->line);
    cell_clear(in->heap, &value);
    return s.bytes;
}

/**
 * Sets a file's position from GET's or PUT's place: 0 or none leaves it,
 * a record's number (from 1) puts it at that record; one below 0 is
 * ILLEGAL FUNCTION CALL.
 *
 * @param in    the interpreter
 * @param f     the file
 * @param node  the place's expression, or NULL
 * @return      BASIC_OK, or the error
 */
static basic_error_code_t move_to(interp_t *in, basic_file_t *f, const ast_node_t *node) {
    int64_t at = node ? eval_integer(in, node) : 0;
    if (at < 0) {
        return BASIC_ERR_ILLEGAL_FUNCTION_CALL;
    }
    if (at > 0) {
        f->position = (uint64_t)(at - 1) * f->record;
    }
    return BASIC_OK;
}

/**
 * Runs the transfer of GET or PUT once the file is known: the data's bytes
 * read or written, and for GET the bytes read stored where asked.
 *
 * @param in    the interpreter
 * @param node  the GET or PUT
 * @param f     the file, its position set
 * @return      the bytes read or written
 */
static uint64_t transfer(interp_t *in, const ast_node_t *node, basic_file_t *f) {
    const ast_node_t *count = node->d && node->d->kind != AST_OMITTED ? node->d : NULL;
    uint64_t          n     = count ? (uint64_t)eval_integer(in, count) : 0;
    if (node->kind == AST_PUT && !symbols_is_place(node->c)) {
        return put_value(in, f, node->c);
    }

    span_t s = place_span(in, node->c, n);
    if (node->kind == AST_PUT) {
        put_span(in, f, &s, node->line);
        return s.bytes;
    }
    uint64_t got = f->readable ? get_span(in, f, &s, node->line) : 0;
    if (node->d && node->d->next) {
        assign(in, node->d->next, cell_whole(TOK_UINTEGER, (int64_t)got));
    }
    return got;
}

/**
 * Runs GET # or PUT #, giving the error rather than raising it: a number
 * not open is ILLEGAL FUNCTION CALL, PUT to a file it may not write FILE
 * I/O, as is a RANDOM file's data of another size than its LEN (written
 * first, as fbc does).
 *
 * @param in    the interpreter
 * @param node  the GET or PUT
 * @return      BASIC_OK, or the error
 */
static basic_error_code_t get_put(interp_t *in, const ast_node_t *node) {
    basic_file_t *f = file_find(in, eval_integer(in, node->a));
    if (!f) {
        return BASIC_ERR_ILLEGAL_FUNCTION_CALL;
    }
    basic_error_code_t moved = move_to(in, f, node->b);
    if (moved != BASIC_OK) {
        return moved;
    }
    if (node->kind == AST_PUT && !f->writable) {
        return BASIC_ERR_FILE_IO;
    }

    uint64_t bytes = transfer(in, node, f);
    return f->random && bytes != f->record ? BASIC_ERR_FILE_IO : BASIC_OK;
}

/**
 * Runs the statement GET # or PUT #.
 *
 * @param in    the interpreter
 * @param node  the GET or PUT
 */
void exec_get_put(interp_t *in, const ast_node_t *node) {
    basic_error_code_t e = get_put(in, node);
    if (e != BASIC_OK) {
        interp_raise(in, e, node->line);
    }
}

/**
 * Works out the function GET(#...) or PUT(#...): it runs, and gives the
 * error's number, 0 if there was none.
 *
 * @param in    the interpreter
 * @param node  the GET or PUT
 * @return      the number, a LONG
 */
cell_t eval_get_put(interp_t *in, const ast_node_t *node) {
    return cell_whole(TOK_LONG, basic_error_number(get_put(in, node)));
}

/**
 * Runs SEEK #n, place: the next read or write is at that byte, or that
 * record of a RANDOM file, counted from 1. A number not open is ILLEGAL
 * FUNCTION CALL; a place below 1 FILE I/O.
 *
 * @param in    the interpreter
 * @param node  the SEEK
 */
void exec_seek(interp_t *in, const ast_node_t *node) {
    basic_file_t *f  = file_find(in, eval_integer(in, node->a));
    int64_t       at = eval_integer(in, node->b);
    if (!f) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
    if (at < 1) {
        interp_raise(in, BASIC_ERR_FILE_IO, node->line);
    }
    f->position = (uint64_t)(at - 1) * f->record;
    file_settle(in, f, node->line);
}

/**
 * Works out LOC(n) and SEEK(n), as fbc does: SEEK the place of the next
 * read or write, from 1; LOC that of the last, a RANDOM file's in records
 * and a text file's in blocks of 128 bytes. For a number not open both
 * are 0.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the place
 */
double file_location(interp_t *in, const ast_node_t *node) {
    const basic_file_t *f = file_find(in, eval_integer(in, node->a));
    if (!f) {
        return 0;
    }
    uint64_t records = f->position / f->record;
    if (node->op == TOK_SEEK) {
        return (double)(records + 1);
    }
    return (double)(f->binary ? records : f->position / 128);
}
