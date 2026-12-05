/*
 * Numbers for the interpreter (number.h).
 */
#include "basic/interpreter/number.h"
#include "basic/lexer.h"

#define TWO_TO_52 4503599627370496.0 /* from here on every double is whole */
#define DIGITS    15                 /* significant digits shown */

/**
 * Whether a number is finite: neither infinite nor NaN.
 *
 * @param x  the number
 * @return   true if finite
 */
bool number_is_finite(double x) {
    union {
        double   d;
        uint64_t u;
    } bits = { .d = x };

    return ((bits.u >> 52) & 0x7FF) != 0x7FF;
}

/**
 * Rounds to the nearest whole number, halves to the even one, as
 * FreeBASIC rounds a value put into an INTEGER.
 *
 * @param x  the number
 * @return   it rounded
 */
double number_round(double x) {
    /* Adding 2^52 leaves no room for a fraction, so the FPU rounds it off
     * in its default mode, to nearest and halves to even. */
    if (!(x < TWO_TO_52 && x > -TWO_TO_52)) {
        return x;
    }
    return x >= 0 ? (x + TWO_TO_52) - TWO_TO_52 : (x - TWO_TO_52) + TWO_TO_52;
}

/**
 * Drops the fraction, rounding towards zero (FIX).
 *
 * @param x  the number
 * @return   its whole part
 */
double number_fix(double x) {
    if (!(x < TWO_TO_52 && x > -TWO_TO_52)) {
        return x;
    }
    return (double)(int64_t)x;
}

/**
 * Rounds down (INT).
 *
 * @param x  the number
 * @return   the largest whole number not above it
 */
double number_floor(double x) {
    double t = number_fix(x);
    return t > x ? t - 1 : t;
}

/**
 * Square root (SQR).
 *
 * @param x  the number
 * @return   its square root; NaN if negative
 */
double number_sqrt(double x) {
    if (x < 0) {
        return __builtin_nan("");
    }
    long double r = x;
    __asm__("fsqrt" : "+t"(r));
    return (double)r;
}

/**
 * Sine (SIN), of an angle in radians.
 *
 * @param x  the angle
 * @return   its sine
 */
double number_sin(double x) {
    long double r = x;
    __asm__("fsin" : "+t"(r));
    return (double)r;
}

/**
 * Cosine (COS), of an angle in radians.
 *
 * @param x  the angle
 * @return   its cosine
 */
double number_cos(double x) {
    long double r = x;
    __asm__("fcos" : "+t"(r));
    return (double)r;
}

/**
 * Tangent (TAN), of an angle in radians. fptan pushes a 1 after the
 * result, which is popped.
 *
 * @param x  the angle
 * @return   its tangent
 */
double number_tan(double x) {
    long double r = x;
    __asm__("fptan\n\tfstp %%st(0)" : "+t"(r));
    return (double)r;
}

/**
 * Arctangent (ATN), in radians: fpatan works out atan(st1 / st0), here
 * atan(x / 1).
 *
 * @param x  the number
 * @return   its arctangent
 */
double number_atn(double x) {
    long double r = x;
    __asm__("fld1\n\tfpatan" : "+t"(r));
    return (double)r;
}

/**
 * The angle of a point from the x axis, in radians: fpatan works out
 * atan(st1 / st0), in the right quadrant.
 *
 * @param y  the point's y
 * @param x  the point's x
 * @return   the angle, from -pi to pi
 */
static double atan2_long(long double y, long double x) {
    __asm__("fpatan" : "+t"(x), "+u"(y));
    return (double)x;
}

/**
 * Arcsine (ASIN), in radians.
 *
 * @param x  the number, from -1 to 1
 * @return   its arcsine; NaN outside that range
 */
double number_asin(double x) {
    if (!(x >= -1 && x <= 1)) {
        return __builtin_nan("");
    }
    return atan2_long(x, number_sqrt(1 - x * x));
}

/**
 * Arccosine (ACOS), in radians.
 *
 * @param x  the number, from -1 to 1
 * @return   its arccosine; NaN outside that range
 */
double number_acos(double x) {
    if (!(x >= -1 && x <= 1)) {
        return __builtin_nan("");
    }
    return atan2_long(number_sqrt(1 - x * x), x);
}

