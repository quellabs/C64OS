/*
 * The PRINT and WRITE rules (docs/basic.md, "The screen" and "Drives and
 * files"):
 *   PRINT [#n,] items     values separated by ";" (joined) and "," (to
 *                         the next zone); a separator at the end keeps
 *                         the line open. "?" is PRINT already in the lexer.
 *   WRITE [#n,] values    values separated by commas, written for INPUT
 *                         to read back: a PRINT node with AST_WRITE.
 * With #n they write to an open file instead of the screen.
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
 * Reads WRITE [#n,] [values].
 *
 * @param p  the parser
 * @return   its PRINT node, with AST_WRITE
 */
ast_node_t *rule_write(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_PRINT, t.line);
    node->flags |= AST_WRITE;
    if (lexer_peek(&p->lx).type == TOK_HASH) {
        node->c = rule_file_number(p);
        if (parser_at_statement_end(p)) {
            return node;
        }
        lexer_match(&p->lx, TOK_COMMA);
    }

    ast_list_t values;
    ast_list_init(&values);
    if (!parser_at_statement_end(p)) {
        do {
            ast_list_add(&values, rule_expression(p));
        } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    }
    node->a = values.first;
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
        } else if (after_value || !rule_starts_operand(p)) {
            parser_junk(p); /* EXPECTED END-OF-LINE, as fbc says */
        } else {
            ast_list_add(&items, rule_expression(p));
            after_value = true;
        }
    }
    node->a = items.first;
    return node;
}
