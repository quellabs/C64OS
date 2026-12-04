/*
 * The expression rule: operators and their precedence (docs/basic.md,
 * "Operators"), from the lowest level to the highest. Operands are read by
 * rule_primary (primary.c).
 *
 * Each level is either binary (operands of the next level up, joined by
 * its operators, from left to right) or a prefix (its operator in front
 * of an operand of the same level, else the next level up). Power is read
 * on its own: its right operand may carry a sign (2 ^ -1), yet "-2 ^ 2" is
 * -(2 ^ 2), as in FreeBASIC.
 */
#include "basic/rules/rules.h"

#define LEVEL_OPERATORS 6

typedef struct {
    bool         prefix;
    token_type_t operators[LEVEL_OPERATORS]; /* ends at TOK_NONE */
} level_t;

static const level_t levels[] = {
    { false, { TOK_OR, TOK_XOR }                                                                  },
    { false, { TOK_AND }                                                                          },
    { true,  { TOK_NOT }                                                                          },
    { false, { TOK_EQUAL, TOK_UNEQUAL, TOK_LESS, TOK_GREATER, TOK_LESS_EQUAL, TOK_GREATER_EQUAL } },
    { false, { TOK_AMPERSAND }                                                                    },
    { false, { TOK_PLUS, TOK_MINUS }                                                              },
    { false, { TOK_MOD }                                                                          },
    { false, { TOK_BACKSLASH }                                                                    },
    { false, { TOK_STAR, TOK_SLASH }                                                              },
    { true,  { TOK_MINUS, TOK_PLUS }                                                              },
};

#define LEVEL_COUNT ((int)(sizeof levels / sizeof levels[0]))

static ast_node_t *level(parser_t *p, int n);

/**
 * Whether the next token is one of a level's operators.
 *
 * @param p  the parser
 * @param n  the level
 * @return   true if it is
 */
static bool at_operator(const parser_t *p, int n) {
    token_type_t t = lexer_peek(&p->lx).type;
    for (int i = 0; i < LEVEL_OPERATORS && levels[n].operators[i] != TOK_NONE; i++) {
        if (levels[n].operators[i] == t) {
            return true;
        }
    }
    return false;
}

/**
 * Makes an operator's node.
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
    node->op         = op.type;
    node->a          = a;
    node->b          = b;
    return node;
}

/**
 * Reads a power's right operand: an operand with any signs in front.
 *
 * @param p  the parser
 * @return   its node
 */
static ast_node_t *power_operand(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (t.type == TOK_MINUS || t.type == TOK_PLUS) {
        lexer_next(&p->lx);
        return op_node(p, AST_UNARY, t, power_operand(p), NULL);
    }
    return rule_primary(p);
}

/**
 * Reads powers: operands joined by "^", from left to right.
 *
 * @param p  the parser
 * @return   their node
 */
static ast_node_t *power(parser_t *p) {
    ast_node_t *left = rule_primary(p);
    while (lexer_peek(&p->lx).type == TOK_CARET) {
        token_t op = lexer_next(&p->lx);
        left       = op_node(p, AST_BINARY, op, left, power_operand(p));
    }
    return left;
}

/**
 * Reads an expression from the given precedence level up.
 *
 * @param p  the parser
 * @param n  the level, an index into levels; LEVEL_COUNT is power
 * @return   the expression's node
 */
static ast_node_t *level(parser_t *p, int n) {
    if (n == LEVEL_COUNT) {
        return power(p);
    }

    /* A prefix operator applies to an operand of its own level. */
    if (levels[n].prefix) {
        if (!at_operator(p, n)) {
            return level(p, n + 1);
        }
        token_t op = lexer_next(&p->lx);
        return op_node(p, AST_UNARY, op, level(p, n), NULL);
    }

    /* Binary operators join operands of the next level, left to right. */
    ast_node_t *left = level(p, n + 1);
    while (at_operator(p, n)) {
        token_t op = lexer_next(&p->lx);
        left       = op_node(p, AST_BINARY, op, left, level(p, n + 1));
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
    return level(p, 0);
}

/**
 * Reads expressions separated by commas, up to the statement's end; there
 * may be none.
 *
 * @param p  the parser
 * @return   them, as a list (NULL if there are none)
 */
ast_node_t *rule_expression_list(parser_t *p) {
    ast_list_t list;
    ast_list_init(&list);
    if (parser_at_statement_end(p)) {
        return NULL;
    }

    do {
        ast_list_add(&list, rule_expression(p));
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    return list.first;
}
