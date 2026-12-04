/*
 * BASIC's errors: the codes, their messages, and raising one.
 *
 * Messages use QuickBASIC's wording, printed in the C64's shape by whoever
 * reports them: "?SYNTAX ERROR IN GUESS.BAS LINE 12" (docs/basic.md,
 * "Errors").
 *
 * Raising works like an exception: the code that starts a piece of work
 * (checking a program, running a line) calls basic_setjmp on a
 * basic_error_t; anything below it that finds an error calls basic_raise,
 * which jumps straight back there with the code and line filled in.
 *
 *     basic_error_t err;
 *     if (basic_setjmp(&err.jump) != 0) {
 *         report(err.code, err.line);
 *     } else {
 *         ... work that may call basic_raise(&err, ...) ...
 *     }
 */
#ifndef SIXTYFOUR_BASIC_ERRORS_H
#define SIXTYFOUR_BASIC_ERRORS_H

#include <stdint.h>
#include "basic/jump.h"

/* Every error: its code's name, and its message without "?" and " ERROR". */
#define BASIC_ERRORS(X)                                               \
    X(SYNTAX, "SYNTAX")                                               \
    X(VARIABLE_NOT_DECLARED, "VARIABLE NOT DECLARED")                 \
    X(TYPE_MISMATCH, "TYPE MISMATCH")                                 \
    X(DUPLICATE_DEFINITION, "DUPLICATE DEFINITION")                   \
    X(ARGUMENT_COUNT_MISMATCH, "ARGUMENT-COUNT MISMATCH")             \
    X(LABEL_NOT_DEFINED, "LABEL NOT DEFINED")                         \
    X(NEXT_WITHOUT_FOR, "NEXT WITHOUT FOR")                           \
    X(FOR_WITHOUT_NEXT, "FOR WITHOUT NEXT")                           \
    X(LOOP_WITHOUT_DO, "LOOP WITHOUT DO")                             \
    X(DO_WITHOUT_LOOP, "DO WITHOUT LOOP")                             \
    X(WEND_WITHOUT_WHILE, "WEND WITHOUT WHILE")                       \
    X(WHILE_WITHOUT_WEND, "WHILE WITHOUT WEND")                       \
    X(END_IF_WITHOUT_IF, "END IF WITHOUT IF")                         \
    X(ELSE_WITHOUT_IF, "ELSE WITHOUT IF")                             \
    X(BLOCK_IF_WITHOUT_END_IF, "BLOCK IF WITHOUT END IF")             \
    X(END_SELECT_WITHOUT_SELECT, "END SELECT WITHOUT SELECT")         \
    X(SELECT_WITHOUT_END_SELECT, "SELECT WITHOUT END SELECT")         \
    X(SUB_WITHOUT_END_SUB, "SUB WITHOUT END SUB")                     \
    X(FUNCTION_WITHOUT_END_FUNCTION, "FUNCTION WITHOUT END FUNCTION") \
    X(BLOCK_NOT_ALLOWED_AT_READY, "BLOCK NOT ALLOWED AT READY")       \
    X(ILLEGAL_FUNCTION_CALL, "ILLEGAL FUNCTION CALL")                 \
    X(DIVISION_BY_ZERO, "DIVISION BY ZERO")                           \
    X(OVERFLOW, "OVERFLOW")                                           \
    X(SUBSCRIPT_OUT_OF_RANGE, "SUBSCRIPT OUT OF RANGE")               \
    X(OUT_OF_MEMORY, "OUT OF MEMORY")                                 \
    X(OUT_OF_DATA, "OUT OF DATA")                                     \
    X(NO_PROGRAM, "NO PROGRAM")                                       \
    X(FILE_NOT_FOUND, "FILE NOT FOUND")                               \
    X(PATH_NOT_FOUND, "PATH NOT FOUND")                               \
    X(DISK, "DISK")                                                   \
    X(DRIVE_NOT_READY, "DRIVE NOT READY")                             \
    X(FILE_TYPE_MISMATCH, "FILE TYPE MISMATCH")                       \
    X(TOO_MANY_FILES, "TOO MANY FILES")                               \
    X(BAD_FILE_NUMBER, "BAD FILE NUMBER")                             \
    X(FILE_ALREADY_OPEN, "FILE ALREADY OPEN")                         \
    X(INPUT_PAST_END_OF_FILE, "INPUT PAST END OF FILE")               \
    X(BREAK, "BREAK")

#define BASIC_ERROR_ENUM(name, text) BASIC_ERR_##name,

typedef enum {
    BASIC_OK = 0,
    BASIC_ERRORS(BASIC_ERROR_ENUM) BASIC_ERROR_COUNT
} basic_error_code_t;

/* Where basic_raise jumps to, and what it found. */
typedef struct {
    basic_jump_t       jump;
    basic_error_code_t code;
    uint32_t           line; /* 0: no line (an error at the prompt) */
} basic_error_t;

/* A program's line numbers say which of its files they are in: the
 * program's own file is 0, the files it #INCLUDEs 1 and up. */
#define BASIC_FILE_SHIFT     24
#define BASIC_LINE(file, n)  ((uint32_t)(file) << BASIC_FILE_SHIFT | (n))
#define BASIC_LINE_FILE(l)   ((l) >> BASIC_FILE_SHIFT)
#define BASIC_LINE_NUMBER(l) ((l) & ((1u << BASIC_FILE_SHIFT) - 1))

const char                    *basic_error_message(basic_error_code_t code);
basic_error_code_t             basic_kernal_error(int64_t code);
__attribute__((noreturn)) void basic_raise(basic_error_t *error, basic_error_code_t code,
                                           uint32_t line);

#endif
