/*
 * The passes over the syntax tree (objectquel's Visitors), one per file in
 * this directory, and the walk they share (walk.c).
 *
 * A visitor is a set of hooks that ast_walk calls as it goes through a
 * list of statements: enter and leave around every node, and enter_block
 * and leave_block around every block of statements (a body, an IF's ELSE
 * part). Any hook may be NULL. When enter returns false the walk skips the
 * node's operands, but still goes into its blocks: a pass can handle a
 * statement's expressions itself and leave its blocks to the walk.
 *
 * print_tree writes a tree as text, one bracketed form per node, for tests
 * and for looking at what the parser made of a line:
 *
 *     FOR i AS INTEGER = 1 TO 3: PRINT i * 2; : NEXT
 *     (FOR (i INTEGER) 1 3 {(PRINT (* i 2) ;)})
 *
 * Expressions are (operator operands), names and numbers as written,
 * calls and indexes name(arguments); statements are (KEYWORD parts), with
 * a block's statements in { }.
 *
 * The other passes are the semantic analysis's (semantic.h).
 */
#ifndef SIXTYFOUR_BASIC_VISITORS_H
#define SIXTYFOUR_BASIC_VISITORS_H

#include <stdbool.h>
#include <stdint.h>
#include "basic/ast/ast.h"
#include "basic/semantic.h"

typedef struct ast_visitor ast_visitor_t;

struct ast_visitor {
    bool (*enter)(ast_visitor_t *v, ast_node_t *node);
    void (*leave)(ast_visitor_t *v, const ast_node_t *node);
    void (*enter_block)(ast_visitor_t *v, const ast_node_t *owner, ast_node_t *list);
    void (*leave_block)(ast_visitor_t *v, const ast_node_t *owner, ast_node_t *list);
};

/* How select_overload chooses: OPTIONAL gives NULL when none fits,
 * REQUIRED raises an error, BINARY is OPTIONAL for a binary OPERATOR. */
typedef enum {
    OVERLOAD_OPTIONAL,
    OVERLOAD_REQUIRED,
    OVERLOAD_BINARY,
} overload_mode_t;

/* fbc's scores for how well a value fits where a type is wanted
 * (symb.bi, FB_OVLPROC_MATCH_SCORE), and fbc's place of a record's type
 * among its types, which one of them takes away. */
#define CONVERT_CONV   260
#define CONVERT_CAST   520
#define CONVERT_HALF   780
#define CONVERT_TYPE   1040
#define CONVERT_FULL   1300
#define CONVERT_STRUCT 200
#define CONVERT_LEVEL  10 /* one step from a TYPE to its base (fbc: OvlMatchScore(1, 0)) */

void     ast_walk(ast_visitor_t *v, ast_node_t *list);
uint32_t print_tree(const ast_node_t *list, char *out, uint32_t size);

/* The semantic analysis's passes, in the order they run. */
void         validate_placement(semantic_t *s, ast_node_t *program);
void         collect_types(semantic_t *s, ast_node_t *program);
void         collect_block_types(semantic_t *s, scope_t *scope, ast_node_t *statements);
void         collect_procedures(semantic_t *s, ast_node_t *program);
void         collect_late_signature(semantic_t *s, ast_node_t *node);
bool         collect_late(const ast_node_t *node);
void         collect_late_method(semantic_t *s, const ast_node_t *decl);
void         collect_labels(semantic_t *s, ast_node_t *program);
void         resolve_labels(semantic_t *s, ast_node_t *program);
void         resolve_symbols(semantic_t *s, ast_node_t *program);
void         resolve_typeof_early(semantic_t *s, ast_node_t *typed);
void         resolve_using(semantic_t *s, scope_t *scope, const ast_node_t *node, bool quiet);
void         resolve_literal(semantic_t *s, ast_node_t *node);
void         resolve_typeof_as(semantic_t *s, ast_node_t *typed, const ast_node_t *decl);
void         validate_jumps(semantic_t *s, ast_node_t *program);
void         validate_procedure_jumps(semantic_t *s, ast_node_t *procedure);
void         check_types(semantic_t *s, ast_node_t *program);
void         layout(semantic_t *s, ast_node_t *program);
basic_type_t check_expression(semantic_t *s, ast_node_t *node);
symbol_t    *select_overload(semantic_t *s, symbol_t *list, const symbol_t *first, ast_node_t *args,
                             uint32_t line, overload_mode_t mode);
