/*
 * The procedure rule: SUB name [(parameters)] ... END SUB, and FUNCTION
 * name [(parameters)] AS type ... END FUNCTION (docs/basic.md, "SUBs and
 * FUNCTIONs"). They stand in the program itself, never inside a block, and
 * cannot be typed at READY.
 */
#include "basic/rules/rules.h"

/**
 * Reads a SUB or FUNCTION, up to its END SUB or END FUNCTION.
 *
 * @param p  the parser
 * @return   its SUB or FUNCTION node
 */
ast_node_t *rule_procedure(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    parser_top_level(p, t.line);

    /* The name, the parameters, and a FUNCTION's result type. */
    bool        sub  = t.type == TOK_SUB;
    ast_node_t *node = parser_name(p, sub ? AST_SUB : AST_FUNCTION);
    node->line       = t.line;
    node->a          = rule_parameters(p);
    if (!sub) {
        lexer_match(&p->lx, TOK_AS);
        node->op = rule_type(p, &node->c);
    }

    /* The statements, up to the matching END. */
    block_end_t end = sub ? BLOCK_END_SUB : BLOCK_END_FUNCTION;
    node->body      = parser_body(p, BLOCK_ENDS(end));
    parser_end_block(p, end, sub ? BASIC_ERR_EXPECTED_END_SUB : BASIC_ERR_EXPECTED_END_FUNCTION,
                     node->line);
    return node;
}
