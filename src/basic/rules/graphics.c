/*
 * The graphics rules (docs/basic.md, "The screen"), for the statements
 * with coordinates in parentheses:
 *   PSET [image,] [STEP] (x, y) [, colour]       (PRESET the same)
 *   LINE [image,] [[STEP] (x1, y1)] - [STEP] (x2, y2) [, [colour] [, [B | BF] [, style]]]
 *   CIRCLE [image,] [STEP] (x, y), radius [, [colour] [, [start] [, [end] [, [aspect] [, F]]]]]
 *   PAINT [image,] [STEP] (x, y) [, [colour | pattern] [, border]]
 *   DRAW [image,] commands
 *   GET [image,] [STEP] (x1, y1) - [STEP] (x2, y2), image
 *   PUT [image,] [STEP] (x, y), image [, [(x1, y1) - [STEP] (x2, y2)] [, mode]]
 *   VIEW [SCREEN] [(x1, y1) - (x2, y2) [, [fill] [, border]]]
 *   WINDOW [SCREEN] [(x1, y1) - (x2, y2)]
 * An image is drawn on instead of the screen; PSET, LINE, CIRCLE, PAINT
 * and DRAW keep it in their node's body, an operand there (walk.c).
 * A point written STEP is relative: to where the last drawing ended, or
 * for LINE's second point to its first. LINE without a start point (or
 * with STEP alone) starts where the last drawing ended, as in FreeBASIC.
 * B, BF and F are plain words, not keywords; so are PUT's modes TRANS,
 * ALPHA, ADD and CUSTOM.
 */
#include "basic/rules/rules.h"
#include "lib/lib.h"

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
 * Checks an image a statement draws on: a number or a string cannot be
 * one, EXPECTED POINTER, as fbc says, at once.
 *
 * @param p      the parser
 * @param image  the image's expression
 * @return       it
 */
static ast_node_t *image_checked(parser_t *p, ast_node_t *image) {
    bool literal = image->kind == AST_NUMBER || image->kind == AST_STRING;
    if (literal && !(image->flags & AST_HALTED)) {
        parser_raise(p, BASIC_ERR_EXPECTED_POINTER, image->line);
    }
    return image;
}

/**
 * Reads the image a statement draws on or reads, if one comes before its
 * point: "image," where no "(" or STEP comes. Where the source was
 * stopped for a parse error right after it (lexer_halted), the statement
 * ends there, so that the analysis checks the image first, as fbc does
 * (PUT n: EXPECTED POINTER for an n that is no pointer).
 *
 * @param p  the parser
 * @return   the image's expression, or NULL for the screen
 */
static ast_node_t *image_in_front(parser_t *p) {
    token_type_t next = lexer_peek(&p->lx).type;
    if (next == TOK_PAREN_OPEN || next == TOK_STEP || lexer_halted(&p->lx)) {
        return NULL;
    }
    ast_node_t *image = image_checked(p, rule_expression(p));
    if (!lexer_halted(&p->lx)) {
        lexer_match(&p->lx, TOK_COMMA);
    }
    return image;
}

/**
 * Whether a statement ends after the image in front of its point, the
 * source stopped there (image_in_front).
 *
 * @param p      the parser
 * @param image  the image read, or NULL
 * @return       true if it does
 */
static bool cut_after_image(const parser_t *p, const ast_node_t *image) {
    return image && lexer_halted(&p->lx);
}

/**
 * Reads the image PSET, LINE, CIRCLE or PAINT draws on, if one comes
 * before its point, into its node's body.
 *
 * @param p     the parser
 * @param node  the statement
 * @return      false if the statement ends there (cut_after_image)
 */
static bool drawn_on(parser_t *p, ast_node_t *node) {
    node->body = image_in_front(p);
    return !cut_after_image(p, node->body);
}

/**
 * Reads PSET [image,] [STEP] (x, y) [, colour], or PRESET the same.
 *
 * @param p  the parser
 * @return   its PSET node, AST_PRESET for PRESET
 */
