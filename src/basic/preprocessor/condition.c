/*
 * #IF's expressions (pp.h), worked out as fbc works them out (pp-cond.bas,
 * ppExpression): its macros replaced, then read with BASIC's lexer and
 * its operators taken in fbc's order (parser-expr-binary.bas). Numbers
 * are whole (64 bits) or floating-point, as in fbc; comparisons give -1
 * or 0. defined(name) is -1 if name is defined (pp_defined); TRUE and
 * FALSE are booleans. In an #IF, a name that is nothing else is a string,
 * its letters in capitals, so that it can be compared; in __FB_EVAL__ it
 * is EXPECTED CONSTANT, as no variable or CONST is known here. The
 * expression holds if it is a number other than 0, or TRUE; a string
 * never holds.
 */
#include "basic/escape.h"
#include "basic/interpreter/number.h"
#include "basic/lexer.h"
#include "basic/numeric.h"
#include "basic/preprocessor/pp.h"

#define BUILT_MAX 4096 /* the strings & and + put together in one expression */

/* A value. */
typedef struct {
    bool        string;
    bool        real;    /* a floating-point number, in number; else a whole one, in whole */
    bool        boolean; /* TRUE or FALSE: whole is -1 or 0 */
    int64_t     whole;
    double      number;
    const char *text; /* a string: its text */
    uint32_t    length;
    bool        quoted; /* a string in quotes, a quote in it written twice */
    bool        raw;    /* a string put together: its characters as they are */
} value_t;

/* An expression being read. */
typedef struct {
    preprocessor_t    *pp;
    lexer_t            lx;
    uint32_t           line;
    bool               names;    /* an #IF's: a name is a string */
    basic_error_code_t trailing; /* the error for what follows the expression */
    char               built[BUILT_MAX];
    uint32_t           built_used;
} eval_t;

static value_t expression(eval_t *e);
static value_t relation(eval_t *e);
static value_t power(eval_t *e);

/**
 * A whole number as a value.
 *
 * @param n  the number
 * @return   the value
 */
static value_t whole(int64_t n) {
    return (value_t){ .whole = n };
}

/**
 * A floating-point number as a value.
 *
 * @param x  the number
 * @return   the value
 */
static value_t real(double x) {
    return (value_t){ .real = true, .number = x };
}

/**
 * A number's value as a floating-point number; TYPE MISMATCH for a
 * string.
 *
 * @param e  the expression
 * @param v  the value
 * @return   the number
 */
static double as_real(const eval_t *e, value_t v) {
    if (v.string) {
        pp_raise(e->pp, BASIC_ERR_TYPE_MISMATCH, e->line);
    }
    return v.real ? v.number : (double)v.whole;
}

/**
 * A number's value as a whole number, a floating-point one rounded to
 * the nearest; TYPE MISMATCH for a string.
 *
 * @param e  the expression
 * @param v  the value
 * @return   the number
 */
static int64_t as_whole(const eval_t *e, value_t v) {
    if (v.string) {
        pp_raise(e->pp, BASIC_ERR_TYPE_MISMATCH, e->line);
    }
    return v.real ? (int64_t)number_round(v.number) : v.whole;
}

/**
 * Whether the next token is one of a kind, taking it if it is.
 *
 * @param e     the expression
 * @param type  the kind
 * @return      true if it was
 */
static bool take(eval_t *e, token_type_t type) {
    return lexer_optional_match(&e->lx, type, NULL);
}

/**
 * One character of a string, a quote written twice read as one.
 *
 * @param v    the string
 * @param pos  the place; moved past the character
 * @return     the character, in capitals for a name
 */
static char string_char(const value_t *v, uint32_t *pos) {
    char c = v->text[(*pos)++];
    if (v->quoted && c == '"') {
        (*pos)++;
    }
    return v->quoted || v->raw ? c : pp_upper(c);
}

/**
 * Compares two strings, character by character.
 *
 * @param a  one
 * @param b  the other
 * @return   below 0, 0 or above 0 as a is below, equal to or above b
 */
static int compare_strings(const value_t *a, const value_t *b) {
    uint32_t i = 0, j = 0;
    while (i < a->length && j < b->length) {
        unsigned char c = (unsigned char)string_char(a, &i), d = (unsigned char)string_char(b, &j);
        if (c != d) {
            return c < d ? -1 : 1;
        }
    }
    return (i < a->length) - (j < b->length);
}

