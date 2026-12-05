/*
 * The PRINT, WRITE and WIDTH rules (docs/basic.md, "The screen" and
 * "Drives and files"):
 *   PRINT [#n,] items     values separated by ";" (joined) and "," (to
 *                         the next zone); a separator at the end keeps
 *                         the line open. "?" is PRINT already in the lexer.
 *                         SPC(n) and TAB(n), each followed by ";", move
 *                         on; USING format; formats the values after it.
 *   WRITE [#n,] values    values separated by commas, written for INPUT
 *                         to read back: a PRINT node with AST_WRITE.
 *   WIDTH ...             the screen's, a file's or a device's width, as
 *                         a statement or a function (rule_width).
 * With #n they write to an open file instead of the screen. They are read
 * as fbc's cPrintStmt, cWriteStmt and cWidthStmt read them
 * (parser-quirk-file.bas, parser-quirk-console.bas).
 */
#include "basic/rules/rules.h"

/**
 * Reads a file number after "#", for PRINT #, WRITE # and WIDTH #: EXPECTED
 * FILE NUMBER EXPRESSION without one, as fbc says.
 *
 * @param p  the parser, after the "#"
 * @return   the number's expression
 */
static ast_node_t *hashed_number(parser_t *p) {
    if (!lexer_halted(&p->lx) && !rule_starts_operand(p)) {
        parser_raise(p, BASIC_ERR_EXPECTED_FILE_NUMBER, lexer_line(&p->lx));
    }
    return rule_expression(p);
}

/**
 * Reads PRINT #'s or WRITE #'s file number and the comma after it, if the
 * statement has one.
 *
 * @param p     the parser
 * @param node  the PRINT: gets the number in c
 */
static void print_file(parser_t *p, ast_node_t *node) {
    if (lexer_optional_match(&p->lx, TOK_HASH, NULL)) {
        node->c = hashed_number(p);
        lexer_match(&p->lx, TOK_COMMA);
    }
}

/**
 * Makes the node for a separator between PRINT's items.
 *
 * @param p  the parser
 * @param t  the separator's token, already taken
 * @return   its SEPARATOR node
 */
static ast_node_t *separator(parser_t *p, token_t t) {
    ast_node_t *node = parser_node(p, AST_SEPARATOR, t.line);
    node->op         = t.type;
    return node;
}

/**
 * Reads WRITE [#n,] [values], as fbc's cWriteStmt: a value may be left
 * out before a comma (an empty SEPARATOR stands for it), and values that
 * end with a comma end the line without a line end (AST_STAY).
 *
 * @param p  the parser
 * @return   its PRINT node, with AST_WRITE
 */
ast_node_t *rule_write(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_PRINT, t.line);
    node->flags |= AST_WRITE;
    if (lexer_optional_match(&p->lx, TOK_HASH, NULL)) {
        node->c = hashed_number(p);
        lexer_match(&p->lx, TOK_COMMA);
    }

    /* Values or none, each but the last followed by a comma. */
    ast_list_t values;
    ast_list_init(&values);
    for (;;) {
        token_t     comma = { 0 };
        ast_node_t *value = rule_starts_operand(p) ? rule_expression(p) : NULL;
        bool        more  = lexer_optional_match(&p->lx, TOK_COMMA, &comma);
        if (!value && !more) {
            node->flags |= values.first ? AST_STAY : 0;
            break;
        }
        ast_list_add(&values, value ? value : separator(p, comma));
        if (!more) {
            break;
        }
    }
    node->a = values.first;
    return node;
}

/**
 * Raises EXPECTED ';' where PRINT needs one, unless the source stops there
 * (lexer_halted).
 *
 * @param p  the parser
 */
static void expect_semicolon(parser_t *p) {
    if (!lexer_halted(&p->lx)) {
        parser_raise(p, BASIC_ERR_EXPECTED_SEMICOLON, lexer_line(&p->lx));
    }
}

/**
 * Reads USING format; after its keyword: the format, then ";".
 *
 * @param p  the parser, after USING
 * @param t  the USING token
 * @return   its SEPARATOR, op TOK_USING
 */
static ast_node_t *using_item(parser_t *p, token_t t) {
    ast_node_t *node = separator(p, t);
    node->a          = rule_expression(p);
    if (!lexer_optional_match(&p->lx, TOK_SEMICOLON, NULL)) {
        expect_semicolon(p);
    }
    return node;
}

/**
 * Reads one of PRINT's items: SPC(n) or TAB(n), a value, or nothing.
 *
 * @param p  the parser
 * @return   its node (a SEPARATOR for SPC and TAB), or NULL for none
 */
