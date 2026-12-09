/*
 * FreeBASIC's conversions and IIF (parser-quirk-casting.bas,
 * parser-expr-unary.bas hCast, parser-quirk-iif.bas): CINT(x) and the
 * other C... functions, CINT<32>(x), CAST(type, x), and IIF(condition,
 * yes, no). check_types works out their types.
 *
 * RGB(r, g, b) and RGBA(r, g, b, a) are macros of fbc's (rtl-macro.bas),
 * read as what they stand for, conversions:
 *
 *   CULNG((CULNG(CUBYTE(r)) SHL 16) OR (CULNG(CUBYTE(g)) SHL 8)
 *         OR CULNG(CUBYTE(b)) OR &HFF000000UL)
 *
 * with (CULNG(CUBYTE(a)) SHL 24) for RGBA's alpha in place of the last.
 */
#include "basic/rules/rules.h"
#include "lib/analyzer.h"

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
 * Whether the ANY next is ANY PTR, a pointer to nothing known.
 *
 * @param p  the parser, at ANY
 * @return   true if PTR (or POINTER) follows it
 */
static bool any_pointer(parser_t *p) {
    lexer_state_t at = lexer_save(&p->lx);
    lexer_next(&p->lx);
    token_type_t next = lexer_peek(&p->lx).type;
    lexer_restore(&p->lx, at);
    return next == TOK_PTR || next == TOK_POINTER;
}

/**
 * Reads CAST's or CPTR's type and the comma after it: a type's keyword, a
 * TYPE's name, or either with PTR, or a procedure pointer's type. ANY
 * alone is INVALID DATA TYPES, as in fbc; a missing comma EXPECTED ','.
 *
 * @param p     the parser, after CAST or CPTR
 * @param node  the CONVERT, which gets the type
 */
static void cast_type(parser_t *p, ast_node_t *node) {
    if (lexer_peek(&p->lx).type != TOK_PAREN_OPEN) {
        parser_raise(p, BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, lexer_line(&p->lx));
    }
    lexer_next(&p->lx);
    if (lexer_peek(&p->lx).type == TOK_ANY && !any_pointer(p)) {
        parser_raise(p, BASIC_ERR_INVALID_DATA_TYPES, lexer_line(&p->lx));
    }
    token_type_t type = lexer_peek(&p->lx).type;
    if (!rule_starts_type(type) && type != TOK_ANY && type != TOK_SUB && type != TOK_FUNCTION) {
        parser_raise(p, BASIC_ERR_SYNTAX, lexer_line(&p->lx)); /* CAST(TO, x) */
    }
    rule_typed(p, node);
    if (node->op == TOK_STRING && node->c && !(node->flags & AST_ZSTRING)) {
        parser_raise(p, BASIC_ERR_INVALID_DATA_TYPES, node->line); /* CAST(STRING * 3, x) */
    }
    lexer_match(&p->lx, TOK_COMMA);
}

/**
 * Reads a conversion: CINT(x) and the others, CINT<bits>(x) and
 * CUINT<bits>(x), whose bits check_types works out, or CAST(type, x) or
 * CPTR(type, x) (AST_CPTR), which may have fields after them.
 *
 * @param p  the parser, at the keyword
 * @return   its CONVERT, or the MEMBERs on CAST's
 */
ast_node_t *rule_conversion(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_CONVERT, t.line);
    bool        cast = t.type == TOK_CAST || t.type == TOK_CPTR;
    if (cast) {
        cast_type(p, node);
        node->flags |= t.type == TOK_CPTR ? AST_CPTR : 0;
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
    if (!cast) {
        return node;
    }
    if (node->op != TOK_PTR && node->op != TOK_TYPEOF) {
        return rule_members(p, node);
    }
    /* CAST(SUB(...), q)(1), and CAST(TYPEOF(q), q)(1), whose type may be a
     * pointer too. */
    return rule_calls(p, rule_indexes(p, rule_members(p, node)));
}

/**
 * How many values one of fbc's macros takes.
 *
 * @param keyword  the keyword
 * @return         3 for RGB, 4 for RGBA, 0 for any other keyword
 */
static uint32_t macro_values(token_type_t keyword) {
    return keyword == TOK_RGB ? 3 : keyword == TOK_RGBA ? 4 : 0;
}

/**
 * Counts the values in the parentheses that follow, at their top level,
 * as fbc counts a macro's, without reading them.
 *
 * @param p  the parser
 * @return   how many; 0 if no "(" follows
 */
static uint32_t group_values(parser_t *p) {
    if (lexer_peek(&p->lx).type != TOK_PAREN_OPEN) {
        return 0;
    }
    lexer_state_t at     = lexer_save(&p->lx);
    uint32_t      values = 1;
    for (int depth = 0;;) {
        token_type_t next = lexer_next(&p->lx).type;
        depth += (next == TOK_PAREN_OPEN) - (next == TOK_PAREN_CLOSE);
        values += next == TOK_COMMA && depth == 1;
        if (depth == 0 || next == TOK_SOURCE_END) {
            break;
        }
    }
    lexer_restore(&p->lx, at);
    return values;
}

