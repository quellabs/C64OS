/*
 * Numbers of FreeBASIC's types, and the operators on them (numeric.h):
 * a whole number is worked out in 64 bits and wraps as in fbc, a SINGLE
 * is rounded to 32 bits after every step, and a number put into a
 * smaller type keeps the bits that fit (300 into a BYTE is 44).
 */
#include "basic/interpreter/number.h"
#include "basic/interpreter/runtime.h"
#include "basic/numeric.h"

#define TWO_TO_31 2147483648.0
#define TWO_TO_63 9223372036854775808.0

/**
 * Rounds a number to a whole one that fits 64 bits, for the statements and
 * functions that take whole numbers (CHR, LOCATE, an array's index, ...).
 *
 * @param in    the interpreter
 * @param x     the number
 * @param line  the program line, for the error
 * @return      it rounded; raises OVERFLOW if it does not fit
 */
int64_t to_integer(interp_t *in, double x, uint32_t line) {
    double r = number_round(x);
    if (!(r >= -TWO_TO_63 && r < TWO_TO_63)) {
        interp_raise(in, BASIC_ERR_OVERFLOW, line);
    }
    return (int64_t)r;
}

/**
 * A number's type.
 *
 * @param c  the cell, holding a number
 * @return   its type's keyword; TOK_DOUBLE for a cell of zeros
 */
token_type_t numeric_kind(const cell_t *c) {
    return c->kind == TOK_NONE ? TOK_DOUBLE : c->kind;
}

/**
 * A number as a double, whatever its type.
 *
 * @param c  the cell, holding a number
 * @return   its value; a whole number past 2^53 rounded
 */
double numeric_double(const cell_t *c) {
    return numeric_whole(c->kind) ? numeric_whole_double(c->whole, c->kind) : c->number;
}

/**
 * Converts a floating-point number to a whole number as fbc's C code does
 * (ir-hlc.bas, fb_D2I and the others): rounded to nearest, halves to
 * even; up to LONG through 32 bits, ULONG and the 64-bit signed types
 * through 64, the 64-bit unsigned ones as C converts to them. A number
 * that does not fit becomes what the processor gives for it (the lowest
 * number, 0x8000...). A BOOLEAN is true for any number but 0, 0.5 too.
 *
 * @param x     the number
 * @param kind  the whole-number type
 * @return      its bits
 */
static int64_t from_double(double x, token_type_t kind) {
    if (kind == TOK_BOOLEAN) {
        return x != 0 ? -1 : 0;
    }
    double   r    = number_round(x);
    uint32_t bits = numeric_bits(kind);
    if (bits < 32 || kind == TOK_LONG) {
        return numeric_wrap(r >= -TWO_TO_31 && r < TWO_TO_31 ? (int64_t)r : INT32_MIN, kind);
    }
    if (kind == TOK_ULONG || !numeric_unsigned(kind)) {
        return numeric_wrap(r >= -TWO_TO_63 && r < TWO_TO_63 ? (int64_t)r : INT64_MIN, kind);
    }

    /* To 64 bits unsigned: from 2^63 on, the part above 2^63 with the top
     * bit set (gcc's code for it). */
    if (r < TWO_TO_63) {
        return r >= -TWO_TO_63 ? (int64_t)r : INT64_MIN;
    }
    double above = r - TWO_TO_63;
    return (above < TWO_TO_63 ? (int64_t)above : INT64_MIN) ^ INT64_MIN;
}

/**
 * Converts a number to a type, as fbc converts a value put into a
 * variable of it: a whole number keeps the bits the type holds, a
 * floating-point number is rounded (from_double), a SINGLE has 24 bits of
 * precision.
 *
 * @param value  the number
 * @param kind   the type; TOK_NONE is DOUBLE
 * @return       the number, of that type
 */
cell_t numeric_value(cell_t value, token_type_t kind) {
    if (numeric_whole(kind)) {
        int64_t x = numeric_whole(value.kind) ? numeric_wrap(value.whole, kind)
                                              : from_double(value.number, kind);
        return cell_whole(kind, x);
    }
    double x = numeric_double(&value);
    if (kind == TOK_SINGLE) {
        cell_t c = cell_number(numeric_single(x));
        c.kind   = TOK_SINGLE;
        return c;
    }
    return cell_number(x);
}

/**
 * Works out a comparison of two numbers of one type.
 *
 * @param op     the operator's token
 * @param order  below 0, 0 or above 0 as the left one is below, equal to or
 *               above the right one
 * @return       -1 if it holds, else 0
 */
static int64_t compare(token_type_t op, int order) {
    switch (op) {
    case TOK_EQUAL:
        return order == 0 ? -1 : 0;
    case TOK_UNEQUAL:
        return order != 0 ? -1 : 0;
    case TOK_LESS:
        return order < 0 ? -1 : 0;
    case TOK_GREATER:
        return order > 0 ? -1 : 0;
    case TOK_LESS_EQUAL:
        return order <= 0 ? -1 : 0;
    default:
        return order >= 0 ? -1 : 0; /* >= */
    }
}

