/*
 * BASIC's parser: turns a program, or a line typed at READY., into a syntax
 * tree (objectquel's Parser).
 *
 * The parser itself reads the structure: statements separated by ":" and
 * line ends, labels, and the blocks they form (FOR ... NEXT and the
 * others). Each kind of statement, and expressions, are read by a rule of
 * their own in rules/, one per file. A block left open, or closed without
 * having been opened, raises its error ("EXPECTED 'NEXT'", "NEXT WITHOUT
 * FOR"); at READY. a block must close on the line it opens on, or it is
 * "BLOCK NOT ALLOWED AT READY".
 *
 * The parser checks only the shape of the program. Whether names are
 * declared, types fit and calls have the right arguments is for the
 * semantic analysis.
 */
#ifndef SIXTYFOUR_BASIC_PARSER_H
#define SIXTYFOUR_BASIC_PARSER_H

#include <stdbool.h>
#include <stdint.h>
#include "basic/ast/ast.h"
#include "basic/errors.h"
#include "basic/lexer.h"

/* A TYPE read so far, for the member procedures defined below it. */
typedef struct parser_type parser_type_t;

struct parser_type {
    const ast_node_t *type;
    parser_type_t    *next;
};

typedef struct {
    lexer_t            lx;
    ast_arena_t       *arena;
    basic_error_t     *errors;
    bool               prompt;        /* a line typed at READY. */
    uint32_t           depth;         /* blocks open around the statement being read */
    uint32_t           spaces;        /* NAMESPACEs open around it (they are no blocks) */
    basic_error_code_t declarations;  /* in a NAMESPACE or EXTERN block, which hold only
                                        declarations: the error for a statement that runs
                                        there, as the innermost one says it; else 0 */
    bool               own_sixtyfour; /* the program has a NAMESPACE SixtyFour of its own:
                                        SixtyFour.name is its (rule_at_sixtyfour) */
    bool               procedure;     /* reading a SUB's, FUNCTION's or the like's statements */
    bool               prototype;     /* reading a DECLARE's parameters, whose names are not
                                        declared: a header's function's may be one */
    const ast_node_t  *routine;       /* that SUB or FUNCTION, for __FUNCTION__; NULL: none */
    bool               all_static; /* reading those of one written ... STATIC: its variables are */
    parser_type_t     *types;      /* the TYPEs read so far */
    const ast_node_t  *owner;      /* the TYPE of the member procedure being read, or NULL */
    bool               member;     /* reading a member procedure, or a TYPE's DECLARE: its
                                      parameters and variables may be named as run-time
                                      procedures, as fbc allows there */
    ast_node_t        *hidden;     /* those so named so far, which hide the procedures in
                                      the member procedure (parser_own_field); by next */
    ast_node_t        *next;       /* NEXT a, b, c: the names left for the loops around */
    bool               no_equal;   /* "=" compares only in parentheses: STRING * n = "x" */
    bool               reference;  /* reading a reference's type: a ZSTRING needs no length */
    bool               external;   /* reading EXTERN's names: ALIAS "name" after each, no value */
    bool               angled;     /* reading TYPE<type>'s type: ">" ends a STRING * n's length */
} parser_t;

void parser_init(parser_t *p, const char *source, uint32_t length, bool prompt, ast_arena_t *arena,
                 basic_error_t *errors);
ast_node_t *parser_parse(parser_t *p);
ast_node_t *parser_parse_program(parser_t *p);

#endif