/**
 * Base-2 logarithm, in long double: fyl2x works out st1 * log2(st0).
 *
 * @param x  the number, above 0
 * @return   log2(x)
 */
static long double log2_long(long double x) {
    __asm__("fld1\n\tfxch\n\tfyl2x" : "+t"(x));
    return x;
}

/**
 * Two to a power, in long double: f2xm1 gives 2^f - 1 for a fraction f
 * from -1 to 1, and fscale multiplies by 2 to the whole part.
 *
 * @param t  the power
 * @return   2^t; infinite or 0 when far out of range
 */
static long double exp2_long(long double t) {
    if (t > 16500) {
        return __builtin_infl();
    }
    if (t < -16500) {
        return 0;
    }

    long double whole = (long double)(int64_t)(t < 0 ? t - 0.5L : t + 0.5L);
    long double f     = t - whole;
    __asm__("f2xm1" : "+t"(f));
    long double m = f + 1.0L, r;
    __asm__("fscale" : "=t"(r) : "0"(m), "u"(whole));
    return r;
}

/**
 * e to a power (EXP).
 *
 * @param x  the power
 * @return   e^x; infinite if too big for a double
 */
double number_exp(double x) {
    long double log2e;
    __asm__("fldl2e" : "=t"(log2e));
    return (double)exp2_long(x * log2e);
}

/**
 * Natural logarithm (LOG): fyl2x with ln(2) as the factor.
 *
 * @param x  the number
 * @return   ln(x); NaN if not above 0
 */
double number_log(double x) {
    if (!(x > 0)) {
        return __builtin_nan("");
    }
    long double r = x;
    __asm__("fldln2\n\tfxch\n\tfyl2x" : "+t"(r));
    return (double)r;
}

/**
 * A number to a whole power, by repeated squaring, which is exact as long
 * as the result is.
 *
 * @param x  the base
 * @param n  the power
 * @return   x^n
 */
static long double power_whole(long double x, uint64_t n) {
    long double r = 1;
    while (n) {
        if (n & 1) {
            r *= x;
        }
        x *= x;
        n >>= 1;
    }
    return r;
}

/**
 * A number to a power (the ^ operator).
 *
 * @param x  the base
 * @param y  the power
 * @return   x^y; NaN for a negative base and a power with a fraction,
 *           infinite if too big
 */
double number_power(double x, double y) {
    /* Whole powers, also of negative numbers, by multiplying. */
    if (number_fix(y) == y && y < 4e18 && y > -4e18) {
        long double r = power_whole(x, (uint64_t)(y < 0 ? -y : y));
        return (double)(y < 0 ? 1 / r : r);
    }

    /* Others as 2^(y * log2(x)), which needs a positive base. */
    if (x < 0) {
        return __builtin_nan("");
    }
    if (x == 0) {
        return y > 0 ? 0 : __builtin_inf();
    }
    return (double)exp2_long(y * log2_long(x));
}

/**
 * Works out a positive number's first 15 significant digits, rounded.
 *
 * @param x       the number, above 0 and finite
 * @param digits  receives the 15 digits
 * @return        the power of ten of the first digit (1234.5: 3)
 */
static int decimal_digits(double x, char *digits) {
    union {
        double   d;
        uint64_t u;
    } bits = { .d = x };

    /* A first guess at the power of ten, from the power of two: log10(2)
     * is about 0.30103. Then scale to 15 digits, and correct the guess. */
    int      e2 = (int)((bits.u >> 52) & 0x7FF) - 1023;
    int      e  = (e2 * 30103 - (e2 < 0 ? 99999 : 0)) / 100000;
    uint64_t m  = 0;
    for (int tries = 0; tries < 4; tries++) {
        m = (uint64_t)(lexer_scale10(x, DIGITS - 1 - e) + 0.5L);
        if (m >= 1000000000000000ULL) {
            e++;
        } else if (m < 100000000000000ULL) {
            e--;
        } else {
            break;
        }
    }

    for (int i = DIGITS - 1; i >= 0; i--) {
        digits[i] = (char)('0' + m % 10);
        m /= 10;
    }
    return e;
}

