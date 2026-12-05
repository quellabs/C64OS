/*
 * The jump rule: the statements that leave or skip part of the program.
 * GOTO label, EXIT FOR/DO/WHILE/SUB/FUNCTION/CONSTRUCTOR/DESTRUCTOR/PROPERTY/
 * OPERATOR,
 * CONTINUE FOR/DO/WHILE,
 * RETURN [value], and END on its own (END IF and the others end blocks and
 * never reach here).
 */
#include "basic/rules/rules.h"

/**
 * Takes the kind of block EXIT or CONTINUE applies to.
 *
 * @param p     the parser
 * @param exit  true for EXIT, which may also leave a SUB or FUNCTION
 * @return      the block's keyword, such as TOK_FOR
 */
static token_type_t block_kind(parser_t *p, bool exit) {
    token_t t = lexer_next(&p->lx);
    switch (t.type) {
    case TOK_FOR:
    case TOK_DO:
    case TOK_WHILE:
        return t.type;
    case TOK_SUB:
    case TOK_FUNCTION:
    case TOK_CONSTRUCTOR:
    case TOK_DESTRUCTOR:
    case TOK_PROPERTY:
    case TOK_OPERATOR:
        if (exit) {
            return t.type;
        }
        break;
    default:
        break;
    }
    parser_raise(p, BASIC_ERR_SYNTAX, t.line);
}

/**
 * Reads GOTO, EXIT, CONTINUE, RETURN or END.
 *
 * @param p  the parser
 * @return   its node
 */
ast_node_t *rule_jump(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    switch (t.type) {
    case TOK_GOTO: {
        ast_node_t *node = parser_name(p, AST_GOTO);
        node->line       = t.line;
        return node;
    }
    case TOK_EXIT:
    case TOK_CONTINUE: {
        ast_node_t *node = parser_node(p, t.type == TOK_EXIT ? AST_EXIT : AST_CONTINUE, t.line);
        node->op         = block_kind(p, t.type == TOK_EXIT);
        return node;
    }
    case TOK_RETURN: {
        ast_node_t *node = parser_node(p, AST_RETURN, t.line);
        if (!parser_at_statement_end(p)) {
            node->a = rule_expression(p);
        }
        return node;
    }
    default:
        return parser_node(p, AST_END, t.line);
    }
}
