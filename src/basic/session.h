/*
 * A BASIC session: READY. and what it keeps (docs/basic.md, "The prompt
 * and programs"). Each line typed is parsed, checked and run at once,
 * keeping the prompt's variables from line to line; LOAD puts a program in
 * memory and RUN runs it, with variables of its own. A line that starts
 * with @, / or ^ is a disk command of the wedge (wedge.h). Errors are
 * printed here, C64 style: "?SYNTAX ERROR IN GUESS.BAS LINE 12".
 *
 * The session divides the BASIC area up itself (docs/memory-map.md): the
 * prompt's symbols, the syntax tree of the line being run, the loaded
 * program's text, its tree and symbols while it runs, and the heap for
 * strings, arrays and the frames of calls.
 */
#ifndef SIXTYFOUR_BASIC_SESSION_H
#define SIXTYFOUR_BASIC_SESSION_H

#include "basic/interpreter/interpreter.h"
#include "basic/program.h"

/* The drive status the wedge's @ shows: "62, FILE NOT FOUND,00,00". */
typedef struct {
    uint8_t     code;
    uint8_t     track; /* its third field: for 01, the files scratched */
    const char *text;
} wedge_status_t;

/* How much of the area each part gets; the heap gets the rest. */
typedef struct {
    uint64_t symbols; /* the prompt's symbols, kept between lines */
    uint64_t line;    /* the tree of one line typed */
    uint64_t text;    /* the loaded program's text and the files it includes */
    uint64_t program; /* its tree and symbols, while it runs */
} session_sizes_t;

typedef struct {
    basic_io_t     *io;
    basic_error_t   errors;
    uint8_t        *symbol_area, *line_area, *program_area;
    session_sizes_t sizes;
    ast_arena_t     symbol_arena;
    symbols_t       symbols;
    heap_t          heap;
    interp_t        interp;
    program_t       program;
    wedge_status_t  status;
} session_t;

void session_init(session_t *s, basic_io_t *io, uint8_t *area, uint64_t size,
                  const session_sizes_t *sizes);
void session_line(session_t *s, const char *line, uint32_t length);
void session_put(session_t *s, const char *text);

#endif
