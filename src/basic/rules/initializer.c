/*
 * The initializer rule: the starting value of a DIM or of a TYPE's field,
 * and the values of TYPE<name>(...). Besides an expression it may be, as
 * in FreeBASIC:
 *   {1, 2, 3}          an array's elements, a list per dimension:
 *                      {{1, 2}, {3, 4}}
 *   (1, "A")           a record's fields in order; also "(5)", the first
 *                      field, when the parentheses hold the whole value
 * Each value in them is an initializer again: {(1, 2), (3, 4)}.
 */
#include "basic/rules/rules.h"

/**
 * Reads the values of an initializer list, up to its closing token.
 *
 * @param p      the parser, after the opening token
 * @param close  the closing token
 * @return       the values, as a list
 */
static ast_node_t *values(parser_t *p, token_type_t close) {
    ast_list_t list;
    ast_list_init(&list);
    do {
        ast_list_add(&list, rule_initializer(p));
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    lexer_match(&p->lx, close);
    return list.first;
}

/**
 * Whether parentheses that follow hold a whole value: the ")" ends it,
 * as in "(1, 2)" or "(5)", unlike "(1 + 2) * 3".
 *
 * @param p  the parser, before the "("
 * @return   true if they do
 */
static bool whole_value(parser_t *p) {
    token_type_t after = parser_after_group(p);
    return after == TOK_COMMA || after == TOK_PAREN_CLOSE || after == TOK_BRACE_CLOSE
           || after == TOK_COLON || after == TOK_NEWLINE || after == TOK_SOURCE_END
           || after == TOK_ELSE;
}

/**
 * Reads an initializer: an expression, {elements}, or (fields).
 *
 * @param p  the parser
 * @return   the expression, a LIST, or a RECORD (flags INITIALIZER)
 */
ast_node_t *rule_initializer(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (t.type == TOK_BRACE_OPEN) {
        lexer_next(&p->lx);
        ast_node_t *node = parser_node(p, AST_LIST, t.line);
        node->a          = values(p, TOK_BRACE_CLOSE);
        return node;
    }
    if (t.type == TOK_PAREN_OPEN && whole_value(p)) {
        lexer_next(&p->lx);
        ast_node_t *node = parser_node(p, AST_RECORD, t.line);
        node->flags      = AST_PARENS | AST_INITIALIZER;
        node->a          = values(p, TOK_PAREN_CLOSE);
        return node;
    }
    return rule_expression(p);
}
