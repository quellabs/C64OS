/*
 * The primary rule: the operands of expressions. A number, a string, an
 * expression in parentheses, a name (a variable, an array element or a
 * call of one's own FUNCTION, all written alike), or a built-in function.
 */
#include "basic/rules/rules.h"

/* The keywords that are built-in functions (docs/basic.md, "Built-in
 * functions" and the tables of functions). Those that take no arguments
 * (INKEY, TIMER) are written without parentheses. */
static const token_type_t functions[] = {
    TOK_ABS,      TOK_ASC,    TOK_ATN,   TOK_BIN,   TOK_CHR,        TOK_COS,    TOK_CSRLIN,
    TOK_CURDIR,   TOK_DIR,    TOK_EOF,   TOK_EXP,   TOK_FILEEXISTS, TOK_FIX,    TOK_FRE,
    TOK_FREEFILE, TOK_HEX,    TOK_INKEY, TOK_INSTR, TOK_INT,        TOK_LBOUND, TOK_LCASE,
    TOK_LEFT,     TOK_LEN,    TOK_LOF,   TOK_LOG,   TOK_LTRIM,      TOK_MID,    TOK_OCT,
    TOK_PEEK,     TOK_PEEK32, TOK_POINT, TOK_POS,   TOK_RGB,        TOK_RIGHT,  TOK_RND,
    TOK_RTRIM,    TOK_SGN,    TOK_SIN,   TOK_SPACE, TOK_SQR,        TOK_STR,    TOK_STRING,
    TOK_TAN,      TOK_TIME,   TOK_TIMER, TOK_TRIM,  TOK_UBOUND,     TOK_UCASE,  TOK_VAL,
};

/**
 * Whether a token is a built-in function's keyword.
 *
 * @param type  the token
 * @return      true if it is
 */
static bool is_function(token_type_t type) {
    for (size_t i = 0; i < sizeof functions / sizeof functions[0]; i++) {
        if (functions[i] == type) {
            return true;
        }
    }
    return false;
}

/**
 * Reads arguments in parentheses: "(a, b)", or "()" for none.
 *
 * @param p      the parser
 * @param flags  gets AST_PARENS added if there are parentheses
 * @return       the arguments, as a list; NULL if there are none or no
 *               parentheses follow
 */
ast_node_t *rule_arguments(parser_t *p, uint32_t *flags) {
    ast_list_t list;
    ast_list_init(&list);
    if (!lexer_optional_match(&p->lx, TOK_PAREN_OPEN, NULL)) {
        return NULL;
    }
    *flags |= AST_PARENS;

    if (!lexer_optional_match(&p->lx, TOK_PAREN_CLOSE, NULL)) {
        do {
            ast_list_add(&list, rule_expression(p));
        } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
        lexer_match(&p->lx, TOK_PAREN_CLOSE);
    }
    return list.first;
}

/**
 * Makes the node for a literal: a number or a string.
 *
 * @param p  the parser
 * @param t  its token, already taken
 * @return   the node
 */
static ast_node_t *literal(parser_t *p, token_t t) {
    if (t.type == TOK_NUMBER) {
        ast_node_t *node = parser_node(p, AST_NUMBER, t.line);
        node->number     = t.number;
        return node;
    }

    ast_node_t *node = parser_node(p, AST_STRING, t.line);
    node->text       = p->lx.source + t.offset;
    node->length     = t.length;
    node->flags      = t.quotes ? AST_QUOTES : 0;
    return node;
}

/**
 * Reads an operand of an expression.
 *
 * @param p  the parser
 * @return   its node; raises SYNTAX if no operand is next
 */
ast_node_t *rule_primary(parser_t *p) {
    token_t t = lexer_peek(&p->lx);

    /* A literal, or an expression in parentheses. */
    if (t.type == TOK_NUMBER || t.type == TOK_STRING_LITERAL) {
        return literal(p, lexer_next(&p->lx));
    }
    if (t.type == TOK_PAREN_OPEN) {
        lexer_next(&p->lx);
        ast_node_t *inner = rule_expression(p);
        lexer_match(&p->lx, TOK_PAREN_CLOSE);
        return inner;
    }

    /* A name, with or without arguments. */
    if (t.type == TOK_IDENTIFIER) {
        ast_node_t *node = parser_name(p, AST_NAME);
        node->a          = rule_arguments(p, &node->flags);
        return node;
    }

    /* A built-in function. */
    if (!is_function(t.type)) {
        parser_unexpected(p);
    }
    lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_BUILTIN, t.line);
    node->op         = t.type;
    node->a          = rule_arguments(p, &node->flags);
    return node;
}