static ast_node_t *print_item(parser_t *p) {
    token_t t;
    if (lexer_optional_match(&p->lx, TOK_SPC, &t) || lexer_optional_match(&p->lx, TOK_TAB, &t)) {
        ast_node_t *node = separator(p, t);
        if (!lexer_halted(&p->lx) && lexer_peek(&p->lx).type != TOK_PAREN_OPEN) {
            parser_raise(p, BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, lexer_line(&p->lx));
        }
        lexer_match(&p->lx, TOK_PAREN_OPEN);
        node->a = rule_expression(p);
        lexer_match(&p->lx, TOK_PAREN_CLOSE);
        return node;
    }
    return rule_starts_operand(p) && !lexer_halted(&p->lx) ? rule_expression(p) : NULL;
}

/**
 * Checks the separator after one of PRINT's items as fbc does: only ";"
 * after SPC(n) or TAB(n), or once USING has been given; there, ";" after
 * no value at all is INVALID DATA TYPES.
 *
 * @param p      the parser
 * @param item   the item, NULL for none
 * @param using  whether USING came before
 */
static void check_separator(parser_t *p, const ast_node_t *item, bool using) {
    token_type_t next   = lexer_peek(&p->lx).type;
    bool         moves  = item && item->kind == AST_SEPARATOR;
    bool         comma  = next == TOK_COMMA;
    bool         either = comma || next == TOK_SEMICOLON;
    if ((comma && using) || (moves && next != TOK_SEMICOLON)) {
        expect_semicolon(p);
    }
    if (either && using && !item) {
        parser_raise(p, BASIC_ERR_INVALID_DATA_TYPES, lexer_line(&p->lx));
    }
}

/**
 * Reads PRINT [#n,] [items]: each item may start with USING format; (only
 * once), and is SPC(n), TAB(n), a value or nothing, then ";" or "," for
 * another; without one the statement ends.
 *
 * @param p  the parser
 * @return   its PRINT node
 */
ast_node_t *rule_print(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_PRINT, t.line);
    ast_list_t  items;
    ast_list_init(&items);
    print_file(p, node);

    bool using = false;
    for (;;) {
        token_t u;
        if (lexer_optional_match(&p->lx, TOK_USING, &u)) {
            if (using) {
                parser_raise(p, BASIC_ERR_EXPECTED_END_OF_LINE, u.line); /* as fbc */
            }
            ast_list_add(&items, using_item(p, u));
            using = true;
        }

        /* The item, then its separator; with none the statement ends. */
        ast_node_t *item = print_item(p);
        check_separator(p, item, using);
        if (item) {
            ast_list_add(&items, item);
        }
        token_type_t next = lexer_peek(&p->lx).type;
        if (next != TOK_SEMICOLON && next != TOK_COMMA) {
            break;
        }
        ast_list_add(&items, separator(p, lexer_next(&p->lx)));
    }
    node->a = items.first;
    return node;
}

/**
 * Reads the operands of WIDTH as fbc's cWidthStmt does: LPRINT width;
 * #n [, width]; , rows; or a value and [, another]: a device's name and
 * its width, or the screen's columns and rows.
 *
 * @param p     the parser
 * @param node  the WIDTH: gets op, a and b
 */
static void width_operands(parser_t *p, ast_node_t *node) {
    if (lexer_optional_match(&p->lx, TOK_LPRINT, NULL)) {
        node->op = TOK_LPRINT;
        node->b  = rule_expression(p);
        return;
    }
    if (lexer_optional_match(&p->lx, TOK_HASH, NULL)) {
        node->op = TOK_HASH;
        node->a  = hashed_number(p);
    } else if (lexer_peek(&p->lx).type != TOK_COMMA) {
        node->a = rule_expression(p);
    } else {
        lexer_next(&p->lx);
        node->b = rule_expression(p);
        return;
    }
    if (lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        node->b = rule_expression(p);
    }
}

/**
 * Reads WIDTH, as a statement or as a function. The function on its own,
 * or as WIDTH(), gives the screen's size; otherwise its operands are
 * between parentheses.
 *
 * @param p          the parser
 * @param function   whether it is a function
 * @return           its WIDTH node
 */
ast_node_t *rule_width(parser_t *p, bool function) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_WIDTH, t.line);
    node->op         = TOK_NONE;
    if (!function) {
        width_operands(p, node);
        return node;
    }

    /* A function: WIDTH and WIDTH() ask for the screen's size. */
    if (!lexer_optional_match(&p->lx, TOK_PAREN_OPEN, NULL)
        || lexer_optional_match(&p->lx, TOK_PAREN_CLOSE, NULL)) {
        return node;
    }
    width_operands(p, node);
    lexer_match(&p->lx, TOK_PAREN_CLOSE);
    return node;
}
