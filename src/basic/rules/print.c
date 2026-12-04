/*
 * The PRINT rule (docs/basic.md, "The screen"): values separated by ";"
 * (joined) and "," (to the next zone); a separator at the end keeps the
 * line open. "?" is PRINT already in the lexer. PRINT #n, ... writes to
 * an open file instead.
 */
#include "basic/rules/rules.h"

/**
 * Makes the node for a separator between PRINT's items.
 *
 * @param p  the parser
 * @param t  the separator's token, already taken
 * @return   its SEPARATOR node
 */
static ast_node_t *separator(parser_t *p, token_t t) {
    ast_node_t *node = parser_node(p, AST_SEPARATOR, t.line);
    node->op         = t.type;
    return node;
}

/**
 * Reads PRINT [items].
 *
 * @param p  the parser
 * @return   its PRINT node
 */
ast_node_t *rule_print(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_PRINT, t.line);
    ast_list_t  items;
    ast_list_init(&items);
    if (lexer_peek(&p->lx).type == TOK_HASH) {
        node->c = rule_file_number(p);
        lexer_match(&p->lx, TOK_COMMA);
    }

    /* Values and separators in any order, but no two values side by side. */
    bool after_value = false;
    while (!parser_at_statement_end(p)) {
        token_t next = lexer_peek(&p->lx);
        if (next.type == TOK_SEMICOLON || next.type == TOK_COMMA) {
            ast_list_add(&items, separator(p, lexer_next(&p->lx)));
            after_value = false;
        } else if (after_value) {
            parser_raise(p, BASIC_ERR_SYNTAX, next.line);
        } else {
            ast_list_add(&items, rule_expression(p));
            after_value = true;
        }
    }
    node->a = items.first;
    return node;
}
