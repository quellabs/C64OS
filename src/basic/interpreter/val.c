/*
 * Text into numbers, as FreeBASIC's run-time library reads it (number.h):
 * VAL, VALINT, VALLNG, VALUINT and VALULNG, and READ, which reads every
 * DATA value as text (rtlib str_convfrom*.c). Each skips the spaces in
 * front, reads "&H", "&O", "&B" or "&" numbers itself and leaves the rest
 * to the C library's strtod, strtoul or strtoull, as MinGW has them on
 * 64-bit Windows: unsigned long is 32 bits there.
 */
#include "basic/interpreter/number.h"
#include <float.h>
#include "basic/lexer.h"

#define EXPONENT_LIMIT 99999 /* a written exponent beyond this is as good as infinite */

/* A text being read, and where in it. */
typedef struct {
    const char *text;
    uint32_t    length;
    uint32_t    at;
} reader_t;

/**
 * The character a reader is at.
 *
 * @param r       the reader
 * @param ahead   how far past it to look
 * @return        that character; 0 past the end
 */
static char peek(const reader_t *r, uint32_t ahead) {
    return r->at + ahead < r->length ? r->text[r->at + ahead] : 0;
}

/**
 * A character in upper case.
 *
 * @param c  the character
 * @return   it, A-Z for a-z
 */
