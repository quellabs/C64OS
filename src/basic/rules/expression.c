/*
 * The expression rule: operators and their precedence (docs/basic.md,
 * "Operators"), from the lowest level to the highest, as FreeBASIC's
 * parser-expr-binary.bas has them. Operands are read by rule_primary
 * (primary.c).
 *
 * Each binary level joins operands of the next level up by its operators,
 * from left to right. Above them come powers, whose operands may carry a
 * sign or NOT: "-" and "+" apply to a power ("-2 ^ 2" is -(2 ^ 2), "2 ^ -1
 * ^ 2" is 2 ^ -(1 ^ 2)), NOT to a comparison ("NOT a = b" is NOT (a = b),
 * and "1 + NOT 0" is 1 + (NOT 0)). An operator followed by "=" is no
 * operator here: it starts a compound assignment (x AND= 1). IS binds
 * between comparisons and "&": "r IS T = 0" is (r IS T) = 0.
 */
#include "basic/rules/rules.h"

#define LEVEL_OPERATORS 6

typedef struct {
    token_type_t operators[LEVEL_OPERATORS]; /* ends at TOK_NONE */
} level_t;

static const level_t levels[] = {
    { { TOK_ANDALSO, TOK_ORELSE } },
    { { TOK_XOR, TOK_EQV, TOK_IMP } },
    { { TOK_OR } },
    { { TOK_AND } },
    { { TOK_EQUAL, TOK_UNEQUAL, TOK_LESS, TOK_GREATER, TOK_LESS_EQUAL, TOK_GREATER_EQUAL } },
    { { TOK_AMPERSAND } },
    { { TOK_PLUS, TOK_MINUS } },
    { { TOK_SHL, TOK_SHR } },
    { { TOK_MOD } },
    { { TOK_BACKSLASH } },
    { { TOK_STAR, TOK_SLASH } },
};

#define LEVEL_COUNT      ((int)(sizeof levels / sizeof levels[0]))
#define LEVEL_COMPARISON 4

static ast_node_t *level(parser_t *p, int n);

/**
 * Whether the next token is one of a level's operators, and not the start
 * of a compound assignment (followed by "=").
 *
 * @param p  the parser
 * @param n  the level
 * @return   true if it is
 */
static bool at_operator(const parser_t *p, int n) {
    token_type_t t = lexer_peek(&p->lx).type;
    if (n != LEVEL_COMPARISON && lexer_lookahead(&p->lx) == TOK_EQUAL) {
        return false;
    }
    if (lexer_at_arrow(&p->lx)) {
        return false; /* "=>" assigns: it compares nothing */
    }
    if (n == LEVEL_COMPARISON && t == TOK_EQUAL && p->no_equal) {
        return false; /* STRING * 5 = "x": the starting value follows */
    }
    for (int i = 0; i < LEVEL_OPERATORS && levels[n].operators[i] != TOK_NONE; i++) {
        if (levels[n].operators[i] == t) {
            return true;
        }
    }
    return false;
}

/**
 * Makes an operator's node, once its operands are read. Its line is where
 * fbc reports an error in the operation (lexer_report_line), which on
 * continued lines may be after the operator's.
 *
 * @param p     the parser
 * @param kind  AST_UNARY or AST_BINARY
 * @param op    the operator's token
 * @param a     the (left) operand
 * @param b     the right operand, or NULL
 * @return      the node
 */
static ast_node_t *op_node(parser_t *p, ast_kind_t kind, token_t op, ast_node_t *a, ast_node_t *b) {
    ast_node_t *node = parser_node(p, kind, op.line);
    node->line       = lexer_report_line(&p->lx);
    node->op         = op.type;
    node->a          = a;
    node->b          = b;
    return node;
}

static ast_node_t *power(parser_t *p);

/**
 * Reads an operand of a power: a sign and a power, NOT and a comparison,
 * or an operand of its own (FreeBASIC's NegNotExpression).
 *
 * @param p  the parser
 * @return   its node
 */
static ast_node_t *signed_operand(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (t.type == TOK_MINUS || t.type == TOK_PLUS) {
        lexer_next(&p->lx);
        return op_node(p, AST_UNARY, t, power(p), NULL);
    }
    if (t.type == TOK_NOT) {
        lexer_next(&p->lx);
        return op_node(p, AST_UNARY, t, level(p, LEVEL_COMPARISON), NULL);
    }
    return rule_prefixed(p);
}