/**
 * Whether an operator is a comparison.
 *
 * @param op  the operator's token
 * @return    true for =, <>, <, >, <= and >=
 */
static bool comparison(token_type_t op) {
    return op == TOK_EQUAL || op == TOK_UNEQUAL || op == TOK_LESS || op == TOK_GREATER
           || op == TOK_LESS_EQUAL || op == TOK_GREATER_EQUAL;
}

/**
 * Works out "\" or MOD on two whole numbers of one type.
 *
 * @param in        the interpreter
 * @param op        TOK_BACKSLASH or TOK_MOD
 * @param a         the left operand
 * @param b         the right operand
 * @param unsigned_ whether the type is unsigned
 * @param line      the program line, for errors
 * @return          the result's bits; raises DIVISION BY ZERO for 0, and
 *                  OVERFLOW for the one quotient 64 bits cannot hold
 */
static int64_t divide(interp_t *in, token_type_t op, int64_t a, int64_t b, bool unsigned_,
                      uint32_t line) {
    if (b == 0) {
        interp_raise(in, BASIC_ERR_DIVISION_BY_ZERO, line);
    }
    if (unsigned_) {
        uint64_t ua = (uint64_t)a, ub = (uint64_t)b;
        return (int64_t)(op == TOK_MOD ? ua % ub : ua / ub);
    }
    if (a == INT64_MIN && b == -1) {
        interp_raise(in, BASIC_ERR_OVERFLOW, line);
    }
    return op == TOK_MOD ? a % b : a / b;
}

/**
 * Works out an operator on two whole numbers of one type, in 64 bits: +,
 * - and * wrap; a shift counts its bits modulo 64, as the processor does
 * for fbc; SHR keeps the sign of a signed number.
 *
 * @param in    the interpreter
 * @param op    the operator's token
 * @param a     the left operand
 * @param b     the right operand
 * @param kind  the type, INTEGER or UINTEGER
 * @param line  the program line, for errors
 * @return      the result's bits
 */
static int64_t whole_arithmetic(interp_t *in, token_type_t op, int64_t a, int64_t b,
                                token_type_t kind, uint32_t line) {
    uint64_t ua = (uint64_t)a, ub = (uint64_t)b;
    bool     u = numeric_unsigned(kind);
    switch (op) {
    case TOK_PLUS:
        return (int64_t)(ua + ub);
    case TOK_MINUS:
        return (int64_t)(ua - ub);
    case TOK_STAR:
        return (int64_t)(ua * ub);
    case TOK_AND:
        return a & b;
    case TOK_OR:
        return a | b;
    case TOK_XOR:
        return a ^ b;
    case TOK_EQV:
        return ~(a ^ b);
    case TOK_IMP:
        return ~a | b;
    case TOK_SHL:
        return (int64_t)(ua << (ub & 63));
    case TOK_SHR:
        return u ? (int64_t)(ua >> (ub & 63)) : a >> (ub & 63);
    default:
        break;
    }
    if (comparison(op)) {
        int order = u ? (ua < ub ? -1 : ua > ub) : (a < b ? -1 : a > b);
        return compare(op, order);
    }
    return divide(in, op, a, b, u, line);
}

/**
 * Works out an operator on two floating-point numbers. As in fbc, nothing
 * is an error: a result too big is an infinity, one that has no value a
 * NaN.
 *
 * @param op  the operator's token
 * @param a   the left operand
 * @param b   the right operand
 * @return    the result
 */
static double float_arithmetic(token_type_t op, double a, double b) {
    switch (op) {
    case TOK_PLUS:
        return a + b;
    case TOK_MINUS:
        return a - b;
    case TOK_STAR:
        return a * b;
    case TOK_CARET:
        return number_power(a, b);
    default: /* "/": by 0 an infinity or NaN, as in fbc */
        return a / b;
    }
}

/**
 * Works out a comparison of two floating-point numbers; a NaN is unordered:
 * only <> holds for it.
 *
 * @param op  the operator's token
 * @param a   the left operand
 * @param b   the right operand
 * @return    -1 if it holds, else 0
 */
static int64_t float_compare(token_type_t op, double a, double b) {
    if (a != a || b != b) {
        return op == TOK_UNEQUAL ? -1 : 0;
    }
    return compare(op, a < b ? -1 : a > b);
}

/**
 * Works out an operator on two numbers, as fbc does: both are converted
 * to the type it works on (numeric_operands), and the result is of the
 * operator's type (numeric_binary).
 *
 * @param in    the interpreter
 * @param op    the operator's token (TOK_PLUS, TOK_MOD, TOK_LESS, ...)
 * @param a     the left operand
 * @param b     the right operand
 * @param line  the program line, for errors
 * @return      the result
 */
