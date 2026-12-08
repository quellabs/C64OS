/*
 * The graphics rules (docs/basic.md, "The screen"), for the statements
 * with coordinates in parentheses:
 *   PSET [STEP] (x, y) [, colour]       (PRESET the same)
 *   LINE [[STEP] (x1, y1)] - [STEP] (x2, y2) [, [colour] [, [B | BF] [, style]]]
 *   CIRCLE [STEP] (x, y), radius [, [colour] [, [start] [, [end] [, [aspect] [, F]]]]]
 *   PAINT [STEP] (x, y) [, [colour | pattern] [, border]]
 *   DRAW commands
 * A point written STEP is relative: to where the last drawing ended, or
 * for LINE's second point to its first. LINE without a start point (or
 * with STEP alone) starts where the last drawing ended, as in FreeBASIC.
 * B, BF and F are plain words, not keywords.
 */
#include "basic/rules/rules.h"

/**
 * Reads a point: (x, y).
 *
 * @param p         the parser
 * @param relative  whether STEP came before it
 * @return          its POINT node, AST_STEP if relative
 */
static ast_node_t *point(parser_t *p, bool relative) {
    token_t     t    = lexer_match(&p->lx, TOK_PAREN_OPEN);
    ast_node_t *node = parser_node(p, AST_POINT, t.line);
    node->flags      = relative ? AST_STEP : 0;
    node->a          = rule_expression(p);
    lexer_match(&p->lx, TOK_COMMA);
    node->b = rule_expression(p);
    lexer_match(&p->lx, TOK_PAREN_CLOSE);
    return node;
}

/**
 * Takes STEP, if it comes next.
 *
 * @param p  the parser
 * @return   whether it did
 */
static bool step(parser_t *p) {
    return lexer_optional_match(&p->lx, TOK_STEP, NULL);
}

/**
 * Reads PSET [STEP] (x, y) [, colour], or PRESET the same.
 *
 * @param p  the parser
 * @return   its PSET node, AST_PRESET for PRESET
 */
ast_node_t *rule_pset(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_PSET, t.line);
    node->flags      = t.type == TOK_PRESET ? AST_PRESET : 0;
    node->a          = point(p, step(p));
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
 * Reads what may follow LINE's points: ", colour", ", colour, B",
 * ", , BF, style" and so on. Each part may be left out, after its comma
 * too (", 1,"), as fbc takes each only if it starts there.
 *
 * @param p     the parser
 * @param node  the LINE: gets the colour (c), the box word and the style (d)
 */
static void line_options(parser_t *p, ast_node_t *node) {
    if (!lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        return;
    }
    if (rule_starts_operand(p)) {
        node->c = rule_expression(p);
    }
    if (!lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        return;
    }
    if (lexer_peek(&p->lx).type == TOK_IDENTIFIER) {
        box(p, node);
    }
    if (lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        node->d = rule_expression(p);
    }
}

/**
 * Reads LINE [[STEP] (x1, y1)] - [STEP] (x2, y2) [, [colour] [, [B | BF]
 * [, style]]].
 *
 * @param p  the parser
 * @return   its LINE node
 */
ast_node_t *rule_line(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_LINE, t.line);

    /* The start point may be left out: "LINE -(x, y)", "LINE STEP -(x, y)". */
    if (lexer_peek(&p->lx).type != TOK_MINUS) {
        bool relative = step(p);
        if (lexer_peek(&p->lx).type == TOK_PAREN_OPEN) {
            node->a = point(p, relative);
        }
    }
    lexer_match(&p->lx, TOK_MINUS);
    node->b = point(p, step(p));
    line_options(p, node);
    return node;
}

/**
 * Reads one of CIRCLE's values that may be left out, after its comma:
 * the expression, or an OMITTED in its place.
 *
 * @param p  the parser
 * @return   the node
 */
static ast_node_t *circle_value(parser_t *p) {
    if (rule_starts_operand(p)) {
        return rule_expression(p);
    }
    return parser_node(p, AST_OMITTED, lexer_line(&p->lx));
}

/**
 * Reads what may follow CIRCLE's radius: ", colour, start, end, aspect,
 * F", each but F left out as it may be.
 *
 * @param p     the parser
 * @param node  the CIRCLE: gets the colour (c), the angles and the
 *              aspect after the radius, and AST_FILLED for F
 */
static void circle_options(parser_t *p, ast_node_t *node) {
    if (!lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        return;
    }
    if (rule_starts_operand(p)) {
        node->c = rule_expression(p);
    }

    /* The start and end angles and the aspect, in a list after the radius. */
    ast_node_t *last = node->b;
    for (int i = 0; i < 3 && lexer_optional_match(&p->lx, TOK_COMMA, NULL); i++) {
        last->next = circle_value(p);
        last       = last->next;
    }

    /* After the aspect's comma only F may come. */
    if (lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        token_t     word = lexer_match(&p->lx, TOK_IDENTIFIER);
        const char *s    = p->lx.source + word.offset;
        if (word.length != 1 || (s[0] | 0x20) != 'f') {
            parser_raise(p, BASIC_ERR_SYNTAX, word.line);
        }
        node->flags = AST_FILLED;
    }
}

/**
 * Reads CIRCLE [STEP] (x, y), radius [, [colour] [, [start] [, [end]
 * [, [aspect] [, F]]]]].
 *
 * @param p  the parser
 * @return   its CIRCLE node: a the centre, b the radius followed by the
 *           angles and aspect given, c the colour
 */
ast_node_t *rule_circle(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_CIRCLE, t.line);
    node->a          = point(p, step(p));
    lexer_match(&p->lx, TOK_COMMA);
    node->b = rule_expression(p);
    circle_options(p, node);
    return node;
}

/**
 * Reads PAINT [STEP] (x, y) [, [colour | pattern] [, border]].
 *
 * @param p  the parser
 * @return   its PAINT node: a the point, c the colour or pattern, d the
 *           border
 */
ast_node_t *rule_paint(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_PAINT, t.line);
    node->a          = point(p, step(p));
    if (lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        if (rule_starts_operand(p)) {
            node->c = rule_expression(p);
        }
        if (lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
            node->d = rule_expression(p);
        }
    }
    return node;
}

/**
 * Reads DRAW commands. DRAW STRING, FreeBASIC's text drawing, is not
 * there yet: SYNTAX.
 *
 * @param p  the parser
 * @return   its DRAW node: a the commands
 */
ast_node_t *rule_draw(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    if (lexer_peek(&p->lx).type == TOK_STRING) {
        parser_raise(p, BASIC_ERR_SYNTAX, t.line);
    }
    ast_node_t *node = parser_node(p, AST_DRAW, t.line);
    node->a          = rule_expression(p);
    return node;
}