/**
 * Makes an operator's node for a macro.
 *
 * @param p   the parser
 * @param op  the operator
 * @param a   its left operand
 * @param b   its right operand
 * @return    the node
 */
static ast_node_t *binary(parser_t *p, token_type_t op, ast_node_t *a, ast_node_t *b) {
    ast_node_t *node = parser_node(p, AST_BINARY, a->line);
    node->op         = op;
    node->a          = a;
    node->b          = b;
    return node;
}

/**
 * Raises fbc's error for RGB or RGBA where a name is declared at READY.
 * (SUB rgb, CONST rgb), where they are keywords (in a program, they are
 * the preprocessor's macros: parser_expect_unmarked): with values in
 * parentheses after it, fbc expands it there, so too few or too many are
 * ARGUMENT COUNT MISMATCH; anything else is DUPLICATED DEFINITION.
 *
 * @param p  the parser, before the name
 */
void rule_expect_no_macro(parser_t *p) {
    token_t  t      = lexer_peek(&p->lx);
    uint32_t wanted = macro_values(t.type);
    if (wanted == 0) {
        return;
    }

    lexer_state_t at = lexer_save(&p->lx);
    lexer_next(&p->lx);
    uint32_t values = group_values(p);
    lexer_restore(&p->lx, at);
    parser_raise(p,
                 values && values != wanted ? BASIC_ERR_ARGUMENT_COUNT_MISMATCH
                                            : BASIC_ERR_DUPLICATED_DEFINITION,
                 t.line);
}

/**
 * Makes one part of a macro's colour: CULNG(CUBYTE(value)) SHL shift.
 *
 * @param p      the parser
 * @param value  the part's value
 * @param shift  the bits it moves up; 0 for none
 * @return       the part's node
 */
static ast_node_t *colour_part(parser_t *p, ast_node_t *value, uint32_t shift) {
    ast_node_t *byte = parser_node(p, AST_CONVERT, value->line);
    byte->op         = TOK_UBYTE;
    byte->a          = value;
    ast_node_t *part = parser_node(p, AST_CONVERT, value->line);
    part->op         = TOK_ULONG;
    part->a          = byte;
    if (shift == 0) {
        return part;
    }

    ast_node_t *bits = parser_node(p, AST_NUMBER, value->line);
    bits->number     = shift;
    bits->whole      = shift;
    bits->numeric    = TOK_INTEGER;
    bits->text       = shift == 24 ? "24" : shift == 16 ? "16" : "8";
    bits->length     = shift == 8 ? 1 : 2;
    return binary(p, TOK_SHL, part, bits);
}

/**
 * Reads the values of a macro, in parentheses: as many as it takes, else
 * ARGUMENT COUNT MISMATCH, as fbc says when it expands it.
 *
 * @param p       the parser, after the macro's name
 * @param values  where the values go
 * @param wanted  how many it takes
 * @param line    the line of its name
 */
static void macro_arguments(parser_t *p, ast_node_t **values, uint32_t wanted, uint32_t line) {
    if (group_values(p) != wanted) {
        parser_raise(p, BASIC_ERR_ARGUMENT_COUNT_MISMATCH, line);
    }
    lexer_next(&p->lx);
    for (uint32_t i = 0; i < wanted; i++) {
        values[i] = rule_expression(p);
        lexer_next(&p->lx); /* the "," or the ")" */
    }
}

/**
 * Reads RGB(r, g, b) or RGBA(r, g, b, a) as the conversions fbc's macro
 * stands for. Without "(" the name is no macro: VARIABLE NOT DECLARED.
 *
 * @param p  the parser, at RGB or RGBA
 * @return   the outer CONVERT
 */
ast_node_t *rule_colour_macro(parser_t *p) {
    token_t  t      = lexer_next(&p->lx);
    uint32_t wanted = macro_values(t.type);
    if (lexer_peek(&p->lx).type != TOK_PAREN_OPEN) {
        parser_raise(p, BASIC_ERR_VARIABLE_NOT_DECLARED, t.line);
    }
    ast_node_t *values[4];
    ANALYZER_ASSUME(wanted >= 3); /* only RGB and RGBA come here */
    macro_arguments(p, values, wanted, t.line);

    /* The parts, OR'ed together from the left, with RGB's alpha last. */
    ast_node_t *colour = colour_part(p, values[0], 16);
    colour             = binary(p, TOK_OR, colour, colour_part(p, values[1], 8));
    colour             = binary(p, TOK_OR, colour, colour_part(p, values[2], 0));
    ast_node_t *alpha  = wanted == 4 ? colour_part(p, values[3], 24) : NULL;
    if (!alpha) {
        alpha          = parser_node(p, AST_NUMBER, t.line);
        alpha->number  = 4278190080.0;
        alpha->whole   = 0xFF000000;
        alpha->numeric = TOK_ULONG;
        alpha->text    = "&HFF000000UL";
        alpha->length  = 12;
    }
    ast_node_t *node = parser_node(p, AST_CONVERT, t.line);
    node->op         = TOK_ULONG;
    node->a          = binary(p, TOK_OR, colour, alpha);
    return node;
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