/**
 * Writes a number as STR writes it, a boolean as true or false.
 *
 * @param v    the value
 * @param out  gets the text, NUMBER_TEXT_MAX long at most
 * @return     its length
 */
static uint32_t number_text(const value_t *v, char *out) {
    if (v->boolean) {
        const char *word = v->whole ? "true" : "false";
        uint32_t    n    = 0;
        for (; word[n]; n++) {
            out[n] = word[n];
        }
        return n;
    }
    if (v->real) {
        return number_format(v->number, out);
    }

    /* A whole number, its digits from the last. */
    char     digits[NUMBER_TEXT_MAX];
    uint32_t count = 0, n = 0;
    uint64_t u = v->whole < 0 ? 0 - (uint64_t)v->whole : (uint64_t)v->whole;
    do {
        digits[count++] = (char)('0' + u % 10);
        u /= 10;
    } while (u > 0);
    if (v->whole < 0) {
        out[n++] = '-';
    }
    while (count > 0) {
        out[n++] = digits[--count];
    }
    return n;
}

/**
 * Adds a value's text to the strings put together: a string's characters,
 * a number's as STR writes it.
 *
 * @param e  the expression
 * @param v  the value
 */
static void build(eval_t *e, const value_t *v) {
    char    number[NUMBER_TEXT_MAX];
    value_t text = *v;
    if (!v->string) {
        text        = (value_t){ .string = true, .raw = true, .text = number };
        text.length = number_text(v, number);
    }
    for (uint32_t pos = 0; pos < text.length;) {
        if (e->built_used == BUILT_MAX) {
            pp_raise(e->pp, BASIC_ERR_OUT_OF_MEMORY, e->line);
        }
        e->built[e->built_used++] = string_char(&text, &pos);
    }
}

/**
 * Joins two values into a string.
 *
 * @param e  the expression
 * @param a  the first
 * @param b  the second
 * @return   the string
 */
static value_t joined(eval_t *e, value_t a, value_t b) {
    uint32_t start = e->built_used;
    build(e, &a);
    build(e, &b);
    return (value_t){
        .string = true, .raw = true, .text = e->built + start, .length = e->built_used - start
    };
}

/**
 * Compares two values, both strings or both numbers (else TYPE
 * MISMATCH).
 *
 * @param e  the expression
 * @param a  one
 * @param b  the other
 * @return   below 0, 0 or above 0 as a is below, equal to or above b
 */
static int compare(const eval_t *e, value_t a, value_t b) {
    if (a.string != b.string) {
        pp_raise(e->pp, BASIC_ERR_TYPE_MISMATCH, e->line);
    }
    if (a.string) {
        return compare_strings(&a, &b);
    }
    if (a.real || b.real) {
        double x = as_real(e, a), y = as_real(e, b);
        return (x > y) - (x < y);
    }
    return (a.whole > b.whole) - (a.whole < b.whole);
}

/**
 * defined(name), "defined" taken: -1 if the name is defined.
 *
 * @param e  the expression
 * @return   the value
 */
static value_t defined(eval_t *e) {
    if (!take(e, TOK_PAREN_OPEN)) {
        pp_raise(e->pp, BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, e->line);
    }
    token_t t = lexer_next(&e->lx);
    if (t.type != TOK_IDENTIFIER && t.type < TOK_KEYWORD_FIRST) {
        pp_raise(e->pp, BASIC_ERR_EXPECTED_IDENTIFIER, e->line);
    }
    if (!take(e, TOK_PAREN_CLOSE)) {
        pp_raise(e->pp, BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, e->line);
    }
    return whole(pp_defined(e->pp, e->lx.source + t.offset, t.length) ? -1 : 0);
}

/**
 * The size of a built-in type, as fbc's SIZEOF gives it: a number's, a
 * BOOLEAN's, a STRING's descriptor (24 bytes), a ZSTRING's character.
 *
 * @param type  the type's keyword
 * @return      its size in bytes; 0 for no built-in type (ANY too)
 */
static uint32_t builtin_size(token_type_t type) {
    switch (type) {
    case TOK_STRING:
        return 24;
    case TOK_ZSTRING:
        return 1;
    case TOK_BOOLEAN:
    case TOK_BYTE:
    case TOK_UBYTE:
    case TOK_SHORT:
    case TOK_USHORT:
    case TOK_LONG:
    case TOK_ULONG:
    case TOK_INTEGER:
    case TOK_UINTEGER:
    case TOK_LONGINT:
    case TOK_ULONGINT:
    case TOK_SINGLE:
    case TOK_DOUBLE:
        return numeric_bytes(type);
    default:
        return 0;
    }
}