/**
 * Reads powers: operands joined by "^", from left to right.
 *
 * @param p  the parser
 * @return   their node
 */
static ast_node_t *power(parser_t *p) {
    ast_node_t *left = signed_operand(p);
    while (lexer_peek(&p->lx).type == TOK_CARET && lexer_lookahead(&p->lx) != TOK_EQUAL) {
        token_t op = lexer_next(&p->lx);
        left       = op_node(p, AST_BINARY, op, left, signed_operand(p));
    }
    return left;
}

/**
 * Reads an operand of a comparison: a concatenation, maybe followed by IS
 * and a type, which tests what TYPE its record is of, r IS Derived
 * (FreeBASIC's IsExpression, which does not repeat).
 *
 * @param p  the parser
 * @return   its node: the concatenation's, or an IS
 */
static ast_node_t *is_operand(parser_t *p) {
    ast_node_t *left = level(p, LEVEL_COMPARISON + 1);
    if (lexer_peek(&p->lx).type != TOK_IS) {
        return left;
    }
    token_t     op   = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_IS, op.line);
    node->a          = left;
    if (lexer_optional_match(&p->lx, TOK_ZSTRING, NULL)) {
        rule_set_type(node, TOK_ZSTRING, NULL,
                      false); /* no length needed: fbc checks the record first */
        return node;
    }
    rule_typed(p, node);
    return node;
}

/**
 * Reads the operand of a precedence level's operators: one of the next
 * level, or for comparisons one that IS may test.
 *
 * @param p  the parser
 * @param n  the level
 * @return   the operand's node
 */
static ast_node_t *operand(parser_t *p, int n) {
    return n == LEVEL_COMPARISON ? is_operand(p) : level(p, n + 1);
}

/**
 * Reads an expression from the given precedence level up: operands of
 * the next level joined by its operators, from left to right.
 *
 * @param p  the parser
 * @param n  the level, an index into levels; LEVEL_COUNT is power
 * @return   the expression's node
 */
static ast_node_t *level(parser_t *p, int n) {
    if (n == LEVEL_COUNT) {
        return power(p);
    }
    ast_node_t *left = operand(p, n);
    while (at_operator(p, n)) {
        token_t op = lexer_next(&p->lx);
        left       = op_node(p, AST_BINARY, op, left, operand(p, n));
    }
    return left;
}

/**
 * Reads an expression.
 *
 * @param p  the parser
 * @return   its node
 */
ast_node_t *rule_expression(parser_t *p) {
    bool        no_equal = p->no_equal;
    ast_node_t *node;
    p->no_equal = false; /* in parentheses, "=" compares again */
    node        = level(p, 0);
    p->no_equal = no_equal;
    return node;
}

/**
 * Reads an expression whose "=" compares only in parentheses, as fbc's
 * EqInParensOnlyExpr: the length of STRING * n, which a starting value
 * may follow (DIM s AS STRING * 5 = "hello").
 *
 * @param p  the parser
 * @return   its node
 */
ast_node_t *rule_expression_before_equal(parser_t *p) {
    ast_node_t *node;
    p->no_equal = true;
    node        = level(p, 0);
    p->no_equal = false;
    return node;
}

/**
 * Reads an expression of operators above the comparisons, which ends at
 * a ">": the size of CINT<size>(x).
 *
 * @param p  the parser
 * @return   its node
 */
ast_node_t *rule_expression_above_comparison(parser_t *p) {
    return level(p, LEVEL_COMPARISON + 1);
}

/**
 * Reads a SUB call's arguments without parentheses: expressions separated
 * by commas, up to the statement's end. There may be none, and any may be
 * left out (p , 2), as an optional one may.
 *
 * @param p  the parser
 * @return   them, as a list (NULL if there are none), OMITTED for those
 *           left out
 */
ast_node_t *rule_expression_list(parser_t *p) {
    ast_list_t list;
    ast_list_init(&list);
    if (parser_at_statement_end(p)) {
        return NULL;
    }

    do {
        bool left_out = lexer_peek(&p->lx).type == TOK_COMMA || parser_at_statement_end(p);
        ast_list_add(&list, left_out ? parser_node(p, AST_OMITTED, lexer_line(&p->lx))
                                     : rule_expression(p));
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    return list.first;
}
