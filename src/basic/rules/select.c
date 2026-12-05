/*
 * The SELECT rule: SELECT CASE value, then CASEs up to END SELECT. A CASE
 * lists tests separated by commas, each a value ("Q"), a range ("0" TO
 * "9") or a comparison (IS < " "); CASE ELSE takes everything else.
 */
#include "basic/rules/rules.h"

/**
 * Reads one test of a CASE.
 *
 * @param p  the parser
 * @return   its node: an expression, a RANGE or a CASE_IS
 */
static ast_node_t *test(parser_t *p) {
    token_t is;
    if (lexer_optional_match(&p->lx, TOK_IS, &is)) {
        ast_node_t *node  = parser_node(p, AST_CASE_IS, is.line);
        token_t     op    = lexer_next(&p->lx);
        bool        arrow = op.type == TOK_EQUAL && op.length == 2; /* "=>" compares nothing */
        if (op.type < TOK_EQUAL || op.type > TOK_GREATER_EQUAL || arrow) {
            parser_raise(p, BASIC_ERR_EXPECTED_RELATIONAL, op.line); /* fbc's hFBrelop2IRrelop */
        }
        node->op = op.type;
        node->a  = rule_expression(p);
        return node;
    }

    /* A value, or the lower end of a range. */
    ast_node_t *value = rule_expression(p);
    if (!lexer_optional_match(&p->lx, TOK_TO, NULL)) {
        return value;
    }
    ast_node_t *range = parser_node(p, AST_RANGE, value->line);
    range->a          = value;
    range->b          = rule_expression(p);
    return range;
}

/**
 * Reads one CASE: its tests, or ELSE, and its statements.
 *
 * @param p  the parser
 * @return   its CASE node
 */
static ast_node_t *case_clause(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_CASE, t.line);

    if (lexer_optional_match(&p->lx, TOK_ELSE, NULL)) {
        node->flags = AST_CASE_ELSE;
    } else {
        ast_list_t tests;
        ast_list_init(&tests);
        do {
            ast_list_add(&tests, test(p));
        } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
        node->a = tests.first;
    }

    node->body = parser_body(p, BLOCK_ENDS(BLOCK_END_CASE) | BLOCK_ENDS(BLOCK_END_SELECT));
    return node;
}

/**
 * Checks what follows a SELECT CASE's line where no CASE does: END
 * SELECT, or the end of the source, which parser_end_block reports.
 * Another block end is EXPECTED 'END SELECT', anything else a STATEMENT
 * IN BETWEEN SELECT AND FIRST CASE, as fbc says.
 *
 * @param p  the parser
 */
static void expect_case(parser_t *p) {
    token_t     t   = lexer_peek(&p->lx);
    block_end_t end = parser_block_end(p);
    if (end == BLOCK_END_SELECT || t.type == TOK_SOURCE_END || lexer_halted(&p->lx)) {
        return;
    }
    parser_raise(
        p, end != BLOCK_END_NONE ? BASIC_ERR_EXPECTED_END_SELECT : BASIC_ERR_STATEMENT_BEFORE_CASE,
        t.line);
}

/**
 * Reads a SELECT CASE, up to its END SELECT.
 *
 * @param p  the parser
 * @return   its SELECT node
 */
ast_node_t *rule_select(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_SELECT, t.line);
    lexer_match(&p->lx, TOK_CASE);
    node->a = rule_expression(p);
    if (!parser_at_statement_end(p)) {
        parser_junk(p);
    }

    /* Only CASEs may follow, up to END SELECT. */
    ast_list_t cases;
    ast_list_init(&cases);
    parser_skip_separators(p);
    while (parser_block_end(p) == BLOCK_END_CASE) {
        ast_list_add(&cases, case_clause(p));
    }
    expect_case(p);
    node->body = cases.first;
    parser_end_block(p, BLOCK_END_SELECT, BASIC_ERR_EXPECTED_END_SELECT, node->line);
    return node;
}