token_type_t numeric_keyword(const ast_node_t *node);
const symbol_t *enum_of(const ast_node_t *node);
token_type_t    value_keyword(const ast_node_t *node);
int             convert_rank(token_type_t want, token_type_t type);
int convert_score(token_type_t want, const symbol_t *record, token_type_t type, const symbol_t *of);
symbol_t   *cast_find(const symbol_t *type, token_type_t want, const symbol_t *record);
ast_node_t *cast_wrap(semantic_t *s, ast_node_t *node, symbol_t *cast);
bool        cast_to(semantic_t *s, ast_node_t *node, token_type_t want, const symbol_t *record);
symbol_t   *select_constructor(semantic_t *s, const symbol_t *record, const ast_node_t *value);
uint32_t    overload_most_parameters(const symbol_t *list, const symbol_t *first);
basic_error_code_t overload_unmatched(const ast_node_t *args, uint32_t most);
void               property_get(semantic_t *s, ast_node_t *member, bool indexed);
void               property_set(semantic_t *s, ast_node_t *member);
void               property_call(semantic_t *s, const ast_node_t *call);
symbol_t          *operator_global(semantic_t *s, token_type_t op, ast_node_t *args, uint32_t line);
symbol_t    *operator_member(semantic_t *s, const symbol_t *type, token_type_t op, ast_node_t *args,
                             uint32_t line);
void         operator_call(semantic_t *s, ast_node_t *node, symbol_t *op, ast_node_t *args);
void         operator_assign(semantic_t *s, ast_node_t *node, symbol_t *op);
uint32_t     fixed_length(semantic_t *s, const ast_node_t *typed);
void         fixed_declare(semantic_t *s, const ast_node_t *decl, symbol_t *sym);
void         fixed_declare_early(semantic_t *s, const ast_node_t *decl, symbol_t *sym);
bool         pointer_reaches_zstring(const ast_node_t *node);
bool         pointer_takes_text(const ast_node_t *param);
bool         pointer_byte(semantic_t *s, ast_node_t *node);
void         fixed_expect_passable(semantic_t *s, const ast_node_t *param);
void         fixed_read_whole(ast_node_t *node);
bool         fixed_reads_whole(token_type_t op);
void         fixed_expect_array(semantic_t *s, const symbol_t *param, const ast_node_t *arg);
void         fixed_cast(semantic_t *s, const ast_node_t *node);
uint64_t     size_of_type(semantic_t *s, const ast_node_t *typed);
token_type_t pointer_declared(token_type_t op);
const symbol_t *pointer_target(semantic_t *s, const ast_node_t *typed);
void            pointer_give_type(semantic_t *s, symbol_t *sym, const ast_node_t *typed);
bool            pointer_same(semantic_t *s, const ast_node_t *a, const ast_node_t *b);
uint64_t        pointer_size(semantic_t *s, const symbol_t *target);
basic_type_t    pointer_address_type(semantic_t *s, ast_node_t *node);
basic_type_t    pointer_deref_type(semantic_t *s, ast_node_t *node);
bool            pointer_incomplete(const symbol_t *target);
bool            pointer_index(semantic_t *s, ast_node_t *node);
bool            pointer_binary(semantic_t *s, ast_node_t *node);
void            pointer_compound(semantic_t *s, ast_node_t *node);
const symbol_t *pointer_any(semantic_t *s, uint32_t line);
const symbol_t *pointer_zstring(semantic_t *s, uint32_t line);
bool            pointer_procedure_address(semantic_t *s, ast_node_t *node);
void            pointer_choose(semantic_t *s, ast_node_t *value, const symbol_t *target);
symbol_t       *pointer_to_procedure(semantic_t *s, symbol_t *proc);
int64_t         vtable_slot(const symbol_t *proc);
void            vtable_make(semantic_t *s, symbol_t *type);
const symbol_t *pointer_expected(semantic_t *s, ast_node_t *node, uint32_t line);
uint64_t        size_of_symbol(semantic_t *s, const symbol_t *sym);
uint32_t        align_of_symbol(semantic_t *s, const symbol_t *sym);
void            size_lay_out_type(semantic_t *s, const symbol_t *type);
uint64_t        size_of_value(semantic_t *s, const ast_node_t *node);

#endif
