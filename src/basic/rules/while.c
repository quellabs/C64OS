/*
 * The WHILE rule: WHILE condition, the loop's statements, and WEND.
 */
#include "basic/rules/rules.h"

/**
 * Reads a WHILE loop, up to its WEND.
 *
 * @param p  the parser
 * @return   its WHILE node
 */
ast_node_t *rule_while(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_WHILE, t.line);
    node->a          = rule_expression(p);

    node->body = parser_body(p, BLOCK_ENDS(BLOCK_END_WEND));
    parser_end_block(p, BLOCK_END_WEND, BASIC_ERR_WHILE_WITHOUT_WEND, node->line);
    return node;
}
