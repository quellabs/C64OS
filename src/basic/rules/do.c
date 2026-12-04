/*
 * The DO rule: DO [WHILE | UNTIL condition], the loop's statements, and
 * LOOP [WHILE | UNTIL condition]. The condition is tested at the top or at
 * the bottom, not both; without one the loop runs until EXIT DO.
 */
#include "basic/rules/rules.h"

/**
 * Reads a WHILE or UNTIL condition if one is next.
 *
 * @param p     the parser
 * @param node  the DO: gets the condition, and op TOK_WHILE or TOK_UNTIL
 * @return      true if there was one
 */
static bool condition(parser_t *p, ast_node_t *node) {
    token_type_t t = lexer_peek(&p->lx).type;
    if (t != TOK_WHILE && t != TOK_UNTIL) {
        return false;
    }
    lexer_next(&p->lx);
    node->op = t;
    node->a  = rule_expression(p);
    return true;
}

/**
 * Reads a DO loop, up to its LOOP.
 *
 * @param p  the parser
 * @return   its DO node
 */
ast_node_t *rule_do(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_DO, t.line);
    bool        top  = condition(p, node);

    node->body = parser_body(p, BLOCK_ENDS(BLOCK_END_LOOP));
    parser_end_block(p, BLOCK_END_LOOP, BASIC_ERR_DO_WITHOUT_LOOP, node->line);

    /* A condition at the bottom, but not at both ends. */
    uint32_t line = lexer_line(&p->lx);
    if (condition(p, node)) {
        if (top) {
            parser_raise(p, BASIC_ERR_SYNTAX, line);
        }
        node->flags = AST_TEST_AT_END;
    }
    return node;
}
