/*
 * The grammar rules (objectquel's Rules), one per file in this directory,
 * and the parts of the parser they share (parser.c).
 *
 * Every rule starts at the first token of what it reads (a statement's
 * keyword, an expression's first token) and stops right after it, leaving
 * the token that follows for whoever called it. Rules raise SYNTAX through
 * lexer_match and parser_raise.
 */
#ifndef SIXTYFOUR_BASIC_RULES_H
#define SIXTYFOUR_BASIC_RULES_H

#include "basic/parser.h"

/* What ends a block, told by the statement that starts with it. */
typedef enum {
    BLOCK_END_NONE,
    BLOCK_END_NEXT,
    BLOCK_END_LOOP,
    BLOCK_END_WEND,
    BLOCK_END_ELSE,
    BLOCK_END_ELSEIF,
    BLOCK_END_IF, /* END IF */
    BLOCK_END_CASE,
    BLOCK_END_SELECT,
    BLOCK_END_SUB,
    BLOCK_END_FUNCTION,
    BLOCK_END_WITH,
    BLOCK_END_SCOPE,
    BLOCK_END_CONSTRUCTOR,
    BLOCK_END_DESTRUCTOR,
    BLOCK_END_PROPERTY,
    BLOCK_END_OPERATOR,
    BLOCK_END_NAMESPACE,
    BLOCK_END_EXTERN,
} block_end_t;

#define BLOCK_ENDS(end) (1u << (end))

/* The parser's own parts (parser.c). */
__attribute__((noreturn)) void parser_raise(parser_t *p, basic_error_code_t code, uint32_t line);
__attribute__((noreturn)) void parser_unexpected(parser_t *p);
__attribute__((noreturn)) void parser_junk(parser_t *p);
ast_node_t                    *parser_node(parser_t *p, ast_kind_t kind, uint32_t line);
ast_node_t                    *parser_name(parser_t *p, ast_kind_t kind);
token_t                        parser_name_token(parser_t *p);
bool                           parser_at_member_keyword(parser_t *p);
token_t                        parser_member_token(parser_t *p);
void                           parser_expect_free_name(parser_t *p);
void                           parser_expect_unmarked(parser_t *p, basic_error_code_t code);
bool               parser_same_name(const ast_node_t *node, const char *text, uint32_t length);
ast_node_t        *parser_statement(parser_t *p);
ast_node_t        *parser_body(parser_t *p, uint32_t ends);
basic_error_code_t parser_misplaced_end(block_end_t end, uint32_t ends);
ast_node_t        *parser_statements(parser_t *p, uint32_t ends);
ast_node_t        *parser_declarations_body(parser_t *p, block_end_t end, basic_error_code_t error);
basic_error_code_t parser_declarations_only(const parser_t *p);
block_end_t        parser_block_end(const parser_t *p);
void parser_end_block(parser_t *p, block_end_t end, basic_error_code_t unclosed, uint32_t line);
bool parser_at_statement_end(const parser_t *p);
bool parser_at_line_end(const parser_t *p);
void parser_skip_separators(parser_t *p);
void parser_top_level(parser_t *p, uint32_t line);
token_type_t      parser_after_group(parser_t *p);
ast_node_t       *parser_field_name(parser_t *p, ast_kind_t kind);
ast_node_t       *rule_reference(parser_t *p);
bool              parser_own_field(const parser_t *p, token_t t);
const ast_node_t *parser_find_type(const parser_t *p, const ast_node_t *name);
ast_node_t       *rule_members_at(parser_t *p, ast_node_t *record, lexer_state_t *before);
ast_node_t       *rule_member_declaration(parser_t *p, bool rtti);
ast_node_t       *rule_declare(parser_t *p);
ast_node_t       *rule_linkage(parser_t *p);

/* Expressions (expression.c, primary.c). */
ast_node_t *rule_expression(parser_t *p);
ast_node_t *rule_primary(parser_t *p);
ast_node_t *rule_prefixed(parser_t *p);
ast_node_t *rule_swap(parser_t *p);
ast_node_t *rule_peek(parser_t *p);
ast_node_t *rule_poke(parser_t *p);
ast_node_t *rule_mid(parser_t *p);
ast_node_t *rule_lset(parser_t *p);
ast_node_t *rule_erase(parser_t *p);
void        rule_expect_unsuffixed(parser_t *p, token_type_t keyword);
bool        rule_starts_operand(const parser_t *p);
ast_node_t *rule_arguments(parser_t *p, uint32_t *flags);
ast_node_t *rule_members(parser_t *p, ast_node_t *record);
ast_node_t *rule_with_record(parser_t *p);
ast_node_t *rule_named(parser_t *p);
ast_node_t *rule_base(parser_t *p);
ast_node_t *rule_initializer(parser_t *p);
ast_node_t *rule_record_values(parser_t *p);
ast_node_t *rule_calls(parser_t *p, ast_node_t *callee);
ast_node_t *rule_expression_list(parser_t *p);
ast_node_t *rule_expression_above_comparison(parser_t *p);
ast_node_t *rule_expression_before_equal(parser_t *p);