static char upper(char c) {
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

/**
 * The value of a digit in a radix.
 *
 * @param c      the character
 * @param radix  2, 8, 10 or 16
 * @return       its value; -1 if it is no digit of the radix
 */
static int digit_value(char c, uint32_t radix) {
    int d = -1;
    if (c >= '0' && c <= '9') {
        d = c - '0';
    } else if (upper(c) >= 'A' && upper(c) <= 'F') {
        d = upper(c) - 'A' + 10;
    }
    return d >= 0 && (uint32_t)d < radix ? d : -1;
}

/**
 * Skips the spaces at the start of a text, as the run-time library does
 * before it looks for "&" (fb_hStrSkipChar): spaces only, no tabs.
 *
 * @param r  the reader
 */
static void skip_spaces(reader_t *r) {
    while (peek(r, 0) == ' ') {
        r->at++;
    }
}

/**
 * Skips white space, as the C library's conversions do (isspace): spaces,
 * tabs and the line and page ends.
 *
 * @param r  the reader
 */
static void skip_white(reader_t *r) {
    char c = peek(r, 0);
    while (c == ' ' || (c >= '\t' && c <= '\r')) {
        r->at++;
        c = peek(r, 0);
    }
}

/**
 * Reads the radix of a number written with "&": &H, &O, &B, or & alone
 * for octal, and moves past it.
 *
 * @param r  the reader, past the spaces
 * @return   16, 8 or 2; 10 if the text does not start with "&" and one
 *           more character
 */
static uint32_t radix_prefix(reader_t *r) {
    if (peek(r, 0) != '&' || r->at + 2 > r->length) {
        return 10;
    }
    char letter = upper(peek(r, 1));
    if (letter == 'H' || letter == 'O' || letter == 'B') {
        r->at += 2;
        return letter == 'H' ? 16 : letter == 'O' ? 8 : 2;
    }
    r->at += 1;
    return 8;
}

/**
 * Reads the digits of a number written with "&" as the run-time library
 * does (fb_hStrRadix2Longint): up to the first that is no digit, keeping
 * the low 64 bits.
 *
 * @param r      the reader, past the prefix
 * @param radix  16, 8 or 2
 * @return       the number
 */
static uint64_t radix_digits(reader_t *r, uint32_t radix) {
    uint64_t v = 0;
    int      d;
    while ((d = digit_value(peek(r, 0), radix)) >= 0) {
        v = v * radix + (uint64_t)d;
        r->at++;
    }
    return v;
}

/**
 * Reads a whole number as the C library's strtoul and strtoull do: white
 * space, a sign, "0x" in base 16, then digits. One past max is max; a minus
 * sign negates the number, in the bits of max.
 *
 * @param r     the reader
 * @param base  10 or 16 (or 8 or 2)
 * @param max   the largest number: 2^32-1 for unsigned long, 2^64-1 for
 *              unsigned long long
 * @return      the number
 */
static uint64_t c_strtoul(reader_t *r, uint32_t base, uint64_t max) {
    skip_white(r);
    bool minus = peek(r, 0) == '-';
    if (minus || peek(r, 0) == '+') {
        r->at++;
    }
    if (base == 16 && peek(r, 0) == '0' && upper(peek(r, 1)) == 'X'
        && digit_value(peek(r, 2), 16) >= 0) {
        r->at += 2;
    }

    /* Past max it stays at max, whatever the sign. */
    uint64_t v    = 0;
    bool     over = false;
    int      d;
    while ((d = digit_value(peek(r, 0), base)) >= 0) {
        over = over || v > (max - (uint64_t)d) / base;
        v    = v * base + (uint64_t)d;
        r->at++;
    }
    if (over) {
        return max;
    }
    return minus ? (0 - v) & max : v;
}

/**
 * Whether a text goes on with a word, in any case, and if so moves past it.
 *
 * @param r     the reader
 * @param word  the word, in upper case
 * @return      true if it was there
 */
static bool take_word(reader_t *r, const char *word) {
    uint32_t n = 0;
    while (word[n]) {
        if (upper(peek(r, n)) != word[n]) {
            return false;
        }
        n++;
    }
    r->at += n;
    return true;
}

/**
 * Reads an exponent: one of two letters in any case, then a signed number.
 * Without digits after it there is none, and the reader stays.
 *
 * @param r       the reader, at the letter
 * @param letter  the letter: E, or P for a binary exponent
 * @param other   another letter that may stand for it: D (FreeBASIC turns
 *                D into E before strtod sees it)
 * @return        the exponent, within +/-EXPONENT_LIMIT; 0 if there is none
 */
static int read_exponent(reader_t *r, char letter, char other) {
    char     c     = upper(peek(r, 0));
    uint32_t n     = 1;
    bool     minus = peek(r, n) == '-';
    if (minus || peek(r, n) == '+') {
        n++;
    }
    if ((c != letter && c != other) || digit_value(peek(r, n), 10) < 0) {
        return 0;
    }

    r->at += n;
    int e = 0;
    while (digit_value(peek(r, 0), 10) >= 0) {
        e = e < EXPONENT_LIMIT ? e * 10 + (peek(r, 0) - '0') : EXPONENT_LIMIT;
        r->at++;
    }
    return minus ? -e : e;
}

/**
 * Reads a decimal number as strtod does: digits with perhaps a point
 * between or around them, and an exponent. The digits are scaled as the
 * lexer scales a number in a program (lexer_scale10).
 *
 * @param r      the reader, at the first digit or the point
 * @param value  receives the number
 * @return       false if no digit is there (and nothing is read)
 */
static bool read_decimal(reader_t *r, double *value) {
    uint64_t mant   = 0;
    int      digits = 0, exponent = 0, d;
    bool     fraction = false, any = false;
    uint32_t start = r->at;
    for (char c = peek(r, 0); (d = digit_value(c, 10)) >= 0 || (c == '.' && !fraction);
         c      = peek(r, 0)) {
        r->at++;
        if (d < 0) {
            fraction = true;
        } else {
            lexer_add_digit(&mant, &digits, &exponent, d, fraction);
            any = true;
        }
    }
    if (!any) {
        r->at = start;
        return false;
    }

    exponent += read_exponent(r, 'E', 'D');
    long double scaled = lexer_scale10((long double)mant, exponent);
    *value             = scaled > DBL_MAX ? __builtin_inf() : (double)scaled;
    return true;
}

/**
 * Reads a hexadecimal number as strtod does after "0x": hex digits, perhaps
 * a point among them, and "P" with a binary exponent.
 *
 * @param r  the reader, past the "0x"
 * @return   the number
 */
static double read_hex_float(reader_t *r) {
    long double value    = 0;
    int         exponent = 0, d;
    bool        fraction = false;
    for (char c = peek(r, 0); (d = digit_value(c, 16)) >= 0 || (c == '.' && !fraction);
         c      = peek(r, 0)) {
        r->at++;
        if (d < 0) {
            fraction = true;
        } else {
            value = value * 16 + d;
            exponent -= fraction ? 4 : 0;
        }
    }

    /* The exponent is a power of two: halving or doubling is exact. */
    exponent += read_exponent(r, 'P', 'P');
    for (; exponent < 0 && value != 0; exponent++) {
        value /= 2;
    }
    for (; exponent > 0 && value <= DBL_MAX; exponent--) {
        value *= 2;
    }
    return value > DBL_MAX ? __builtin_inf() : (double)value;
}

/**
 * Reads the NaN after "NAN" as MinGW's strtod does: the quiet one
 * (0x7FF8000000000000), which Windows prints 1.#QNAN, or, with "(digits)"
 * after it, one of those hex digits in its low bits, which Windows prints
 * 1.#SNAN unless they set the quiet bit.
 *
 * @param r  the reader, past "NAN"
 * @return   the NaN
 */
static double read_nan(reader_t *r) {
    union {
        uint64_t u;
        double   d;
    } bits = { .u = 0x7FF8000000000000ULL };

    /* The digits count only with the closing parenthesis. */
    uint32_t n       = 1;
    uint64_t payload = 0;
    int      d;
    while (peek(r, 0) == '(' && (d = digit_value(peek(r, n), 16)) >= 0) {
        payload = payload << 4 | (uint64_t)d;
        n++;
    }
    payload &= 0x000FFFFFFFFFFFFFULL;
    if (peek(r, 0) == '(' && peek(r, n) == ')' && payload != 0) {
        r->at += n + 1;
        bits.u = 0x7FF0000000000000ULL | payload;
    }
    return bits.d;
}

/**
 * Reads a number as MinGW's strtod does: white space, a sign, then INF or
 * INFINITY, NAN, a hexadecimal number after "0x", or a decimal one.
 *
 * @param r  the reader
 * @return   the number; 0 if none is there, -0 for a minus sign with
 *           something other than a number after it, as Windows' strtod
 *           gives it
 */
static double c_strtod(reader_t *r) {
    skip_white(r);
    bool minus = peek(r, 0) == '-';
    if (minus || peek(r, 0) == '+') {
        r->at++;
    }

    double value = 0;
    if (take_word(r, "INF")) {
        take_word(r, "INITY");
        value = __builtin_inf();
    } else if (take_word(r, "NAN")) {
        value = read_nan(r);
    } else if (peek(r, 0) == '0' && upper(peek(r, 1)) == 'X') {
        r->at += 2;
        value = read_hex_float(r);
    } else if (!read_decimal(r, &value) && r->at >= r->length) {
        return 0;
    }
    return minus ? -value : value;
}

/**
 * Reads a number from a text as VAL does (fb_hStr2Double): a number with
 * "&" in its digits' bits as a LONGINT, "0x" at the start as 0, anything
 * else as strtod reads it. What follows the number is ignored.
 *
 * @param text    the text
 * @param length  its length
 * @return        the number; 0 if the text does not start with one
 */
double number_val(const char *text, uint32_t length) {
    reader_t r = { text, length, 0 };
    skip_spaces(&r);
    uint32_t radix = radix_prefix(&r);
    if (radix != 10) {
        return (double)(int64_t)radix_digits(&r, radix);
    }
    if (peek(&r, 0) == '0' && upper(peek(&r, 1)) == 'X') {
        return 0; /* only &H is FreeBASIC's way to write hexadecimal */
    }
    return c_strtod(&r);
}

/**
 * Reads a whole number from a text as VALLNG and VALULNG do
 * (fb_hStr2Longint, fb_hStr2ULongint): a number with "&" in 64 bits, any
 * other as strtoull reads it, which stops at a point.
 *
 * @param text    the text
 * @param length  its length
 * @return        the number's 64 bits
 */
uint64_t number_val_longint(const char *text, uint32_t length) {
    reader_t r = { text, length, 0 };
    skip_spaces(&r);
    uint32_t radix = radix_prefix(&r);
    if (radix != 10) {
        return radix_digits(&r, radix);
    }
    return c_strtoul(&r, 10, UINT64_MAX);
}

/**
 * Reads a whole number from a text as VALINT does (fb_hStr2Int): a number
 * with "&" in 32 bits, any other as the 32-bit strtoul reads it, so one
 * past 4294967295 is 4294967295.
 *
 * @param text    the text
 * @param length  its length
 * @return        the number's 32 bits, as a LONG
 */
int32_t number_val_long(const char *text, uint32_t length) {
    reader_t r = { text, length, 0 };
    skip_spaces(&r);
    uint32_t radix = radix_prefix(&r);
    if (radix != 10) {
        return (int32_t)(uint32_t)radix_digits(&r, radix);
    }
    return (int32_t)(uint32_t)c_strtoul(&r, 10, UINT32_MAX);
}

/**
 * Reads a whole number from a text as VALUINT does (fb_hStr2UInt): every
 * number with the 32-bit strtoul, in the radix "&" gives (which lets
 * "&H0x10" be 16).
 *
 * @param text    the text
 * @param length  its length
 * @return        the number, as a ULONG
 */
uint32_t number_val_ulong(const char *text, uint32_t length) {
    reader_t r = { text, length, 0 };
    skip_spaces(&r);
    uint32_t radix = radix_prefix(&r);
    return (uint32_t)c_strtoul(&r, radix, UINT32_MAX);
}