/**
 * Reads the <bits> of INTEGER<bits> or UINTEGER<bits>, if it is there:
 * 8, 16, 32 or 64 (EXPECTED CONSTANT for another).
 *
 * @param e     the expression, after the type's keyword
 * @param size  the size so far; gets bits / 8
 */
static void sized_integer(eval_t *e, uint32_t *size) {
    if (!take(e, TOK_LESS)) {
        return;
    }
    token_t bits = lexer_next(&e->lx);
    bool    ok   = bits.type == TOK_NUMBER && numeric_whole(bits.kind)
                   && (bits.whole == 8 || bits.whole == 16 || bits.whole == 32 || bits.whole == 64);
    if (!ok || !take(e, TOK_GREATER)) {
        pp_raise(e->pp, BASIC_ERR_EXPECTED_CONSTANT, e->line);
    }
    *size = (uint32_t)bits.whole / 8;
}

/**
 * SIZEOF(type) of a built-in type, "SIZEOF" taken: its size in bytes, as
 * in fbc, where fblimits.bi asks #IF SIZEOF(INTEGER) = SIZEOF(LONGINT).
 * The type may be CONST, INTEGER<bits>, and a pointer (8 bytes, ANY PTR
 * too). The program's names are not known here: SIZEOF of a variable or
 * a TYPE is EXPECTED CONSTANT, as any other call.
 *
 * @param e  the expression, at the "("
 * @return   the value
 */
static value_t size_of(eval_t *e) {
    take(e, TOK_PAREN_OPEN);
    take(e, TOK_CONST);
    token_t  t    = lexer_next(&e->lx);
    uint32_t size = builtin_size(t.type);
    if (t.type == TOK_INTEGER || t.type == TOK_UINTEGER) {
        sized_integer(e, &size);
    }

    /* Any pointer is 8 bytes. */
    bool pointer = false;
    while (take(e, TOK_PTR) || take(e, TOK_POINTER)) {
        pointer = true;
    }
    if (!pointer && size == 0) {
        pp_raise(e->pp, BASIC_ERR_EXPECTED_CONSTANT, e->line);
    }
    if (!take(e, TOK_PAREN_CLOSE)) {
        pp_raise(e->pp, BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, e->line);
    }
    return whole(pointer ? 8 : size);
}

/**
 * A name: defined(...), TRUE or FALSE, SIZEOF of a built-in type
 * (size_of), and in an #IF __FUNCTION__ (the main program's name, as the
 * directives read here are outside any procedure) or a string of the name
 * in capitals. Another function called (a name with "(" after it), or
 * another name in __FB_EVAL__, cannot be worked out here: EXPECTED
 * CONSTANT.
 *
 * @param e  the expression
 * @param t  the name, taken
 * @return   the value
 */
static value_t name(eval_t *e, token_t t) {
    const char *text = e->lx.source + t.offset;
    if (pp_word(text, t.length, "DEFINED")) {
        if (!e->names) {
            pp_raise(e->pp, BASIC_ERR_SYNTAX, e->line); /* only an #IF has it, as in fbc */
        }
        return defined(e);
    }
    bool truth = pp_word(text, t.length, "TRUE");
    if (truth || pp_word(text, t.length, "FALSE")) {
        return (value_t){ .boolean = true, .whole = truth ? -1 : 0 };
    }
    if (t.type == TOK_SIZEOF && lexer_peek(&e->lx).type == TOK_PAREN_OPEN) {
        return size_of(e);
    }
    if (e->names && pp_word(text, t.length, "__FUNCTION__")) {
        return (value_t){ .string = true, .text = "__FB_MAINPROC__", .length = 15, .quoted = true };
    }
    bool variable = pp_main_variable(text, t.length); /* #if __FB_ARGC__ = 1 */
    if (!e->names || variable || lexer_peek(&e->lx).type == TOK_PAREN_OPEN) {
        pp_raise(e->pp, BASIC_ERR_EXPECTED_CONSTANT, e->line);
    }
    return (value_t){ .string = true, .text = text, .length = t.length };
}

/**
 * An escaped string's value (!"..."): its characters (escape_string),
 * among the strings put together.
 *
 * @param e  the expression
 * @param t  the string, taken
 * @return   the value
 */
