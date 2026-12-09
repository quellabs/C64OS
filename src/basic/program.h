/*
 * The program in memory (docs/basic.md, "The prompt and programs"): what
 * LOAD loads and RUN runs. A BASIC program (.BAS) is kept as its text,
 * unchecked, until RUN preprocesses it (preprocessor.h), reading in the
 * files it #INCLUDEs on the way, and parses the text that gives; a native
 * program (.PRG) is kept as its name, for the KERNAL to load and run.
 *
 * The texts are kept in an area of the BASIC area: the program's own file
 * first, then the preprocessor's text, and at the area's top each file
 * the program includes, read once however often it is named. A line
 * number in the program's tree
 * says which of these files it is in (BASIC_LINE), so that an error can
 * name the file: "?SYNTAX ERROR IN UTILS.BAS LINE 3".
 */
#ifndef SIXTYFOUR_BASIC_PROGRAM_H
#define SIXTYFOUR_BASIC_PROGRAM_H

#include <stdbool.h>
#include <stdint.h>
#include "basic/ast/ast.h"
#include "basic/errors.h"
#include "basic/interpreter/io.h"

#define PROGRAM_FILES_MAX 32 /* the program's file and those it includes */

/* One file of the program. */
typedef struct {
    char        name[KERNAL_NAME_MAX + 1]; /* as given to LOAD or #INCLUDE */
    const char *text;
    uint32_t    length;
} program_file_t;

typedef struct {
    basic_io_t    *io;
    basic_error_t *errors;
    char          *area; /* where the texts are kept */
    uint64_t       room; /* its size */
    uint64_t       used;
    bool           loaded;
    bool           native; /* a .PRG: files[0].name only */
    int            device; /* the device it was loaded from (LOAD "X",9); 0: not known */
    uint32_t       file_count;
    program_file_t files[PROGRAM_FILES_MAX];
} program_t;

void program_init(program_t *pr, basic_io_t *io, char *area, uint64_t room, basic_error_t *errors);
void program_clear(program_t *pr);
void program_load(program_t *pr, const char *name);
ast_node_t *program_parse(program_t *pr, ast_arena_t *arena);
const char *program_file_name(const program_t *pr, uint32_t line);

#endif
