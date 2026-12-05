/*
 * The data rules (docs/basic.md, "Data in the program"):
 *   DATA value, ...       numbers (with a sign if negative) and strings
 *   READ variable, ...    takes the next values, in order
 *   RESTORE [label]       READ starts again, at the first DATA after the
 *                         label (or the program's first DATA)
 */
#include "basic/rules/rules.h"

/**
 * Reads one DATA value: a number, perhaps with a sign, or a string.
 *
 * @param p  the parser
 * @return   its NUMBER or STRING node
 */
static ast_node_t *value(parser_t *p) {
    token_t sign  = { .type = TOK_NONE };
    bool    minus = lexer_optional_match(&p->lx, TOK_MINUS, &sign);
    if (!minus) {
        lexer_optional_match(&p->lx, TOK_PLUS, &sign);
    }

    /* A string has no sign; a number takes it into its value. */
    token_t t = lexer_peek(&p->lx);
    if (t.type == TOK_STRING_LITERAL && sign.type == TOK_NONE) {
        return rule_primary(p);
    }
    lexer_match(&p->lx, TOK_NUMBER);
    ast_node_t *node = parser_node(p, AST_NUMBER, t.line);
    node->number     = minus ? -t.number : t.number;
    node->numeric    = TOK_DOUBLE;
    return node;
}

/**
 * Reads DATA value, ...
 *
 * @param p  the parser
 * @return   its DATA node: a the values
 */
ast_node_t *rule_data(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_DATA, t.line);

    ast_list_t list;
    ast_list_init(&list);
    do {
        ast_list_add(&list, value(p));
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    node->a = list.first;
    return node;
}

/**
 * Reads one thing INPUT, LINE INPUT or READ fills, as fbc reads it
 * (cVarOrDeref): one operand without operators around it, which is a
 * variable, an element or a field, or anything fbc lets these statements
 * fill, checked once its kind is known (check_types). What starts no
 * operand, or a sign or NOT, is EXPECTED IDENTIFIER.
 *
 * @param p  the parser
 * @return   the operand
 */
ast_node_t *rule_target(parser_t *p) {
    token_t t    = lexer_peek(&p->lx);
    bool    sign = t.type == TOK_MINUS || t.type == TOK_PLUS || t.type == TOK_NOT;
    if (!lexer_halted(&p->lx) && (sign || !rule_starts_operand(p))) {
        parser_raise(p, BASIC_ERR_EXPECTED_IDENTIFIER, t.line);
    }
    return rule_primary(p);
}

/**
 * Reads the list INPUT or READ fills (rule_target), separated by commas.
 *
 * @param p  the parser
 * @return   the operands, as a list
 */
ast_node_t *rule_targets(parser_t *p) {
    ast_list_t list;
    ast_list_init(&list);
    do {
        ast_list_add(&list, rule_target(p));
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    return list.first;
}

/**
 * Reads READ variable, ...
 *
 * @param p  the parser
 * @return   its READ node: a the variables
 */
ast_node_t *rule_read(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_READ, t.line);
    node->a          = rule_targets(p);
    return node;
}

/**
 * Reads RESTORE [label].
 *
 * @param p  the parser
 * @return   its RESTORE node: text the label, if any
 */
ast_node_t *rule_restore(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    if (parser_at_statement_end(p)) {
        return parser_node(p, AST_RESTORE, t.line);
    }
    ast_node_t *node = parser_name(p, AST_RESTORE);
    node->line       = t.line;
    return node;
}