ast_node_t *rule_pset(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_PSET, t.line);
    node->flags      = t.type == TOK_PRESET ? AST_PRESET : 0;
    if (!drawn_on(p, node)) {
        return node;
    }
    node->a = point(p, step(p));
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
 * Reads LINE [image,] [[STEP] (x1, y1)] - [STEP] (x2, y2) [, [colour]
 * [, [B | BF] [, style]]]. Where "-" comes first there is no image, as
 * in fbc.
 *
 * @param p  the parser
 * @return   its LINE node
 */
ast_node_t *rule_line(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_LINE, t.line);
    if (lexer_peek(&p->lx).type != TOK_MINUS && !drawn_on(p, node)) {
        return node;
    }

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
 * Reads CIRCLE [image,] [STEP] (x, y), radius [, [colour] [, [start]
 * [, [end] [, [aspect] [, F]]]]].
 *
 * @param p  the parser
 * @return   its CIRCLE node: a the centre, b the radius followed by the
 *           angles and aspect given, c the colour
 */
ast_node_t *rule_circle(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_CIRCLE, t.line);
    if (!drawn_on(p, node)) {
        return node;
    }
    node->a = point(p, step(p));
    lexer_match(&p->lx, TOK_COMMA);
    node->b = rule_expression(p);
    circle_options(p, node);
    return node;
}

/**
 * Reads PAINT [image,] [STEP] (x, y) [, [colour | pattern] [, border]].
 *
 * @param p  the parser
 * @return   its PAINT node: a the point, c the colour or pattern, d the
 *           border
 */
ast_node_t *rule_paint(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_PAINT, t.line);
    if (!drawn_on(p, node)) {
        return node;
    }
    node->a = point(p, step(p));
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
 * Whether a token is one of PUT's mode words, written in any letters.
 *
 * @param p     the parser
 * @param t     the token
 * @param word  the word, in capitals
 * @return      true if it is
 */
static bool mode_word(const parser_t *p, token_t t, const char *word) {
    ast_node_t name = { .text = p->lx.source + t.offset, .length = t.length };
    return t.type == TOK_IDENTIFIER && parser_same_name(&name, word, (uint32_t)strlen(word));
}

/**
 * Reads the value ALPHA or ADD may have after a comma.
 *
 * @param p     the parser
 * @param mode  the PUT_MODE: gets the value as b, and BLEND for ALPHA's
 */
static void mode_value(parser_t *p, ast_node_t *mode) {
    if (lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        mode->b = rule_expression(p);
        if (mode->whole == PUT_ALPHA) {
            mode->whole = PUT_BLEND;
        }
    }
}

/**
 * Reads a PUT mode: PSET, PRESET, AND, OR, XOR, TRANS, ALPHA [, alpha],
 * ADD [, alpha] or CUSTOM, function [, parameter]. Anything else is
 * SYNTAX, as in fbc.
 *
 * @param p     the parser
 * @param mode  the PUT_MODE, which gets it
 */
static void put_mode(parser_t *p, ast_node_t *mode) {
    static const struct {
        const char *word;
        put_mode_t  mode;
    } words[] = {
        { "TRANS",  PUT_TRANS  },
        { "ALPHA",  PUT_ALPHA  },
        { "ADD",    PUT_ADD    },
        { "CUSTOM", PUT_CUSTOM },
    };

    static const token_type_t keywords[] = { TOK_PSET, TOK_PRESET, TOK_AND, TOK_OR, TOK_XOR };
    token_t                   t          = lexer_next(&p->lx);
    for (int i = 0; i < 5; i++) {
        if (t.type == keywords[i]) {
            mode->whole = PUT_PSET + i; /* in put_mode_t's order */
            return;
        }
    }
    int i = 0;
    while (i < 4 && !mode_word(p, t, words[i].word)) {
        i++;
    }
    if (i == 4) {
        parser_raise(p, BASIC_ERR_SYNTAX, t.line);
    }

    /* CUSTOM names its FUNCTION, and may give it a parameter. */
    mode->whole = words[i].mode;
    if (mode->whole != PUT_CUSTOM) {
        mode_value(p, mode);
        return;
    }
    lexer_match(&p->lx, TOK_COMMA);
    mode->b = rule_expression(p);
    if (lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        mode->c = rule_expression(p);
    }
}