static value_t escaped(eval_t *e, token_t t) {
    if (t.length > BUILT_MAX - e->built_used) {
        pp_raise(e->pp, BASIC_ERR_OUT_OF_MEMORY, e->line);
    }
    char    *text   = e->built + e->built_used;
    uint32_t length = escape_string(e->lx.source + t.offset, t.length, true, text);
    e->built_used += length;
    return (value_t){ .string = true, .raw = true, .text = text, .length = length };
}

/**
 * An operand: a number, a string, a name, or an expression in
 * parentheses; nothing there is EXPECTED EXPRESSION.
 *
 * @param e  the expression
 * @return   its value
 */
static value_t operand(eval_t *e) {
    token_t t = lexer_peek(&e->lx);
    if (t.type == TOK_NUMBER) {
        lexer_next(&e->lx);
        return numeric_whole(t.kind) ? whole(t.whole) : real(t.number);
    }
    if (t.type == TOK_STRING_LITERAL) {
        lexer_next(&e->lx);
        return t.escapes ? escaped(e, t)
                         : (value_t){ .string = true,
                                      .text   = e->lx.source + t.offset,
                                      .length = t.length,
                                      .quoted = true };
    }
    if (t.type == TOK_IDENTIFIER || (t.type >= TOK_KEYWORD_FIRST && t.type != TOK_NOT)) {
        lexer_next(&e->lx);
        return name(e, t);
    }
    if (!take(e, TOK_PAREN_OPEN)) {
        pp_raise(e->pp, BASIC_ERR_EXPECTED_EXPRESSION, e->line);
    }
    value_t v = expression(e);
    if (!take(e, TOK_PAREN_CLOSE)) {
        pp_raise(e->pp, BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, e->line);
    }
    return v;
}

/**
 * A sign or NOT, and its operand: "-" and "+" take a power, NOT a
 * comparison, as in fbc (cNegNotExpression).
 *
 * @param e  the expression
 * @return   its value
 */
static value_t negation(eval_t *e) {
    if (take(e, TOK_MINUS)) {
        value_t v = power(e);
        return v.real ? real(-as_real(e, v)) : whole((int64_t)(0 - (uint64_t)as_whole(e, v)));
    }
    if (take(e, TOK_PLUS)) {
        value_t v = power(e);
        as_real(e, v);
        return v;
    }
    if (take(e, TOK_NOT)) {
        return whole(~as_whole(e, relation(e)));
    }
    return operand(e);
}

/**
 * Powers: a ^ b, always floating-point.
 *
 * @param e  the expression
 * @return   its value
 */
static value_t power(eval_t *e) {
    value_t v = negation(e);
    while (take(e, TOK_CARET)) {
        value_t b = negation(e);
        v         = real(number_power(as_real(e, v), as_real(e, b)));
    }
    return v;
}

/**
 * Works out a * b, a + b or a - b: whole if both are, wrapping as fbc's
 * 64-bit INTEGERs do; + of two strings joins them.
 *
 * @param e   the expression
 * @param op  the operator
 * @param a   one operand
 * @param b   the other
 * @return    the value
 */
static value_t arithmetic(eval_t *e, token_type_t op, value_t a, value_t b) {
    if (op == TOK_PLUS && a.string && b.string) {
        return joined(e, a, b);
    }
    if (a.real || b.real || a.string || b.string) {
        double x = as_real(e, a), y = as_real(e, b);
        return real(op == TOK_STAR ? x * y : op == TOK_PLUS ? x + y : x - y);
    }
    uint64_t x = (uint64_t)a.whole, y = (uint64_t)b.whole;
    return whole((int64_t)(op == TOK_STAR ? x * y : op == TOK_PLUS ? x + y : x - y));
}

/**
 * Products: a * b, and a / b, always floating-point.
 *
 * @param e  the expression
 * @return   its value
 */
static value_t product(eval_t *e) {
    value_t v = power(e);
    for (;;) {
        if (take(e, TOK_STAR)) {
            v = arithmetic(e, TOK_STAR, v, power(e));
        } else if (take(e, TOK_SLASH)) {
            double y = as_real(e, power(e));
            v        = real(as_real(e, v) / y);
        } else {
            return v;
        }
    }
}

/* A level of the expression's grammar, below the one using it. */
typedef value_t (*level_t)(eval_t *e);

