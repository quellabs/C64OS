/*
 * The WITH rule: WITH record, the block's statements, and END WITH. In the
 * block, ".field" stands for a field of that record (rule_with_record).
 * And the SCOPE rule: SCOPE, statements, END SCOPE, a block whose names
 * are its own, as FreeBASIC has it.
 */
#include "basic/rules/rules.h"

/**
 * Reads a WITH block, up to its END WITH.
 *
 * @param p  the parser
 * @return   its WITH node
 */
ast_node_t *rule_with(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_WITH, t.line);

    /* The block's variable for the record has no name, so none can clash. */
    node->text   = p->lx.source + t.offset;
    node->length = 0;
    node->a      = rule_expression(p);

    node->body = parser_body(p, BLOCK_ENDS(BLOCK_END_WITH));
    parser_end_block(p, BLOCK_END_WITH, BASIC_ERR_EXPECTED_END_WITH, node->line);
    return node;
}

/**
 * Reads a SCOPE block, up to its END SCOPE.
 *
 * @param p  the parser
 * @return   its SCOPE node
 */
ast_node_t *rule_scope(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_SCOPE, t.line);
    node->body       = parser_body(p, BLOCK_ENDS(BLOCK_END_SCOPE));
    parser_end_block(p, BLOCK_END_SCOPE, BASIC_ERR_EXPECTED_END_SCOPE, node->line);
    return node;
}
