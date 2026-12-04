/*
 * The FOR rule: FOR name [AS type] = from TO to [STEP step], the loop's
 * statements, and NEXT [name]. With "AS type" the loop declares its
 * variable (docs/basic.md, "Declaring variables").
 */
#include "basic/rules/rules.h"

/**
 * Reads the loop variable: a DECL if FOR declares it, else a NAME.
 *
 * @param p  the parser
 * @return   its node
 */
static ast_node_t *variable(parser_t *p) {
    ast_node_t *node = parser_name(p, AST_NAME);
    if (lexer_optional_match(&p->lx, TOK_AS, NULL)) {
        node->kind = AST_DECL;
        node->op   = rule_type(p, &node->c);
    }
    return node;
}

/**
 * Takes NEXT and the loop's name after it, if written, which must be the
 * loop's own.
 *
 * @param p     the parser
 * @param node  the FOR it closes
 */
static void next(parser_t *p, const ast_node_t *node) {
    parser_end_block(p, BLOCK_END_NEXT, BASIC_ERR_EXPECTED_NEXT, node->line);

    token_t name;
    if (lexer_optional_match(&p->lx, TOK_IDENTIFIER, &name)
        && !parser_same_name(node->a, p->lx.source + name.offset, name.length)) {
        parser_raise(p, BASIC_ERR_NEXT_WITHOUT_FOR, name.line);
    }
}

/**
 * Reads a FOR loop, up to its NEXT.
 *
 * @param p  the parser
 * @return   its FOR node
 */
ast_node_t *rule_for(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_FOR, t.line);

    /* The variable and its range. */
    node->a = variable(p);
    lexer_match(&p->lx, TOK_EQUAL);
    node->b = rule_expression(p);
    lexer_match(&p->lx, TOK_TO);
    node->c = rule_expression(p);
    if (lexer_optional_match(&p->lx, TOK_STEP, NULL)) {
        node->d = rule_expression(p);
    }

    node->body = parser_body(p, BLOCK_ENDS(BLOCK_END_NEXT));
    next(p, node);
    return node;
}