/**
 * Whole divisions, a \ b, and remainders, a MOD b, each a level of its
 * own; by 0 is DIVISION BY ZERO, as fbc says.
 *
 * @param e           the expression
 * @param op          TOK_BACKSLASH or TOK_MOD
 * @param operand_of  the level below
 * @return            its value
 */
static value_t division(eval_t *e, token_type_t op, level_t operand_of) {
    value_t v = operand_of(e);
    while (take(e, op)) {
        int64_t x = as_whole(e, v), y = as_whole(e, operand_of(e));
        if (y == 0) {
            pp_raise(e->pp, BASIC_ERR_DIVISION_BY_ZERO, e->line);
        }
        if (y == -1) {
            v = whole(op == TOK_MOD ? 0 : (int64_t)(0 - (uint64_t)x));
        } else {
            v = whole(op == TOK_MOD ? x % y : x / y);
        }
    }
    return v;
}

/**
 * Whole divisions.
 *
 * @param e  the expression
 * @return   its value
 */
static value_t quotient(eval_t *e) {
    return division(e, TOK_BACKSLASH, product);
}

/**
 * Remainders.
 *
 * @param e  the expression
 * @return   its value
 */
static value_t modulo(eval_t *e) {
    return division(e, TOK_MOD, quotient);
}

/**
 * Shifts: a SHL b and a SHR b.
 *
 * @param e  the expression
 * @return   its value
 */
static value_t shift(eval_t *e) {
    value_t v = modulo(e);
    for (;;) {
        bool left = take(e, TOK_SHL);
        if (!left && !take(e, TOK_SHR)) {
            return v;
        }
        int64_t  x = as_whole(e, v);
        uint64_t n = (uint64_t)as_whole(e, modulo(e)) & 63;
        v          = whole(left ? (int64_t)((uint64_t)x << n) : x >> n);
    }
}

/**
 * Sums: a + b and a - b.
 *
 * @param e  the expression
 * @return   its value
 */
static value_t sum(eval_t *e) {
    value_t v = shift(e);
    for (;;) {
        token_type_t op = lexer_peek(&e->lx).type;
        if (op != TOK_PLUS && op != TOK_MINUS) {
            return v;
        }
        lexer_next(&e->lx);
        v = arithmetic(e, op, v, shift(e));
    }
}

/**
 * Joins: a & b, below the sums and above the comparisons, as in fbc
 * (cCatExpression); a number is joined as STR writes it.
 *
 * @param e  the expression
 * @return   its value
 */
static value_t concatenation(eval_t *e) {
    value_t v = sum(e);
    while (take(e, TOK_AMPERSAND)) {
        v = joined(e, v, sum(e));
    }
    return v;
}

/**
 * Comparisons: =, <>, <, >, <= and >=, which give -1 or 0.
 *
 * @param e  the expression
 * @return   its value
 */
static value_t relation(eval_t *e) {
    value_t v = concatenation(e);
    for (;;) {
        token_type_t op = lexer_peek(&e->lx).type;
        if (op != TOK_EQUAL && op != TOK_UNEQUAL && op != TOK_LESS && op != TOK_GREATER
            && op != TOK_LESS_EQUAL && op != TOK_GREATER_EQUAL) {
            return v;
        }
        lexer_next(&e->lx);
        int  c     = compare(e, v, concatenation(e));
        bool holds = op == TOK_EQUAL        ? c == 0
                     : op == TOK_UNEQUAL    ? c != 0
                     : op == TOK_LESS       ? c < 0
                     : op == TOK_GREATER    ? c > 0
                     : op == TOK_LESS_EQUAL ? c <= 0
                                            : c >= 0;
        v          = whole(holds ? -1 : 0);
    }
}

/**
 * A level of the logical operators, from AND up: each takes the level
 * below it on either side (fbc's cLogAndExpression and the others).
 *
 * @param e      the expression
 * @param level  0 for AND, 1 OR, 2 XOR, EQV and IMP, 3 ANDALSO and ORELSE
 * @return       its value
 */
