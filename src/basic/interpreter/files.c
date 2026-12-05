/*
 * Files opened with OPEN (docs/basic.md, "Drives and files"): the table of
 * open files, OPEN and CLOSE, writing, and EOF, LOF and FREEFILE. Files
 * FOR INPUT are read through a buffer by INPUT # and LINE INPUT #
 * (file_read.c). Files FOR OUTPUT and FOR APPEND are written by PRINT #
 * and WRITE # (print.c) through the same buffer, which goes to the drive
 * when it is full, at CLOSE, and when a program or a line typed at READY.
 * ends.
 */
#include "basic/interpreter/runtime.h"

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
 * The open file with a number, for the statements that do not stop the
 * program when there is none (PRINT #, WIDTH #).
 *
 * @param in      the interpreter
 * @param number  its number
 * @return        the file, or NULL if none is open with that number
 */
basic_file_t *file_find(interp_t *in, int64_t number) {
    return find(in, number);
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
 * Whether there is nothing more to read from a file: it has been read to
 * its end, or it is open for writing.
 *
 * @param f  the file
 * @return   true if so
 */
bool file_at_end(const basic_file_t *f) {
    return f->writing || f->position >= f->size;
}

/**
 * Writes out the bytes a file open for writing has waiting.
 *
 * @param in  the interpreter
 * @param f   the file
 * @return    0, or a KERNAL_ERR_* code (KERNAL_ERR_DISK_FULL if not all
 *            of them fitted)
 */
int64_t file_flush(interp_t *in, basic_file_t *f) {
    uint32_t waiting = f->buffered;
    if (!f->writing || waiting == 0) {
        return 0;
    }

    /* The buffer is emptied either way, so that a failure is not repeated. */
    int64_t written = in->io->write_file(in->io, f->handle, f->buffer, waiting);
    f->buffered     = 0;
    if (written < 0) {
        return written;
    }
    return (uint64_t)written < waiting ? KERNAL_ERR_DISK_FULL : 0;
}

/**
 * Closes a file, writing out what it has waiting first.
 *
 * @param in  the interpreter
 * @param f   the file
 * @return    0, or a KERNAL_ERR_* code if the writing failed
 */
static int64_t close_file(interp_t *in, basic_file_t *f) {
    int64_t written = file_flush(in, f);
    int64_t closed  = in->io->close(in->io, f->handle);
    f->number       = 0;
    return written < 0 ? written : closed;
}

/**
 * Closes every file, writing out what they have waiting, and DIR()'s
 * search. Gives the first error, if any.
 *
 * @param in  the interpreter
 * @return    0, or a KERNAL_ERR_* code
 */
static int64_t close_all(interp_t *in) {
    int64_t error = 0;
    for (uint32_t i = 0; i < FILES_MAX; i++) {
        if (in->files[i].number != 0) {
            int64_t r = close_file(in, &in->files[i]);
            error     = error < 0 ? error : r;
        }
    }
    if (in->dir_handle > 0) {
        in->io->close(in->io, in->dir_handle);
        in->dir_handle = 0;
    }
    return error;
}

/**
 * Closes every file, DIR()'s search, and a file TYPE or DIR left open
 * when stopped (at the end of a program, CLR, NEW). What is waiting to be
 * written is written; if that fails, there is no one left to tell.
 *
 * @param in  the interpreter
 */
void interp_close_files(interp_t *in) {
    (void)close_all(in);
}

/**
 * Writes out what every file open for writing has waiting (when a program
 * or a line typed at READY. ends, or an error stops it).
 *
 * @param in  the interpreter
 * @return    0, or the first KERNAL_ERR_* code
 */
int64_t interp_flush_files(interp_t *in) {
    int64_t error = 0;
    for (uint32_t i = 0; i < FILES_MAX; i++) {
        int64_t r = in->files[i].number != 0 ? file_flush(in, &in->files[i]) : 0;
        error     = error < 0 ? error : r;
    }
    return error;
}

/**
 * Writes text to a file open for writing, through its buffer, keeping
 * count of the column for PRINT #'s zones and TAB: with a WIDTH, it
 * counts round within it, as fbc's line_length does (file_put.c).
 *
 * @param in      the interpreter
 * @param f       the file
 * @param text    the text
 * @param length  its length
 * @param line    the program line, for errors
 */
void file_write(interp_t *in, basic_file_t *f, const char *text, uint32_t length, uint32_t line) {
    if (!f->writing) {
        interp_raise(in, BASIC_ERR_BAD_FILE_MODE, line);
    }
    for (uint32_t i = 0; i < length; i++) {
        if (f->buffered == FILE_BUFFER) {
            int64_t r = file_flush(in, f);
            if (r < 0) {
                kernal_error(in, r, line);
            }
        }
        f->buffer[f->buffered++] = (uint8_t)text[i];
        f->column                = text[i] == '\n' ? 0 : f->column + 1;
        f->column                = f->width > 0 ? f->column % (uint32_t)f->width : f->column;
        f->size++;
    }
}

/**
 * Finds a free place for a file OPEN opens.
 *
 * @param in      the interpreter
 * @param number  the file number it is to have
 * @param line    the program line, for errors
 * @return        the place; raises BAD FILE NUMBER, FILE ALREADY OPEN or
 *                TOO MANY FILES
 */
static basic_file_t *free_place(interp_t *in, int64_t number, uint32_t line) {
    if (number < 1 || number > FILE_NUMBER_MAX) {
        interp_raise(in, BASIC_ERR_BAD_FILE_NUMBER, line);
    }
    if (find(in, number)) {
        interp_raise(in, BASIC_ERR_FILE_ALREADY_OPEN, line);
    }
    for (uint32_t i = 0; i < FILES_MAX; i++) {
        if (in->files[i].number == 0) {
            return &in->files[i];
        }
    }
    interp_raise(in, BASIC_ERR_TOO_MANY_FILES, line);
}

/**
 * Opens a file to read it; its size is for EOF and LOF.
 *
 * @param in    the interpreter
 * @param path  its path
 * @param size  receives its size
 * @return      the handle, or a KERNAL_ERR_* code
 */
static int64_t open_input(interp_t *in, const char *path, uint64_t *size) {
    kernal_file_info_t info;
    int64_t            r = in->io->stat(in->io, path, &info);
    if (r == 0 && (info.attributes & KERNAL_ATTR_DIRECTORY)) {
        r = KERNAL_ERR_IS_DIRECTORY;
    }
    if (r < 0) {
        return r;
    }
    *size = info.size;
    return in->io->open(in->io, path, KERNAL_MODE_READ);
}

/**
 * Opens a file to write it: FOR OUTPUT empties it, FOR APPEND writes after
 * what is in it. Either makes it if it is missing.
 *
 * @param in      the interpreter
 * @param path    its path
 * @param append  true for FOR APPEND
 * @param size    receives its size so far
 * @return        the handle, or a KERNAL_ERR_* code
 */
static int64_t open_output(interp_t *in, const char *path, bool append, uint64_t *size) {
    int64_t handle = in->io->open(in->io, path, append ? KERNAL_MODE_APPEND : KERNAL_MODE_WRITE);
    kernal_file_info_t info;
    *size = 0;
    if (handle > 0 && append && in->io->stat(in->io, path, &info) == 0) {
        *size = info.size;
    }
    return handle;
}

/**
 * Runs OPEN name FOR INPUT | OUTPUT | APPEND AS #n.
 *
 * @param in    the interpreter
 * @param node  the OPEN
 */
void exec_open(interp_t *in, const ast_node_t *node) {
    char path[KERNAL_NAME_MAX + 1];
    eval_path(in, node->a, path);
    int64_t       number = eval_integer(in, node->b);
    basic_file_t *f      = free_place(in, number, node->line);

    uint64_t size    = 0;
    bool     writing = node->op != TOK_INPUT;
    int64_t  handle  = writing ? open_output(in, path, node->op == TOK_APPEND, &size)
                               : open_input(in, path, &size);
    if (handle < 0) {
        kernal_error(in, handle, node->line);
    }
    *f = (basic_file_t){ .number  = (uint32_t)number,
                         .handle  = handle,
                         .writing = writing,
                         .append  = node->op == TOK_APPEND,
                         .size    = size };
}

/**
 * Runs CLOSE: the files named, or all of them, writing out what they have
 * waiting. A number that is not open is ILLEGAL FUNCTION CALL, as in
 * FreeBASIC (rtlib file_close.c), the files before it closed.
 *
 * @param in    the interpreter
 * @param node  the CLOSE
 */
void exec_close(interp_t *in, const ast_node_t *node) {
    int64_t error = 0;
    if (!node->a) {
        error = close_all(in);
    }
    for (const ast_node_t *n = node->a; n; n = n->next) {
        basic_file_t *f = find(in, eval_integer(in, n));
        if (!f) {
            interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, n->line);
        }
        int64_t r = close_file(in, f);
        error     = error < 0 ? error : r;
    }
    if (error < 0) {
        kernal_error(in, error, node->line);
    }
}

/**
 * EOF(n), LOF(n) and FREEFILE.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      EOF: -1 at the end (always for a file open for writing),
 *              else 0; LOF: the size in bytes; FREEFILE: the lowest number
 *              not open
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
    return file_at_end(f) ? -1 : 0;
}
