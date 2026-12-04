/*
 * BASIC's interpreter: runs a checked syntax tree (docs/basic.md, "How it
 * works"). The semantic analysis has bound every name to its symbol and
 * slot and typed every expression, so running is walking the tree:
 * statements one after the other, expressions worked out from their
 * operands.
 *
 * Values live in cells (value.h): the global ones in an array indexed by
 * slot, a SUB's or FUNCTION's own in a frame made for each call. Strings,
 * arrays and frames are taken from the heap.
 *
 * An error raises (errors.h) from wherever it is found, which leaves the
 * values being worked on and the frames of the calls behind in the heap.
 * interp_recover then keeps what the global cells still hold and frees
 * the rest.
 *
 * At READY. the interpreter runs one line at a time, keeping the global
 * cells from line to line; CLR and NEW are left to the caller, which also
 * forgets the symbols (interp_t.request).
 */
#ifndef C64OS_BASIC_INTERPRETER_H
#define C64OS_BASIC_INTERPRETER_H

#include "basic/ast/ast.h"
#include "basic/errors.h"
#include "basic/interpreter/heap.h"
#include "basic/interpreter/io.h"
#include "basic/interpreter/value.h"
#include "basic/symbols.h"

#define KEY_QUEUE 16 /* keys read while looking for ESC, kept for INKEY */

/* What a line asks of its caller once it has run. */
typedef enum {
    REQUEST_NONE,
    REQUEST_CLR, /* forget the prompt's variables */
    REQUEST_NEW, /* forget them and the loaded program */
} interp_request_t;

/* The cells of one call of a SUB or FUNCTION. */
typedef struct frame frame_t;

struct frame {
    cell_t         *cells;
    cell_t          result;    /* a FUNCTION's */
    const symbol_t *procedure; /* the SUB or FUNCTION */
    frame_t        *caller;
};

typedef struct {
    heap_t            *heap;
    basic_error_t     *errors;
    basic_io_t        *io;
    cell_t            *globals;
    uint32_t           global_count;
    frame_t           *frame;  /* the call being run; NULL in the main program */
    uint32_t           depth;  /* how many calls deep */
    const ast_node_t  *target; /* the label a GOTO goes to */
    const ast_node_t **data;   /* the program's DATA statements, in order */
    uint32_t           data_count;
    uint32_t           data_index; /* the DATA statement READ is at */
    const ast_node_t  *data_item;  /* and its next value */
    basic_jump_t       end;        /* where END jumps to */
    uint64_t           random;     /* RND's state */
    double             last_random;
    int                keys[KEY_QUEUE];
    uint32_t           key_count;
    uint32_t           countdown; /* statements until the next look for ESC */
    uint32_t           fg, bg;    /* the text colours */
    interp_request_t   request;
} interp_t;

void interp_init(interp_t *in, heap_t *heap, basic_io_t *io, basic_error_t *errors);
void interp_run(interp_t *in, ast_node_t *program, uint32_t globals);
void interp_recover(interp_t *in);
void interp_clear(interp_t *in);

#endif