static value_t logic(eval_t *e, int level) {
    value_t v = level == 0 ? relation(e) : logic(e, level - 1);
    for (;;) {
        token_type_t op = lexer_peek(&e->lx).type;
        bool         at = (level == 0 && op == TOK_AND) || (level == 1 && op == TOK_OR)
                          || (level == 2 && (op == TOK_XOR || op == TOK_EQV || op == TOK_IMP))
                          || (level == 3 && (op == TOK_ANDALSO || op == TOK_ORELSE));
        if (!at) {
            return v;
        }
        lexer_next(&e->lx);
        int64_t x = as_whole(e, v);
        int64_t y = as_whole(e, level == 0 ? relation(e) : logic(e, level - 1));
        int64_t r = op == TOK_AND       ? x & y
                    : op == TOK_OR      ? x | y
                    : op == TOK_XOR     ? x ^ y
                    : op == TOK_EQV     ? ~(x ^ y)
                    : op == TOK_IMP     ? (~x | y)
                    : op == TOK_ANDALSO ? -(x != 0 && y != 0)
                                        : -(x != 0 || y != 0);
        v         = whole(r);
    }
}

/**
 * A whole expression.
 *
 * @param e  the expression
 * @return   its value
 */
static value_t expression(eval_t *e) {
    return logic(e, 3);
}

/**
 * Reads an expression's text, its macros replaced, and works it out. An
 * error the lexer finds is raised as the preprocessor's own.
 *
 * @param pp     the preprocessor
 * @param text   the text, held (pp_hold)
 * @param n      its length
 * @param line   the line
 * @param names  true for an #IF's: a name is a string, and what is left
 *               after the expression is EXPECTED END-OF-LINE (SYNTAX
 *               otherwise, as fbc says for __FB_EVAL__)
 * @return       its value; a string put together stays until the next
 */
static value_t evaluate(preprocessor_t *pp, const char *text, uint32_t n, uint32_t line,
                        bool names) {
    static basic_error_t errors;
    static eval_t        e;
    errors = (basic_error_t){ 0 };
    if (basic_setjmp(&errors.jump) != 0) {
        pp_raise(pp, errors.code, line);
    }
    e = (eval_t){ .pp = pp, .line = line, .names = names };
    lexer_init(&e.lx, text, n, &errors);
    lexer_mode(&e.lx, pp->file_bi ? LEXER_FILE_BI : 0);

    value_t v = expression(&e);
    if (lexer_peek(&e.lx).type != TOK_SOURCE_END) {
        pp_raise(pp, names ? BASIC_ERR_EXPECTED_END_OF_LINE : BASIC_ERR_SYNTAX, line);
    }
    return v;
}

/**
 * Whether a value holds: a number other than 0, or TRUE; a string never
 * does.
 *
 * @param v  the value
 * @return   true if it holds
 */
static bool holds(value_t v) {
    return !v.string && (v.real ? v.number != 0 : v.whole != 0);
}

/**
 * Works out an #IF's, #ELSEIF's or #ASSERT's expression.
 *
 * @param pp      the preprocessor
 * @param text    the expression, as written
 * @param length  its length
 * @param line    the directive's line
 * @return        whether it holds
 */
bool pp_condition(preprocessor_t *pp, const char *text, uint32_t length, uint32_t line) {
    uint64_t from = pp->used;
    pp_expand(pp, text, length, true);
    uint32_t    n;
    const char *held   = pp_hold(pp, from, &n);
    bool        result = holds(evaluate(pp, held, n, line, true));
    pp_release(pp, n);
    return result;
}

/**
 * Works out __FB_EVAL__'s expression, its macros replaced already, and
 * writes its value as fbc does: a number as STR writes it, a boolean as
 * true or false, a string as $"text", a quote in it written twice.
 *
 * @param pp      the preprocessor
 * @param text    the expression
 * @param length  its length
 */
void pp_evaluate(preprocessor_t *pp, const char *text, uint32_t length) {
    value_t v = evaluate(pp, text, length, pp->line, false);
    if (!v.string) {
        char     out[NUMBER_TEXT_MAX];
        uint32_t n = number_text(&v, out);
        pp_put(pp, out, n);
        return;
    }

    pp_put(pp, "$\"", 2);
    for (uint32_t pos = 0; pos < v.length;) {
        char c = string_char(&v, &pos);
        if (c == '"') {
            pp_put_char(pp, '"');
        }
        pp_put_char(pp, c);
    }
    pp_put_char(pp, '"');
}

/**
 * Whether __FB_IIF__'s condition, its macros replaced already, holds.
 *
 * @param pp      the preprocessor
 * @param text    the expression
 * @param length  its length
 * @return        true if it does
 */
bool pp_evaluate_holds(preprocessor_t *pp, const char *text, uint32_t length) {
    return holds(evaluate(pp, text, length, pp->line, false));
}
