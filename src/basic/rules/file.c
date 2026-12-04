/*
 * The file rules (docs/basic.md, "Drives and files"):
 *   OPEN name FOR INPUT | OUTPUT | APPEND AS [#]n
 *   CLOSE [[#]n, ...]           without numbers: every open file
 * OUTPUT and APPEND are read here so that FreeBASIC programs parse; the
 * semantic analysis turns them away while drives are read-only. INPUT #
 * and PRINT # are read by their statements' own rules.
 */
#include "basic/rules/rules.h"

/**
 * Reads a file number, with or without "#" in front.
 *
 * @param p  the parser
 * @return   its expression
 */
ast_node_t *rule_file_number(parser_t *p) {
    lexer_optional_match(&p->lx, TOK_HASH, NULL);
    return rule_expression(p);
}

/**
 * Reads OPEN name FOR mode AS [#]n.
 *
 * @param p  the parser
 * @return   its OPEN node: a the name, op the mode, b the number
 */
ast_node_t *rule_open(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_OPEN, t.line);
    node->a          = rule_expression(p);

    /* FOR INPUT, OUTPUT or APPEND. */
    lexer_match(&p->lx, TOK_FOR);
    token_t mode = lexer_next(&p->lx);
    if (mode.type != TOK_INPUT && mode.type != TOK_OUTPUT && mode.type != TOK_APPEND) {
        parser_raise(p, BASIC_ERR_SYNTAX, mode.line);
    }
    node->op = mode.type;

    lexer_match(&p->lx, TOK_AS);
    node->b = rule_file_number(p);
    return node;
}

/**
 * Reads CLOSE, with the numbers of the files to close, if any.
 *
 * @param p  the parser
 * @return   its CLOSE node: a the numbers
 */
ast_node_t *rule_close(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_CLOSE, t.line);
    if (parser_at_statement_end(p)) {
        return node;
    }

    ast_list_t list;
    ast_list_init(&list);
    do {
        ast_list_add(&list, rule_file_number(p));
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    node->a = list.first;
    return node;
}
