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
 * Reads the label a GOTO jumps to: a name, or a number, which fbc takes as
 * a label too (none can be defined, line numbers being no part of the
 * language: ONLY VALID IN -LANG ...).
 *
 * @param p  the parser, after GOTO
 * @return   the GOTO node, its text the label
 */
static ast_node_t *goto_target(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (t.type != TOK_NUMBER) {
        return parser_name(p, AST_GOTO);
    }
    lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_GOTO, t.line);
    node->text       = p->lx.source + t.offset;
    node->length     = t.length;
    return node;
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
        ast_node_t *node = goto_target(p);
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