/**
 * Makes a PUT_MODE node.
 *
 * @param p     the parser
 * @param mode  the mode it starts with
 * @param line  its line
 * @return      the node
 */
static ast_node_t *mode_node(parser_t *p, put_mode_t mode, uint32_t line) {
    ast_node_t *node = parser_node(p, AST_PUT_MODE, line);
    node->whole      = mode;
    return node;
}

/**
 * Reads the start PUT and DRAW STRING share: [image,] [STEP] (x, y),
 * then what is put or drawn, into a node of theirs with a PUT_MODE of
 * the mode they draw in if none is given. Cut short after the image
 * (no b) for a parse error (cut_after_image).
 *
 * @param p     the parser
 * @param kind  the node's kind
 * @param mode  the mode if none is given
 * @param line  the statement's line
 * @return      the node: a the image, b the POINT, c what is put, d the mode
 */
static ast_node_t *image_drawing(parser_t *p, ast_kind_t kind, put_mode_t mode, uint32_t line) {
    ast_node_t *node = parser_node(p, kind, line);
    node->a          = image_in_front(p);
    if (cut_after_image(p, node->a)) {
        return node;
    }
    node->b = point(p, step(p));
    lexer_match(&p->lx, TOK_COMMA);
    node->c = rule_expression(p);
    node->d = mode_node(p, mode, line);
    return node;
}

/**
 * Reads DRAW STRING [image,] [STEP] (x, y), text [, [colour] [, [font]
 * [, mode]]], DRAW and STRING taken. The mode is TRANS if not given.
 *
 * @param p     the parser
 * @param line  DRAW's line
 * @return      its DRAW_STRING node
 */
static ast_node_t *draw_string(parser_t *p, uint32_t line) {
    ast_node_t *node = image_drawing(p, AST_DRAW_STRING, PUT_TRANS, line);
    if (!node->b || !lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        return node;
    }
    if (rule_starts_operand(p)) {
        node->d->a = rule_expression(p);
    }
    if (!lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        return node;
    }
    if (rule_starts_operand(p)) {
        node->d->d = rule_expression(p);
    }
    if (lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        put_mode(p, node->d);
    }
    return node;
}

/**
 * Reads DRAW [image,] commands, or DRAW STRING, FreeBASIC's drawing of
 * text. As in fbc, the first expression is the image if a comma follows.
 *
 * @param p  the parser
 * @return   its DRAW node: a the commands, body the image or NULL; or a
 *           DRAW_STRING
 */
ast_node_t *rule_draw(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    if (lexer_optional_match(&p->lx, TOK_STRING, NULL)) {
        return draw_string(p, t.line);
    }
    ast_node_t *node = parser_node(p, AST_DRAW, t.line);
    node->a          = rule_expression(p);
    if (lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        node->body = image_checked(p, node->a);
        node->a    = rule_expression(p);
    }
    return node;
}

/**
 * Reads VIEW PRINT after VIEW: as a statement, VIEW PRINT [top TO bottom];
 * as a function, VIEW PRINT(), which gives the rows. A top without TO is
 * SYNTAX ERROR, as in fbc.
 *
 * @param p         the parser
 * @param line      VIEW's line
 * @param function  whether it is the function
 * @return          its VIEW_PRINT node: a and b the rows, or NULL
 */
static ast_node_t *view_print(parser_t *p, uint32_t line, bool function) {
    ast_node_t *node = parser_node(p, AST_VIEW_PRINT, line);
    lexer_match(&p->lx, TOK_PRINT);
    if (function) {
        if (!lexer_optional_match(&p->lx, TOK_PAREN_OPEN, NULL)) {
            parser_raise(p, BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, lexer_line(&p->lx));
        }
        lexer_match(&p->lx, TOK_PAREN_CLOSE);
        return node;
    }

    if (!rule_starts_operand(p)) {
        return node;
    }
    node->a = rule_expression(p);
    if (!lexer_optional_match(&p->lx, TOK_TO, NULL)) {
        parser_raise(p, BASIC_ERR_SYNTAX, lexer_line(&p->lx));
    }
    node->b = rule_expression(p);
    return node;
}

