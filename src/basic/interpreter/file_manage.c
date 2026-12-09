/*
 * KILL, NAME, MKDIR, RMDIR and FILECOPY (docs/basic.md, "Drives and
 * files"). Each is a statement and a function, as in FreeBASIC: the
 * statement stops the program when it fails, the function gives the
 * error's number (0 if it worked), which ERR then gives too.
 */
#include "basic/interpreter/runtime.h"

/* FILECOPY copies through this, a piece at a time. */
static uint8_t copy_buffer[FILE_BUFFER];

/**
 * The BASIC error for what a KERNAL call returned.
 *
 * @param r  0 or more, or a KERNAL_ERR_* code
 * @return   BASIC_OK, or the error
 */
static basic_error_code_t outcome(int64_t r) {
    return r < 0 ? basic_kernal_error(r) : BASIC_OK;
}

/**
 * Whether a path is a directory.
 *
 * @param in    the interpreter
 * @param path  the path
 * @return      true if it exists and is a directory
 */
static bool is_directory(interp_t *in, const char *path) {
    kernal_file_info_t info;
    return in->io->stat(in->io, path, &info) == 0 && (info.attributes & KERNAL_ATTR_DIRECTORY);
}

/**
 * RMDIR: removes an empty directory.
 *
 * @param in    the interpreter
 * @param path  its path
 * @return      BASIC_OK, or the error: FILE TYPE MISMATCH for a file,
 *              DIRECTORY IN USE for the current directory or one above it
 */
static basic_error_code_t remove_directory(interp_t *in, const char *path) {
    kernal_file_info_t info;
    if (in->io->stat(in->io, path, &info) == 0 && !(info.attributes & KERNAL_ATTR_DIRECTORY)) {
        return BASIC_ERR_FILE_TYPE_MISMATCH;
    }
    int64_t r = in->io->rmdir(in->io, path);
    return r == KERNAL_ERR_IN_USE ? BASIC_ERR_DIRECTORY_IN_USE : outcome(r);
}

/**
 * NAME: renames a file or directory, or moves it to another directory.
 *
 * @param in    the interpreter
 * @param from  its path
 * @param to    its new path
 * @return      BASIC_OK, or the error: in use is FILE ALREADY OPEN for a
 *              file, DIRECTORY IN USE for a directory
 */
static basic_error_code_t rename_path(interp_t *in, const char *from, const char *to) {
    int64_t r = in->io->rename(in->io, from, to);
    if (r == KERNAL_ERR_IN_USE && is_directory(in, from)) {
        return BASIC_ERR_DIRECTORY_IN_USE;
    }
    return outcome(r);
}

/**
 * Copies the rest of one open file into another.
 *
 * @param in   the interpreter
 * @param src  the file to read
 * @param dst  the file to write
 * @return     0, or a KERNAL_ERR_* code
 */
static int64_t copy_data(interp_t *in, int64_t src, int64_t dst) {
    for (;;) {
        int64_t got = in->io->read(in->io, src, copy_buffer, sizeof copy_buffer);
        if (got <= 0) {
            return got;
        }
        int64_t written = in->io->write_file(in->io, dst, copy_buffer, (uint64_t)got);
        if (written < 0) {
            return written;
        }
        if (written < got) {
            return KERNAL_ERR_DISK_FULL;
        }
    }
}

/**
 * FILECOPY: copies a file; a file already at the new path is replaced.
 *
 * @param in    the interpreter
 * @param from  the file to copy
 * @param to    the copy's path
 * @return      BASIC_OK, or the error
 */
static basic_error_code_t copy_file(interp_t *in, const char *from, const char *to) {
    int64_t src = in->io->open(in->io, from, KERNAL_MODE_READ);
    if (src < 0) {
        return outcome(src);
    }
    int64_t dst = in->io->open(in->io, to, KERNAL_MODE_WRITE);
    if (dst < 0) {
        in->io->close(in->io, src);
        return outcome(dst);
    }

    /* Both files are closed whatever happened; closing the copy saves it. */
    int64_t r      = copy_data(in, src, dst);
    int64_t closed = in->io->close(in->io, dst);
    in->io->close(in->io, src);
    return outcome(r < 0 ? r : closed);
}

/**
 * Does what KILL, NAME, MKDIR, RMDIR or FILECOPY asks.
 *
 * @param in    the interpreter
 * @param node  the COMMAND or BUILTIN, with the paths as its arguments
 * @return      BASIC_OK, or the error
 */
static basic_error_code_t manage(interp_t *in, const ast_node_t *node) {
    char first[KERNAL_NAME_MAX + 1], second[KERNAL_NAME_MAX + 1] = "";
    eval_path(in, required(in, node, 0), first);
    if (node->op == TOK_NAME || node->op == TOK_FILECOPY) {
        eval_path(in, required(in, node, 1), second);
    }
    return interp_manage(in, node->op, first, second);
}

/**
 * Does what KILL, NAME, MKDIR, RMDIR or FILECOPY does, with the paths
 * worked out: for those and for the wedge's @S, @R, @C, @MD and @RD.
 *
 * @param in      the interpreter
 * @param op      TOK_KILL, TOK_NAME, TOK_MKDIR, TOK_RMDIR or TOK_FILECOPY
 * @param first   the path it works on (NAME, FILECOPY: the one there now)
 * @param second  NAME's and FILECOPY's new path; unused for the others
 * @return        BASIC_OK, or the error
 */
basic_error_code_t interp_manage(interp_t *in, token_type_t op, const char *first,
                                 const char *second) {
    switch (op) {
    case TOK_KILL:
        return outcome(in->io->kill(in->io, first));
    case TOK_MKDIR:
        return outcome(in->io->mkdir(in->io, first));
    case TOK_RMDIR:
        return remove_directory(in, first);
    case TOK_NAME:
        return rename_path(in, first, second);
    default: /* FILECOPY */
        return copy_file(in, first, second);
    }
}

/**
 * Runs KILL, NAME, MKDIR, RMDIR or FILECOPY as a statement: an error stops
 * the program.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
void exec_manage_command(interp_t *in, const ast_node_t *node) {
    basic_error_code_t code = manage(in, node);
    if (code != BASIC_OK) {
        interp_raise(in, code, node->line);
    }
}

/**
 * KILL(), NAME(), MKDIR(), RMDIR() and FILECOPY() as functions: they never
 * stop the program for a failure, but give its number, and set ERR.
 * FILECOPY's every failure is ILLEGAL FUNCTION CALL, as file.bi's in
 * FreeBASIC (rtlib, fb_CrtFileCopy).
 *
 * @param in    the interpreter
 * @param node  the BUILTIN, or a FILECOPY statement (its value let go)
 * @return      0 if it worked, else the error's number
 */
double manage_function(interp_t *in, const ast_node_t *node) {
    basic_error_code_t code = manage(in, node);
    if (code != BASIC_OK && node->op == TOK_FILECOPY) {
        code = BASIC_ERR_ILLEGAL_FUNCTION_CALL;
    }
    in->err = basic_error_number(code);
    return in->err;
}
