/*
 * The INPUT rule (docs/basic.md, "The keyboard" and "Drives and files"):
 *   INPUT ["prompt" ; | ,] a, b      values typed at the keyboard; ";"
 *                                    after the prompt adds "? ", "," not
 *   LINE INPUT ["prompt" ;] s        a whole line, commas and all
 *   INPUT #n, a, b / LINE INPUT #n, s  the same from an open file
 * The values go into variables or array elements, written as NAMEs.
 */
#include "basic/rules/rules.h"

/**
 * Reads where the values come from: "#n," for a file, or an optional
 * prompt and its separator for the keyboard.
 *
 * @param p     the parser
 * @param node  the INPUT: gets the file number in c, or the prompt in a
 *              and its separator in op
 */
static void source(parser_t *p, ast_node_t *node) {
    if (lexer_optional_match(&p->lx, TOK_HASH, NULL)) {
        node->c = rule_expression(p);
        lexer_match(&p->lx, TOK_COMMA);
        return;
    }

    token_t prompt = lexer_peek(&p->lx);
    if (prompt.type == TOK_STRING_LITERAL) {
        node->a        = rule_primary(p);
        token_t follow = lexer_next(&p->lx);
        if (follow.type != TOK_SEMICOLON && follow.type != TOK_COMMA) {
            parser_raise(p, BASIC_ERR_SYNTAX, follow.line);
        }
        node->op = follow.type;
    }
}

/**
 * Reads INPUT, or LINE INPUT (LINE taken by the caller's dispatch).
 *
 * @param p  the parser
 * @return   its INPUT node
 */
ast_node_t *rule_input(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_INPUT, t.line);
    if (t.type == TOK_LINE) {
        lexer_match(&p->lx, TOK_INPUT);
        node->flags = AST_LINE;
    }
    source(p, node);

    /* The variables; LINE INPUT fills exactly one. */
    ast_list_t targets;
    ast_list_init(&targets);
    do {
        ast_node_t *target = parser_name(p, AST_NAME);
        target->a          = rule_arguments(p, &target->flags);
        ast_list_add(&targets, target);
    } while (!(node->flags & AST_LINE) && lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    node->b = targets.first;
    return node;
}
