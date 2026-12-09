/*
 * BASIC's semantic analysis (objectquel's SemanticAnalyzer): checks that a
 * parsed program makes sense, before any of it runs, and notes on the
 * tree what each name stands for and the type of every expression.
 *
 * It runs a series of passes over the tree, each one a visitor in
 * visitors/ with a single concern:
 *   1. validate_placement  statements where they may stand: EXIT FOR in a
 *                          FOR, RETURN value in a FUNCTION, DIM SHARED in
 *                          the main program;
 *   2. collect_types       the TYPEs and their fields, which may be used
 *                          before they are written;
 *   3. collect_procedures  the SUBs and FUNCTIONs, likewise;
 *   4. collect_labels      the labels, per SUB, FUNCTION and main program;
 *   5. resolve_symbols     declarations and scopes: every name to its
 *                          symbol (VARIABLE NOT DECLARED, DUPLICATED
 *                          DEFINITION, ARGUMENT COUNT MISMATCH, UNDEFINED
 *                          LABEL), every field to its TYPE's;
 *   6. validate_jumps      GOTO only to a label in its own block or one
 *                          around it, never into a block;
 *   7. check_types         the types of values (TYPE MISMATCH), and the
 *                          built-ins' arguments.
 * The first error raises (errors.h), with its line.
 */
#ifndef SIXTYFOUR_BASIC_SEMANTIC_H
#define SIXTYFOUR_BASIC_SEMANTIC_H

#include <stdbool.h>
#include "basic/ast/ast.h"
#include "basic/errors.h"
#include "basic/symbols.h"

typedef struct {
    symbols_t      *symbols; /* the main program's symbols; at READY., kept between lines */
    ast_arena_t    *arena;   /* where everything else is taken from: scopes, labels, the
                               symbols of procedures and blocks */
    basic_error_t  *errors;
    bool            prompt;    /* a line typed at READY. */
    symbol_t       *labels;    /* the main program's labels */
    const symbol_t *within;    /* the TYPE whose member procedure or body is analyzed, or NULL */
    symbol_t       *procedure; /* the SUB or FUNCTION check_types is in, or NULL */
    const scope_t  *scope;     /* the scope resolve_symbols is in, where TYPEs are looked for
                               first (semantic_type); NULL for the main program's */

    /* An error that fbc reports later than where it is found (a label's,
     * at END SUB or the end of the source): code 0 for none. */
    basic_error_code_t deferred;
    uint32_t           deferred_line; /* the line it is reported on, 0 for none */
    uint32_t           deferred_at;   /* errors on this line or after give way to it */
} semantic_t;

/* What declares a name, for semantic_expect_free_name. */
typedef enum {
    SEMANTIC_NAME_OTHER,     /* a CONST */
    SEMANTIC_NAME_DIM,       /* a variable or array */
    SEMANTIC_NAME_PROCEDURE, /* a SUB or FUNCTION */
    SEMANTIC_NAME_PARAMETER, /* a parameter */
    SEMANTIC_NAME_LABEL,     /* a label */
} semantic_name_t;

void semantic_init(semantic_t *s, symbols_t *symbols, ast_arena_t *arena, bool prompt,
                   basic_error_t *errors);
void semantic_analyze(semantic_t *s, ast_node_t *program);
__attribute__((noreturn)) void semantic_raise_early(semantic_t *s, basic_error_code_t code,
                                                    uint32_t line);
__attribute__((noreturn)) void semantic_raise(semantic_t *s, basic_error_code_t code,
                                              uint32_t line);
bool                           semantic_again(basic_error_t *e);
void                           semantic_done(basic_error_t *e);
void semantic_defer(semantic_t *s, basic_error_code_t code, uint32_t line, uint32_t at);
void semantic_expect_arguments(semantic_t *s, const symbol_t *proc, const ast_node_t *args,
                               uint32_t line);
__attribute__((noreturn)) void semantic_cut(semantic_t *s, const ast_node_t *node,
                                            basic_error_code_t cut_short);
basic_type_t                   semantic_keyword_type(token_type_t keyword);
bool                           semantic_fold(const ast_node_t *node, double *value);
bool                           semantic_known_bounds(const ast_node_t *range);
bool                           semantic_constant(const ast_node_t *node);
void                           semantic_fold_constant(symbol_t *sym, const ast_node_t *decl);
const symbol_t                *semantic_record(semantic_t *s, const ast_node_t *typed);
const symbol_t                *semantic_pointee(semantic_t *s, const ast_node_t *typed);
const symbol_t                *semantic_enum(const ast_node_t *typed);
symbol_t                      *semantic_type(semantic_t *s, const ast_node_t *name);
scope_t                       *semantic_scope(const semantic_t *s);
symbol_t                      *semantic_namespace(semantic_t *s, const ast_node_t *name);
symbol_t                      *semantic_inner_enum(const symbol_t *type, const ast_node_t *name);
void semantic_expect_free_name(semantic_t *s, const ast_node_t *named, semantic_name_t how);
void semantic_expect_no_namespace(semantic_t *s, const ast_node_t *named, semantic_name_t how);
void semantic_expect_typed(semantic_t *s, const ast_node_t *node);
bool semantic_byref(const ast_node_t *param);
bool semantic_whole_number(token_type_t type);
bool semantic_same_parameters(semantic_t *s, const ast_node_t *a, const ast_node_t *b);
bool semantic_same_signature(semantic_t *s, const ast_node_t *a, const ast_node_t *b);
bool semantic_readonly(const ast_node_t *node);
void semantic_expect_const_self(semantic_t *s, const symbol_t *method, const ast_node_t *record,
                                uint32_t line);
void semantic_access(semantic_t *s, const symbol_t *member, basic_error_code_t code, uint32_t line);
bool semantic_constructed(const symbol_t *type);
bool semantic_initialized(const symbol_t *type);
bool semantic_copy_made(const symbol_t *type);
bool semantic_destructed(const symbol_t *type);
void semantic_expect_concrete(semantic_t *s, const symbol_t *type, uint32_t line);

#endif
