/*
 * FreeBASIC's conversions and IIF (parser-quirk-casting.bas,
 * parser-expr-unary.bas hCast, parser-quirk-iif.bas): CINT(x) and the
 * other C... functions, CINT<32>(x), CAST(type, x), and IIF(condition,
 * yes, no). check_types works out their types.
 */
#include "basic/rules/rules.h"

/**
 * The type a conversion function converts to.
 *
 * @param keyword  the function's keyword
 * @return         the type's keyword; TOK_CSIGN or TOK_CUNSG for those,
 *                 whose type comes from the value; TOK_NONE for a keyword
 *                 that is no conversion function
 */
token_type_t rule_conversion_type(token_type_t keyword) {
    switch (keyword) {
    case TOK_CBOOL:
        return TOK_BOOLEAN;
    case TOK_CBYTE:
        return TOK_BYTE;
    case TOK_CUBYTE:
        return TOK_UBYTE;
    case TOK_CSHORT:
        return TOK_SHORT;
    case TOK_CUSHORT:
        return TOK_USHORT;
    case TOK_CINT:
        return TOK_INTEGER;
    case TOK_CUINT:
        return TOK_UINTEGER;
    case TOK_CLNG:
        return TOK_LONG;
    case TOK_CULNG:
        return TOK_ULONG;
    case TOK_CLNGINT:
        return TOK_LONGINT;
    case TOK_CULNGINT:
        return TOK_ULONGINT;
    case TOK_CSNG:
        return TOK_SINGLE;
    case TOK_CDBL:
        return TOK_DOUBLE;
    case TOK_CSIGN:
    case TOK_CUNSG:
        return keyword;
    default:
        return TOK_NONE;
    }
}

/**
 * Reads CAST's type and the comma after it: a type's keyword or a TYPE's
 * name. ANY is INVALID DATA TYPES, as in fbc; a missing comma EXPECTED
 * ','.
 *
 * @param p     the parser, after CAST
 * @param node  the CONVERT, which gets the type
 */
static void cast_type(parser_t *p, ast_node_t *node) {
    if (lexer_peek(&p->lx).type != TOK_PAREN_OPEN) {
        parser_raise(p, BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, lexer_line(&p->lx));
    }
    lexer_next(&p->lx);
    if (lexer_peek(&p->lx).type == TOK_ANY) {
        parser_raise(p, BASIC_ERR_INVALID_DATA_TYPES, lexer_line(&p->lx));
    }
    rule_typed(p, node);
    if (node->op == TOK_STRING && node->c && !(node->flags & AST_ZSTRING)) {
        parser_raise(p, BASIC_ERR_INVALID_DATA_TYPES, node->line); /* CAST(STRING * 3, x) */
    }
    lexer_match(&p->lx, TOK_COMMA);
}

/**
 * Reads a conversion: CINT(x) and the others, CINT<bits>(x) and
 * CUINT<bits>(x), whose bits check_types works out, or CAST(type, x),
 * which may have fields after it.
 *
 * @param p  the parser, at the keyword
 * @return   its CONVERT, or the MEMBERs on CAST's
 */
ast_node_t *rule_conversion(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_CONVERT, t.line);
    if (t.type == TOK_CAST) {
        cast_type(p, node);
    } else {
        node->op = rule_conversion_type(t.type);

        /* The size in bits, read up to the ">" (fbc reads ">" only inside
         * parentheses there). */
        if ((t.type == TOK_CINT || t.type == TOK_CUINT)
            && lexer_optional_match(&p->lx, TOK_LESS, NULL)) {
            node->b = rule_expression_above_comparison(p);
            if (!lexer_optional_match(&p->lx, TOK_GREATER, NULL)) {
                parser_raise(p, BASIC_ERR_EXPECTED_GREATER, lexer_line(&p->lx));
            }
        }
        if (!lexer_optional_match(&p->lx, TOK_PAREN_OPEN, NULL)) {
            parser_raise(p, BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, lexer_line(&p->lx));
        }
    }

    node->a = rule_expression(p);
    lexer_match(&p->lx, TOK_PAREN_CLOSE);
    return t.type == TOK_CAST ? rule_members(p, node) : node;
}

/**
 * Reads IIF(condition, yes, no). Its value may have fields after it, as a
 * FUNCTION's has.
 *
 * @param p  the parser, at IIF
 * @return   its IIF, or the MEMBERs on it
 */
ast_node_t *rule_iif(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_IIF, t.line);
    if (!lexer_optional_match(&p->lx, TOK_PAREN_OPEN, NULL)) {
        parser_raise(p, BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, lexer_line(&p->lx));
    }

    node->a = rule_expression(p);
    lexer_match(&p->lx, TOK_COMMA);
    node->b = rule_expression(p);
    lexer_match(&p->lx, TOK_COMMA);
    node->c = rule_expression(p);
    lexer_match(&p->lx, TOK_PAREN_CLOSE);
    return rule_members(p, node);
}
