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
    if (lexer_peek(&p->lx).type == TOK_HASH) {
        node->c = rule_file_number(p);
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
        node->flags = AST_LINE_INPUT;
    }
    source(p, node);

    /* The variables; LINE INPUT fills exactly one. */
    node->b = rule_targets(p, node->flags & AST_LINE_INPUT);
    return node;
}
