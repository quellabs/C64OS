/*
 * The functions of FreeBASIC's file.bi beyond FILEEXISTS and FILECOPY
 * (docs/basic.md, "Drives and files"): FILELEN, FILEDATETIME, FILEATTR,
 * FILEFLUSH and FILESETEOF, as fbc's run-time library has them (rtlib
 * file_len.c, file_datetime.c, file_attr.c, file_flush.c, file_seteof.c),
 * ERR set as they set it.
 */
#include "basic/interpreter/runtime.h"

/* FILEATTR's questions and its answers for a file's mode (file.bi). */
#define ATTR_MODE        1
#define ATTR_HANDLE      2
#define ATTR_ENCODING    3
#define ATTR_MODE_INPUT  1
#define ATTR_MODE_OUTPUT 2
#define ATTR_MODE_RANDOM 4
#define ATTR_MODE_APPEND 8
#define ATTR_MODE_BINARY 32

/**
 * FILELEN(name): a file's size in bytes; 0 for one that is not there, ERR
 * then ILLEGAL FUNCTION CALL, else 0.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the size
 */
static double file_len(interp_t *in, const ast_node_t *node) {
    char               path[KERNAL_NAME_MAX + 1];
    kernal_file_info_t info;
    eval_path(in, node->a, path);
    bool found =
        in->io->stat(in->io, path, &info) == 0 && !(info.attributes & KERNAL_ATTR_DIRECTORY);
    in->err = found ? 0 : basic_error_number(BASIC_ERR_ILLEGAL_FUNCTION_CALL);
    return found ? (double)info.size : 0;
}

/**
 * FILEDATETIME(name): when a file last changed, as a date serial number;
 * 0 for one that is not there. ERR is left as it is, as in fbc.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the serial number
 */
static double file_date_time(interp_t *in, const ast_node_t *node) {
    char               path[KERNAL_NAME_MAX + 1];
    kernal_file_info_t info;
    eval_path(in, node->a, path);
    if (in->io->stat(in->io, path, &info) != 0 || info.modified.year == 0) {
        return 0; /* the top directory has no date */
    }
    return datetime_serial(&info.modified);
}

/**
 * The value of an optional numeric argument, or a default without it.
 *
 * @param in        the interpreter
 * @param node      the BUILTIN
 * @param index     the argument's place, from 0
 * @param fallback  the default
 * @return          the value
 */
static int64_t optional(interp_t *in, const ast_node_t *node, uint32_t index, int64_t fallback) {
    const ast_node_t *arg = argument(node, index);
    return arg ? eval_integer(in, arg) : fallback;
}

/**
 * FILEATTR(n [, what]): a file's mode (1 input, 2 output, 8 append), its
 * system handle or its encoding (always 0, ASCII). As in fbc, a number
 * from 0 to 255 not open has the binary mode (32) and handle 0; another
 * number, or another question, is 0 with ERR ILLEGAL FUNCTION CALL.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the answer
 */
static double file_attr(interp_t *in, const ast_node_t *node) {
    int64_t             number = eval_integer(in, argument(node, 0));
    int64_t             what   = optional(in, node, 1, ATTR_MODE);
    const basic_file_t *f      = number > 0 ? file_find(in, number) : NULL;

    /* FreeBASIC has a place for every number up to 255 (and -1, 0). */
    bool place = number >= -1 && number <= FILE_NUMBER_MAX;
    in->err    = 0;
    if (place && what == ATTR_MODE) {
        return !f || (f->binary && !f->random) ? ATTR_MODE_BINARY
               : f->random                     ? ATTR_MODE_RANDOM
               : !f->writing                   ? ATTR_MODE_INPUT
               : f->append                     ? ATTR_MODE_APPEND
                                               : ATTR_MODE_OUTPUT;
    }
    if (place && what == ATTR_HANDLE) {
        return f ? (double)f->handle : 0;
    }
    if (place && what == ATTR_ENCODING) {
        return 0;
    }
    in->err = basic_error_number(BASIC_ERR_ILLEGAL_FUNCTION_CALL);
    return 0;
}

/**
 * Writes out what a file open for writing has waiting, for FILEFLUSH and
 * FILESETEOF: ILLEGAL FUNCTION CALL for a number not open or a file open
 * for reading, FILE I/O if the writing fails.
 *
 * @param in      the interpreter
 * @param number  the file's number
 * @return        BASIC_OK, or the error
 */
static basic_error_code_t flush_number(interp_t *in, int64_t number) {
    basic_file_t *f = number > 0 ? file_find(in, number) : NULL;
    if (!f || !f->writable) {
        return BASIC_ERR_ILLEGAL_FUNCTION_CALL;
    }
    return file_flush(in, f) == 0 ? BASIC_OK : BASIC_ERR_FILE_IO;
}

/**
 * FILEFLUSH([n [, system]]) and FILESETEOF(n): write out what a file has
 * waiting (FILEFLUSH(-1), or without a number, every file). A file open
 * for writing always ends where it is written, so FILESETEOF has only
 * that to do. Each gives the error's number, which ERR then gives too.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      0, or the error's number
 */
static double file_flush_function(interp_t *in, const ast_node_t *node) {
    int64_t number = optional(in, node, 0, -1);
    optional(in, node, 1, 0); /* the system's buffers: the KERNAL keeps none */

    basic_error_code_t code = BASIC_OK;
    if (node->op == TOK_FILEFLUSH && number == -1) {
        for (int64_t n = 1; n <= FILE_NUMBER_MAX; n++) {
            basic_file_t *f = file_find(in, n);
            if (f && f->writable) {
                file_flush(in, f);
            }
        }
    } else {
        code = flush_number(in, number);
    }
    in->err = basic_error_number(code);
    return in->err;
}

/**
 * The functions of file.bi this file has.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN, or the statement whose value is let go
 * @return      the function's value
 */
double file_bi_function(interp_t *in, const ast_node_t *node) {
    switch (node->op) {
    case TOK_FILELEN:
        return file_len(in, node);
    case TOK_FILEDATETIME:
        return file_date_time(in, node);
    case TOK_FILEATTR:
        return file_attr(in, node);
    default: /* FILEFLUSH and FILESETEOF */
        return file_flush_function(in, node);
    }
}
