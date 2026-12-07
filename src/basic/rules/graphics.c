/*
 * The graphics rules (docs/basic.md, "The screen"), for the statements
 * with coordinates in parentheses:
 *   PSET (x, y) [, colour]
 *   LINE [(x1, y1)] - (x2, y2) [, [colour] [, B | BF]]
 * LINE without a start point starts where the last drawing ended, as in
 * FreeBASIC. B and BF are plain words, not keywords.
 */
#include "basic/rules/rules.h"

/**
 * Reads a point: (x, y).
 *
 * @param p  the parser
 * @return   its POINT node
 */
static ast_node_t *point(parser_t *p) {
    token_t     t    = lexer_match(&p->lx, TOK_PAREN_OPEN);
    ast_node_t *node = parser_node(p, AST_POINT, t.line);
    node->a          = rule_expression(p);
    lexer_match(&p->lx, TOK_COMMA);
    node->b = rule_expression(p);
    lexer_match(&p->lx, TOK_PAREN_CLOSE);
    return node;
}

/**
 * Reads PSET (x, y) [, colour].
 *
 * @param p  the parser
 * @return   its PSET node
 */
ast_node_t *rule_pset(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_PSET, t.line);
    node->a          = point(p);
    if (lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        node->c = rule_expression(p);
    }
    return node;
}

/**
 * Takes LINE's box word: B, or BF for a filled box.
 *
 * @param p     the parser
 * @param node  the LINE: gets AST_BOX, and AST_FILLED for BF
 */
static void box(parser_t *p, ast_node_t *node) {
    token_t     word = lexer_match(&p->lx, TOK_IDENTIFIER);
    const char *s    = p->lx.source + word.offset;

    bool b      = (s[0] | 0x20) == 'b';
    bool filled = word.length == 2 && (s[1] | 0x20) == 'f';
    if (!b || (word.length != 1 && !filled)) {
        parser_raise(p, BASIC_ERR_SYNTAX, word.line);
    }
    node->flags = filled ? AST_BOX | AST_FILLED : AST_BOX;
}

/**
 * Reads LINE [(x1, y1)] - (x2, y2) [, [colour] [, B | BF]].
 *
 * @param p  the parser
 * @return   its LINE node
 */
ast_node_t *rule_line(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_LINE, t.line);

    /* The start point may be left out: "LINE -(x, y)". */
    if (lexer_peek(&p->lx).type == TOK_PAREN_OPEN) {
        node->a = point(p);
    }
    lexer_match(&p->lx, TOK_MINUS);
    node->b = point(p);

    /* ", colour", ", colour, B", or ", , B"; each may be left out, after
     * its comma too (", 1,"), as fbc takes each only if it starts there. */
    if (lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        if (rule_starts_operand(p)) {
            node->c = rule_expression(p);
        }
        if (lexer_optional_match(&p->lx, TOK_COMMA, NULL)
            && lexer_peek(&p->lx).type == TOK_IDENTIFIER) {
            box(p, node);
        }
    }
    return node;
}