/**
 * Reads VIEW PRINT() in an expression.
 *
 * @param p  the parser
 * @return   its VIEW_PRINT node
 */
ast_node_t *rule_view_print_function(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    return view_print(p, t.line, true);
}

/**
 * Reads VIEW [SCREEN] [(x1, y1) - (x2, y2) [, [fill] [, border]]], the
 * graphics VIEW, or WINDOW [SCREEN] [(x1, y1) - (x2, y2)]. Without the
 * corners each sets back what it set. A "-" missing between them is
 * EXPECTED '-', as fbc says. VIEW PRINT is the text's view.
 *
 * @param p  the parser
 * @return   its VIEW or WINDOW node: a the corners' POINTs or NULL,
 *           AST_SCREEN for SCREEN; a VIEW's c the fill colour, d the border's
 */
ast_node_t *rule_view(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    if (t.type == TOK_VIEW && lexer_peek(&p->lx).type == TOK_PRINT) {
        return view_print(p, t.line, false);
    }
    ast_node_t *node = parser_node(p, t.type == TOK_VIEW ? AST_VIEW : AST_WINDOW, t.line);
    if (lexer_optional_match(&p->lx, TOK_SCREEN, NULL)) {
        node->flags = AST_SCREEN;
    }
    if (lexer_peek(&p->lx).type != TOK_PAREN_OPEN) {
        return node;
    }

    /* The corners. */
    node->a = point(p, false);
    if (!lexer_optional_match(&p->lx, TOK_MINUS, NULL)) {
        parser_raise(p, BASIC_ERR_EXPECTED_MINUS, lexer_line(&p->lx));
    }
    node->a->next = point(p, false);

    /* A VIEW's colours, either left out. */
    if (node->kind != AST_VIEW || !lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        return node;
    }
    if (rule_starts_operand(p)) {
        node->c = rule_expression(p);
    }
    if (lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        node->d = rule_expression(p);
    }
    return node;
}

/**
 * Reads two points with "-" between them, the second of which may be
 * written STEP: GET's, and the part of an image PUT puts.
 *
 * @param p      the parser
 * @param first  the first point
 * @return       it, with the second as next
 */
static ast_node_t *point_pair(parser_t *p, ast_node_t *first) {
    lexer_match(&p->lx, TOK_MINUS);
    first->next = point(p, step(p));
    return first;
}

/**
 * Reads GET [image,] [STEP] (x1, y1) - [STEP] (x2, y2), image: the
 * graphics statement, GET taken.
 *
 * @param p     the parser
 * @param line  GET's line
 * @return      its IMAGE_GET node
 */
static ast_node_t *image_get(parser_t *p, uint32_t line) {
    ast_node_t *node = parser_node(p, AST_IMAGE_GET, line);
    node->a          = image_in_front(p);
    if (cut_after_image(p, node->a)) {
        return node;
    }
    node->b = point_pair(p, point(p, step(p)));
    lexer_match(&p->lx, TOK_COMMA);
    node->c = rule_expression(p);
    return node;
}

/**
 * Reads PUT [image,] [STEP] (x, y), image [, [(x1, y1) - [STEP] (x2, y2)]
 * [, mode]]: the graphics statement, PUT taken. The mode is XOR if not
 * given; after the part, its comma may end the statement.
 *
 * @param p     the parser
 * @param line  PUT's line
 * @return      its IMAGE_PUT node
 */
static ast_node_t *image_put(parser_t *p, uint32_t line) {
    ast_node_t *node = image_drawing(p, AST_IMAGE_PUT, PUT_XOR, line);
    if (!node->b || !lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        return node;
    }
    if (lexer_peek(&p->lx).type == TOK_PAREN_OPEN) {
        node->d->a = point_pair(p, point(p, false));
        if (!lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
            return node;
        }
    }
    put_mode(p, node->d);
    return node;
}

/**
 * Reads the graphics GET or PUT, which has no "#" after it, as in fbc.
 *
 * @param p  the parser, at GET or PUT
 * @return   its IMAGE_GET or IMAGE_PUT node
 */
ast_node_t *rule_image_get_put(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    return t.type == TOK_GET ? image_get(p, t.line) : image_put(p, t.line);
}
