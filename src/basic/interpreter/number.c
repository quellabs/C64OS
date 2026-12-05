/*
 * Numbers for the interpreter (number.h).
 */
#include "basic/interpreter/number.h"
#include "basic/lexer.h"

#define TWO_TO_52 4503599627370496.0 /* from here on every double is whole */
#define DIGITS    16                 /* significant digits shown, as fbc's %.16g */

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

/* A whole number of up to 9 * BIG_LIMBS decimal digits, enough for any
 * double's exact value: 9 digits per limb, the lowest first. */
#define BIG_LIMBS 90
#define BIG_BASE  1000000000U

typedef struct {
    uint32_t limb[BIG_LIMBS];
    uint32_t count;
} big_t;

/**
 * Multiplies a big number by a small one.
 *
 * @param b       the big number
 * @param factor  the factor, below 2^32
 */
static void big_multiply(big_t *b, uint32_t factor) {
    uint64_t carry = 0;
    for (uint32_t i = 0; i < b->count; i++) {
        uint64_t v = (uint64_t)b->limb[i] * factor + carry;
        b->limb[i] = (uint32_t)(v % BIG_BASE);
        carry      = v / BIG_BASE;
    }
    while (carry && b->count < BIG_LIMBS) {
        b->limb[b->count++] = (uint32_t)(carry % BIG_BASE);
        carry /= BIG_BASE;
    }
}

/**
 * Multiplies a big number by a power of a small base, in steps that fit.
 *
 * @param b      the big number
 * @param base   2 or 5
 * @param power  the power
 */
static void big_power(big_t *b, uint32_t base, uint32_t power) {
    uint32_t step  = base == 2 ? 29 : 13; /* 2^29 and 5^13 are below 2^31 */
    uint32_t chunk = 1;
    for (uint32_t i = 0; i < step; i++) {
        chunk *= base;
    }
    for (; power >= step; power -= step) {
        big_multiply(b, chunk);
    }
    for (; power > 0; power--) {
        big_multiply(b, base);
    }
}

/**
 * Writes a big number's decimal digits, the first first, without zeros in
 * front.
 *
 * @param b    the big number, not 0
 * @param out  receives the digits (9 * BIG_LIMBS)
 * @return     how many
 */
static uint32_t big_digits(const big_t *b, char *out) {
    uint32_t n   = 0;
    uint32_t top = b->limb[b->count - 1];
    char     first[10];
    uint32_t k = 0;
    for (; top; top /= 10) {
        first[k++] = (char)('0' + top % 10);
    }
    while (k > 0) {
        out[n++] = first[--k];
    }
    for (uint32_t i = b->count - 1; i-- > 0;) {
        for (uint32_t d = 0, v = b->limb[i], div = 100000000; d < 9; d++, div /= 10) {
            out[n++] = (char)('0' + v / div % 10);
        }
    }
    return n;
}

/**
 * Works out a positive number's exact decimal digits: its value is a
 * whole number m times 2^q, so m * 2^q, or m * 5^-q shifted -q places.
 *
 * @param x       the number, above 0 and finite
 * @param digits  receives the digits (9 * BIG_LIMBS)
 * @param count   receives how many
 * @return        the power of ten of the first digit (1234.5: 3)
 */
static int exact_digits(double x, char *digits, uint32_t *count) {
    union {
        double   d;
        uint64_t u;
    } bits = { .d = x };

    int      e2 = (int)((bits.u >> 52) & 0x7FF);
    uint64_t m  = bits.u & 0xFFFFFFFFFFFFFULL;
    int      q  = e2 ? e2 - 1075 : -1074; /* a subnormal number has no hidden bit */
    m |= e2 ? 1ULL << 52 : 0;

    big_t b = {
        { (uint32_t)(m % BIG_BASE), (uint32_t)(m / BIG_BASE % BIG_BASE),
         (uint32_t)(m / BIG_BASE / BIG_BASE) },
        3
    };
    while (b.count > 1 && b.limb[b.count - 1] == 0) {
        b.count--;
    }
    big_power(&b, q >= 0 ? 2 : 5, (uint32_t)(q >= 0 ? q : -q));
    *count = big_digits(&b, digits);
    return (int)*count - 1 - (q < 0 ? -q : 0);
}

/**
 * Rounds digits half up to fewer, carrying; 999... becomes 100...
 *
 * @param digits  the digits, changed in place
 * @param count   how many there are
 * @param keep    how many to keep
 * @return        1 if the carry made a new first digit, else 0
 */
static int round_digits(char *digits, uint32_t count, uint32_t keep) {
    if (count <= keep || digits[keep] < '5') {
        return 0;
    }
    int i = (int)keep - 1;
    for (; i >= 0 && digits[i] == '9'; i--) {
        digits[i] = '0';
    }
    if (i >= 0) {
        digits[i]++;
        return 0;
    }
    digits[0] = '1';
    return 1;
}

/**
 * Works out a positive number's first 16 significant digits as fbc's
 * %.16g gives them: Windows' C library rounds the exact value to 17
 * digits first, then those to 16 (so 1/7 ends in 429, not 428).
 *
 * @param x       the number, above 0 and finite
 * @param digits  receives the DIGITS digits
 * @return        the power of ten of the first digit (1234.5: 3)
 */
static int decimal_digits(double x, char *digits) {
    char     all[9 * BIG_LIMBS];
    uint32_t count;
    int      e = exact_digits(x, all, &count);
    while (count < DIGITS + 1) {
        all[count++] = '0';
    }

    e += round_digits(all, count, DIGITS + 1);
    e += round_digits(all, DIGITS + 1, DIGITS);
    for (uint32_t i = 0; i < DIGITS; i++) {
        digits[i] = all[i];
    }
    return e;
}

/**
 * Writes digits with a power of ten, as in 1.5e+020.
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

    /* The power, with a sign and three digits, as Windows' C library writes
     * it for fbc (1e+020). */
    *p++ = 'e';
    *p++ = e < 0 ? '-' : '+';
    e    = e < 0 ? -e : e;
    *p++ = (char)('0' + e / 100);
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
 * Turns a number into text, as PRINT and STR show it: up to 16
 * significant digits, as fbc's %.16g.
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