cell_t operate(interp_t *in, token_type_t op, cell_t a, cell_t b, uint32_t line) {
    if (op == TOK_ANDALSO || op == TOK_ORELSE) {
        bool         l = numeric_double(&a) != 0, r = numeric_double(&b) != 0;
        token_type_t kind = numeric_binary(op, numeric_kind(&a), numeric_kind(&b));
        return cell_whole(kind, (op == TOK_ANDALSO ? l && r : l || r) ? -1 : 0);
    }
    token_type_t ka = numeric_kind(&a), kb = numeric_kind(&b);
    token_type_t kind = numeric_operands(op, ka, kb);
    cell_t       x = numeric_value(a, kind), y = numeric_value(b, kind);

    /* A shift counts by its right operand as it is. */
    if (op == TOK_SHL || op == TOK_SHR) {
        y = numeric_value(b, numeric_promoted(kb) == TOK_UINTEGER ? TOK_UINTEGER : TOK_INTEGER);
    }
    if (numeric_whole(kind)) {
        int64_t r = whole_arithmetic(in, op, x.whole, y.whole, kind, line);
        return cell_whole(numeric_binary(op, ka, kb), r);
    }

    /* Floating-point numbers; a comparison gives an INTEGER. */
    if (comparison(op)) {
        return cell_whole(TOK_INTEGER, float_compare(op, x.number, y.number));
    }
    return numeric_value(cell_number(float_arithmetic(op, x.number, y.number)), kind);
}

/**
 * Works out a unary operator on a number (numeric_unary): minus, NOT on
 * the bits of a whole number, or plus, which changes nothing.
 *
 * @param op  TOK_MINUS, TOK_NOT or TOK_PLUS
 * @param a   the operand
 * @return    the result
 */
cell_t operate_unary(token_type_t op, cell_t a) {
    token_type_t from = numeric_kind(&a);
    token_type_t kind = numeric_unary(op, from);
    if (op == TOK_PLUS) {
        return numeric_value(a, from);
    }
    if (!numeric_whole(kind)) {
        return numeric_value(cell_number(-numeric_double(&a)), kind);
    }

    /* NOT works on the type of its value; minus on the operand's, promoted,
     * which for a UINTEGER gives the INTEGER of the same bits. */
    cell_t x = numeric_value(a, op == TOK_NOT ? kind : numeric_promoted(from));
    return cell_whole(kind, op == TOK_NOT ? ~x.whole : (int64_t)(0 - (uint64_t)x.whole));
}

/**
 * Turns a number into text, as PRINT and STR show it: a whole number in
 * full, a SINGLE with up to 7 significant digits, a DOUBLE with up to 16,
 * a BOOLEAN as "true" or "false" (fbc's fb_hBoolToStr).
 *
 * @param c    the cell, holding a number
 * @param out  receives the text (NUMBER_TEXT_MAX bytes), not NUL-terminated
 * @return     its length
 */
uint32_t numeric_format(const cell_t *c, char *out) {
    if (c->kind == TOK_BOOLEAN) {
        const char *text   = c->whole ? "true" : "false";
        uint32_t    length = 0;
        for (; text[length]; length++) {
            out[length] = text[length];
        }
        return length;
    }
    if (!numeric_whole(c->kind)) {
        return c->kind == TOK_SINGLE ? number_format_single(c->number, out)
                                     : number_format(c->number, out);
    }

    /* The digits from the lowest up, then the other way round. */
    bool     minus = !numeric_unsigned(c->kind) && c->whole < 0;
    uint64_t u     = minus ? 0 - (uint64_t)c->whole : (uint64_t)c->whole;
    char     digits[20];
    uint32_t n = 0;
    do {
        digits[n++] = (char)('0' + u % 10);
        u /= 10;
    } while (u);
    char *p = out;
    if (minus) {
        *p++ = '-';
    }
    while (n) {
        *p++ = digits[--n];
    }
    return (uint32_t)(p - out);
}

/**
 * Reads a number from the start of a text, as INPUT does: a whole number
 * exactly, as fbc's INPUT reads one into a whole-number variable; one
 * with a fraction or exponent as a DOUBLE.
 *
 * @param in      the interpreter
 * @param text    the text
 * @param length  its length
 * @param line    the program line, for the error
 * @return        the number; the INTEGER 0 if the text does not start with
 *                one
 */
cell_t numeric_parse(interp_t *in, const char *text, uint32_t length, uint32_t line) {
    token_t t;
    int     sign = number_scan(text, length, in->errors, line, &t);
    if (sign == 0) {
        return cell_whole(TOK_INTEGER, 0);
    }
    cell_t value = numeric_whole(t.kind) ? cell_whole(t.kind, t.whole) : cell_number(t.number);
    return sign < 0 ? operate_unary(TOK_MINUS, value) : value;
}
