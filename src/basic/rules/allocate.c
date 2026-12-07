/*
 * The rules for NEW and DELETE, FreeBASIC's operators that make and
 * destroy values in memory the program takes for them:
 *
 *   NEW [(address)] type [(values) | [count] [{ ANY }]]
 *   DELETE [[]] pointer
 *
 * NEW gives a pointer to the type: a NEW node whose type is written as a
 * pointer's (op TOK_PTR, c the POINTEE), so that it points to what it
 * makes.
 */
#include "basic/rules/rules.h"

/**
 * Reads the values a NEW starts its value with, in parentheses: for a
 * TYPE the record TYPE<type>(values) makes, its constructor's arguments or
 * its fields' values; for any other type one value.
 *
 * @param p        the parser, at "("
 * @param pointee  the type
 * @return         the starting value; NULL for none, ()
 */
static ast_node_t *new_value(parser_t *p, ast_node_t *pointee) {
    token_t open = lexer_next(&p->lx);
    if (lexer_optional_match(&p->lx, TOK_PAREN_CLOSE, NULL)) {
        return NULL;
    }
    if (pointee->op != TOK_IDENTIFIER) {
        ast_node_t *value = rule_expression(p);
        lexer_match(&p->lx, TOK_PAREN_CLOSE); /* NEW INTEGER(1, 2): EXPECTED ')' */
        return value;
    }

    /* A record, as TYPE<type>(values) writes it. */
    ast_node_t *record = parser_node(p, AST_RECORD, open.line);
    record->op         = TOK_IDENTIFIER;
    record->c          = pointee->c;
    record->flags      = AST_PARENS;
    record->a          = rule_record_values(p);
    return record;
}

/**
 * Reads the count of a NEW type[count] and the {ANY} that may follow,
 * which leaves the memory as it is: any other starting values are THE
 * NEW[] OPERATOR ONLY SUPPORTS THE { ANY } INITIALIZATION, as fbc says.
 *
 * @param p     the parser, at "["
 * @param node  the NEW
 */
static void new_count(parser_t *p, ast_node_t *node) {
    lexer_next(&p->lx);
    node->b = rule_expression(p);
    lexer_match(&p->lx, TOK_BRACKET_CLOSE);
    node->flags |= AST_ARRAY;
    if (!lexer_optional_match(&p->lx, TOK_BRACE_OPEN, NULL)) {
        return;
    }
    if (!lexer_optional_match(&p->lx, TOK_ANY, NULL)) {
        parser_raise(p, BASIC_ERR_NEW_ARRAY_ANY_ONLY, lexer_line(&p->lx));
    }
    lexer_match(&p->lx, TOK_BRACE_CLOSE);
    node->flags |= AST_UNMADE;
}

/**
 * Reads NEW: where (in parentheses, for memory the program has), the
 * type, and its starting value or count. ANY alone is no type to make
 * (INVALID DATA TYPES, as fbc says).
 *
 * @param p  the parser, at NEW
 * @return   its NEW node
 */
ast_node_t *rule_new(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_NEW, t.line);
    if (lexer_optional_match(&p->lx, TOK_PAREN_OPEN, NULL)) {
        node->d = rule_expression(p); /* NEW(address) type */
        lexer_match(&p->lx, TOK_PAREN_CLOSE);
    }

    /* The type, as a pointer to it would be written. */
    if (lexer_peek(&p->lx).type == TOK_ANY && lexer_lookahead(&p->lx) != TOK_PTR) {
        parser_raise(p, BASIC_ERR_INVALID_DATA_TYPES, t.line);
    }
    ast_node_t *pointee = parser_node(p, AST_POINTEE, t.line);
    rule_typed(p, pointee);
    node->op = TOK_PTR;
    node->c  = pointee;

    /* Its starting value, or how many. */
    token_type_t next = lexer_peek(&p->lx).type;
    if (next == TOK_BRACKET_OPEN) {
        new_count(p, node);
    } else if (next == TOK_PAREN_OPEN) {
        node->a = new_value(p, pointee);
    }
    return node;
}

/**
 * Reads DELETE pointer, or DELETE[] pointer for what NEW type[count]
 * made.
 *
 * @param p  the parser, at DELETE
 * @return   its DELETE node
 */
ast_node_t *rule_delete(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_DELETE, t.line);
    if (lexer_optional_match(&p->lx, TOK_BRACKET_OPEN, NULL)) {
        lexer_match(&p->lx, TOK_BRACKET_CLOSE);
        node->flags |= AST_ARRAY;
    }
    node->a = rule_expression(p);
    return node;
}