/**
 * Writes digits with a power of ten, as in 1.5e+20.
 *
 * @param p       where to write
 * @param digits  the significant digits
 * @param n       how many
 * @param e       the power of ten
 * @return        where the text ends
 */
static char *put_exponent(char *p, const char *digits, int n, int e) {
    *p++ = digits[0];
    if (n > 1) {
        *p++ = '.';
        for (int i = 1; i < n; i++) {
            *p++ = digits[i];
        }
    }

    /* The power, with a sign and at least two digits. */
    *p++ = 'e';
    *p++ = e < 0 ? '-' : '+';
    e    = e < 0 ? -e : e;
    if (e >= 100) {
        *p++ = (char)('0' + e / 100);
    }
    *p++ = (char)('0' + e / 10 % 10);
    *p++ = (char)('0' + e % 10);
    return p;
}

/**
 * Writes digits with a decimal point where it belongs, as in 1234.5 or
 * 0.00125.
 *
 * @param p       where to write
 * @param digits  the significant digits
 * @param n       how many
 * @param e       the power of ten of the first
 * @return        where the text ends
 */
static char *put_fixed(char *p, const char *digits, int n, int e) {
    if (e < 0) {
        *p++ = '0';
        *p++ = '.';
        for (int i = -1; i > e; i--) {
            *p++ = '0';
        }
        for (int i = 0; i < n; i++) {
            *p++ = digits[i];
        }
        return p;
    }

    /* The whole part, then the fraction if any digits are left. */
    for (int i = 0; i <= e; i++) {
        *p++ = i < n ? digits[i] : '0';
    }
    if (n > e + 1) {
        *p++ = '.';
        for (int i = e + 1; i < n; i++) {
            *p++ = digits[i];
        }
    }
    return p;
}

/**
 * Turns a number into text, as PRINT and STR show it: up to 15
 * significant digits, in C's %g style.
 *
 * @param x    the number
 * @param out  receives the text (NUMBER_TEXT_MAX bytes), not NUL-terminated
 * @return     its length
 */
uint32_t number_format(double x, char *out) {
    char *p = out;
    if (!number_is_finite(x)) {
        const char *text = x != x ? "nan" : x < 0 ? "-inf" : "inf";
        while (*text) {
            *p++ = *text++;
        }
        return (uint32_t)(p - out);
    }
    if (x == 0) {
        *p = '0';
        return 1;
    }

    /* The digits without the zeros at the end, then in one form or the
     * other, as %g picks it. */
    if (x < 0) {
        *p++ = '-';
        x    = -x;
    }
    char digits[DIGITS];
    int  e = decimal_digits(x, digits);
    int  n = DIGITS;
    while (n > 1 && digits[n - 1] == '0') {
        n--;
    }
    p = (e < -4 || e >= DIGITS) ? put_exponent(p, digits, n, e) : put_fixed(p, digits, n, e);
    return (uint32_t)(p - out);
}

/**
 * Reads a number from the start of a text, as VAL and INPUT do: blanks,
 * a sign, then a number as BASIC writes it (12, -3.5, 1.5E3, &HFF). What
 * follows it is ignored.
 *
 * @param text    the text
 * @param length  its length
 * @param errors  where OVERFLOW is raised to
 * @param line    the program line, for the error
 * @return        the number; 0 if the text does not start with one
 */
double number_parse(const char *text, uint32_t length, basic_error_t *errors, uint32_t line) {
    uint32_t i = 0;
    while (i < length && (text[i] == ' ' || text[i] == '\t')) {
        i++;
    }
    bool minus = i < length && text[i] == '-';
    if (i < length && (text[i] == '-' || text[i] == '+')) {
        i++;
    }

    /* The lexer reads the number itself, just as in a program. */
    lexer_t lx;
    lexer_init(&lx, text + i, length - i, errors);
    token_t t = lexer_peek(&lx);
    if (t.type == TOK_ERROR && t.error == BASIC_ERR_OVERFLOW) {
        basic_raise(errors, BASIC_ERR_OVERFLOW, line);
    }
    if (t.type != TOK_NUMBER || t.offset != 0) {
        return 0;
    }
    return minus ? -t.number : t.number;
}
