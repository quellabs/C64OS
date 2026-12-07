/*
 * The INPUT rule (docs/basic.md, "The keyboard" and "Drives and files"),
 * read as fbc reads it (cInputStmt, cLineInputStmt):
 *   INPUT [;] ["prompt" ; | ,] a, b    values typed at the keyboard; "? "
 *                                      follows a ";", or no prompt
 *   LINE INPUT [;] [prompt ; | ,] s    a whole line, commas and all; the
 *                                      prompt any string, "? " after ";"
 *   INPUT #n, a, b / LINE INPUT #n, s  the same from an open file
 * A ";" after the keyword keeps the cursor on the line after the typing.
 * What is filled is read by rule_target.
 */
#include "basic/rules/rules.h"

/**
 * Reads the "," or ";" after a prompt, if there is one.
 *
 * @param p     the parser
 * @param node  the INPUT: gets the separator in op
 * @return      false, taking nothing, if there is neither
 */
static bool separator(parser_t *p, ast_node_t *node) {
    token_t t = lexer_peek(&p->lx);
    if (t.type != TOK_COMMA && t.type != TOK_SEMICOLON) {
        return false;
    }
    lexer_next(&p->lx);
    node->op = t.type;
    return true;
}

/**
 * Raises EXPECTED ',' OR ';' where a prompt's separator is missing, unless
 * the source stops there (lexer_halted).
 *
 * @param p  the parser
 */
static void expect_separator(parser_t *p) {
    if (!lexer_halted(&p->lx)) {
        parser_raise(p, BASIC_ERR_EXPECTED_COMMA_OR_SEMICOLON, lexer_line(&p->lx));
    }
}

/**
 * Reads INPUT's prompt, if there is one: a single string literal (fbc
 * joins none after it here), then "," or ";".
 *
 * @param p     the parser
 * @param node  the INPUT: gets the prompt in a, its separator in op
 */
static void input_prompt(parser_t *p, ast_node_t *node) {
    if (lexer_peek(&p->lx).type != TOK_STRING_LITERAL) {
        return;
    }
    node->a = rule_string(p);
    if (!separator(p, node)) {
        expect_separator(p);
    }
}

/**
 * Reads what LINE INPUT takes from the keyboard: an expression, which is
 * the prompt if "," or ";" follows it and else the string to fill, then
 * after a prompt the string to fill. A separator may come without a
 * prompt; nothing at all is EXPECTED ',' OR ';', as fbc says.
 *
 * @param p     the parser
 * @param node  the INPUT: gets the prompt in a, separator in op, string in b
 */
static void line_input(parser_t *p, ast_node_t *node) {
    if (!separator(p, node)) {
        if (parser_at_statement_end(p) || !rule_starts_operand(p)) {
            expect_separator(p);
        }
        ast_node_t *first = rule_expression(p);
        if (!separator(p, node)) {
            node->b = first;
            return;
        }
        node->a = first;
    }
    node->b = rule_target(p);
}

/**
 * Reads where INPUT # or LINE INPUT # reads from: "#n", then "," (fbc
 * takes ";" too).
 *
 * @param p     the parser
 * @param node  the INPUT: gets the file number in c
 */
static void file_source(parser_t *p, ast_node_t *node) {
    node->c = rule_file_number(p);
    if (!lexer_optional_match(&p->lx, TOK_SEMICOLON, NULL)) {
        lexer_match(&p->lx, TOK_COMMA);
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
    if (lexer_optional_match(&p->lx, TOK_SEMICOLON, NULL)) {
        node->flags |= AST_STAY;
    }

    /* From a file or the keyboard; LINE INPUT fills one string. */
    bool whole_line = node->flags & AST_LINE_INPUT;
    if (lexer_peek(&p->lx).type == TOK_HASH) {
        file_source(p, node);
        node->b = whole_line ? rule_target(p) : rule_targets(p);
    } else if (whole_line) {
        line_input(p, node);
    } else {
        input_prompt(p, node);
        node->b = rule_targets(p);
    }
    return node;
}