/* NEW and DELETE (allocate.c). */
ast_node_t *rule_new(parser_t *p);
ast_node_t *rule_delete(parser_t *p);

/* Conversions and IIF (conversion.c). */
token_type_t rule_conversion_type(token_type_t keyword);
ast_node_t  *rule_conversion(parser_t *p);
ast_node_t  *rule_iif(parser_t *p);
void         rule_expect_no_macro(parser_t *p);
bool         rule_is_type_name(token_type_t type);
bool         rule_starts_type(token_type_t type);
bool         rule_is_type_keyword(token_type_t type);
ast_node_t  *rule_type_name(parser_t *p, ast_kind_t kind);
ast_node_t  *rule_colour_macro(parser_t *p);

/* Declarations (declaration.c). */
token_type_t rule_type(parser_t *p, ast_node_t **name, bool *readonly);
void         rule_set_type(ast_node_t *node, token_type_t type, ast_node_t *name, bool readonly);
void         rule_typed(parser_t *p, ast_node_t *node);
void         rule_result_type(parser_t *p, ast_node_t *node);
ast_node_t  *rule_dim(parser_t *p);
ast_node_t  *rule_redim(parser_t *p);
ast_node_t  *rule_var(parser_t *p);
ast_node_t  *rule_extern_names(parser_t *p, uint32_t line);
ast_node_t  *rule_const(parser_t *p);
ast_node_t  *rule_parameters(parser_t *p);
ast_node_t  *rule_type_declaration(parser_t *p);
ast_node_t  *rule_enum(parser_t *p);
bool         rule_alias(parser_t *p, token_t *name);

/* Statements, one rule each. */
ast_node_t *rule_print(parser_t *p);
ast_node_t *rule_write(parser_t *p);
ast_node_t *rule_width(parser_t *p, bool function);
ast_node_t *rule_input(parser_t *p);
ast_node_t *rule_target(parser_t *p);
ast_node_t *rule_targets(parser_t *p);
ast_node_t *rule_string(parser_t *p);
ast_node_t *rule_pset(parser_t *p);
ast_node_t *rule_line(parser_t *p);
ast_node_t *rule_circle(parser_t *p);
ast_node_t *rule_paint(parser_t *p);
ast_node_t *rule_view(parser_t *p);
ast_node_t *rule_view_print_function(parser_t *p);
ast_node_t *rule_draw(parser_t *p);
ast_node_t *rule_image_get_put(parser_t *p);
ast_node_t *rule_file_number(parser_t *p);
ast_node_t *rule_open(parser_t *p);
ast_node_t *rule_close(parser_t *p);
ast_node_t *rule_get_put(parser_t *p, bool expression);
ast_node_t *rule_seek(parser_t *p);
ast_node_t *rule_data(parser_t *p);
ast_node_t *rule_read(parser_t *p);
ast_node_t *rule_restore(parser_t *p);
ast_node_t *rule_show(parser_t *p);
ast_node_t *rule_assignment(parser_t *p);
ast_node_t *rule_converted_assignment(parser_t *p);
ast_node_t *rule_base_statement(parser_t *p);
ast_node_t *rule_result(parser_t *p);
ast_node_t *rule_if(parser_t *p);
ast_node_t *rule_for(parser_t *p);
ast_node_t *rule_do(parser_t *p);
ast_node_t *rule_while(parser_t *p);
ast_node_t *rule_with(parser_t *p);
ast_node_t *rule_scope(parser_t *p);
ast_node_t *rule_namespace(parser_t *p);
ast_node_t *rule_using(parser_t *p);
ast_node_t *rule_extern(parser_t *p);
void        rule_lib(parser_t *p);
ast_node_t *rule_indexes(parser_t *p, ast_node_t *string);
ast_node_t *rule_select(parser_t *p);
ast_node_t *rule_procedure(parser_t *p);
ast_node_t *rule_static_procedure(parser_t *p);
ast_node_t *rule_virtual_procedure(parser_t *p);
bool        rule_is_const_procedure(parser_t *p);
bool        rule_is_procedure(token_type_t type);
ast_node_t *rule_jump(parser_t *p);
ast_node_t *rule_error(parser_t *p);
bool        rule_is_command(token_type_t type);
ast_node_t *rule_command(parser_t *p);
void        rule_command_values(parser_t *p, ast_node_t *node);
bool        rule_at_sixtyfour(const parser_t *p);
ast_node_t *rule_sixtyfour_statement(parser_t *p);
ast_node_t *rule_sixtyfour_value(parser_t *p);

#endif
