/*
 * PRINT USING's formats (using.h), worked out as FreeBASIC's run-time
 * library does (rtlib/io_printusg.c, fb_PrintUsingFmtStr, fb_PrintUsingStr
 * and hPrintNumber): a number becomes whole digits and a power of ten,
 * then its text is built from the last character back to the first.
 */
#include "basic/interpreter/using.h"

#define MIN_EXP_DIGITS 3    /* ^^^ at least: an exponent's E, sign and digit */
#define MAX_EXP_DIGITS 5    /* ^^^^^ at most; more carets are text */
#define SINGLE_DIGITS  7    /* a SINGLE's digits for &, as fbc's SNG_AUTODIGS */
#define DOUBLE_DIGITS  16   /* a DOUBLE's digits, as fbc's DBL_MAXDIGS */
#define MAX_DIGITS     2036 /* digits that fit the text (fbc's MAX_DIGS) */

/* Flags of a number (fbc's VAL_*). */
enum {
    USING_NEGATIVE = 0x1,
    USING_INF      = 0x2,
    USING_IND      = 0x4,
    USING_NAN      = 0x8,
    USING_FLOAT    = 0x10,
    USING_SINGLE   = 0x20,
    USING_BOOLEAN  = 0x40,
};

/* Text shown in place of digits, last character in the low byte. */
#define CHARS(a, b, c, d) ((uint64_t)(a) << 24 | (uint64_t)(b) << 16 | (uint64_t)(c) << 8 | (d))
#define CHARS_INF         CHARS('#', 'I', 'N', 'F')
#define CHARS_IND         CHARS('#', 'I', 'N', 'D')
#define CHARS_NAN         CHARS('#', 'N', 'A', 'N')
#define CHARS_TRUNC       CHARS('$', '0', '0', '0') /* QB's: cut short, the text "rounds up" */
#define CHARS_TRUE        CHARS('t', 'r', 'u', 'e')
#define CHARS_FALSE       ((uint64_t)'f' << 32 | CHARS('a', 'l', 's', 'e'))

/* A number's field, as read from the format, and the number as it is
 * fitted into it; the text is built backwards from end. */
typedef struct {
    char     pad;                  /* the padding: ' ', or '*' for ** */
    int32_t  intdigs;              /* places before the point */
    int32_t  decdigs;              /* places after it; -1: no point */
    int32_t  expdigs;              /* carets: the exponent's places */
    bool     dollar, commas, plus; /* $$, a comma, a + sign */
    bool     sign_end, sign_start; /* a sign after the field, or before it */
    bool     amp;                  /* &: the number as it comes */
    bool     point;                /* a decimal point is shown */
    int32_t  toobig;               /* '%' signs before the text */
    uint64_t val;                  /* the digits */
    int32_t  val_exp;              /* their power of ten */
    int32_t  val_digs, val_zdigs;  /* how many digits; zeros after them */
    uint32_t flags;                /* USING_* */
    uint64_t chars;                /* text instead of digits (CHARS) */
    char    *start, *end;          /* the text: from end back to start */
} number_t;

/**
 * Ten to a power.
 *
 * @param n  the power, 0 to 19
 * @return   10^n; 0 outside that range
 */
static uint64_t pow10_u64(int32_t n) {
    if (n < 0 || n > 19) {
        return 0;
    }
    uint64_t r = 1;
    while (n-- > 0) {
        r *= 10;
    }
    return r;
}

/**
 * How many decimal digits a number has.
 *
 * @param a  the number
 * @return   its digits; 1 for 0
 */
static int32_t digit_count(uint64_t a) {
    int32_t n = 1;
    while (a >= 10) {
        a /= 10;
        n++;
    }
    return n;
}

/**
 * Divides by a power of ten, rounding half up (fbc's hDivPow10_ULL).
 *
 * @param a  the number
 * @param n  the power, 0 or more
 * @return   a / 10^n, rounded
 */
static uint64_t divide_pow10(uint64_t a, int32_t n) {
    if (n > 19) {
        return 0;
    }
    uint64_t b = pow10_u64(n);
    return a / b + (a % b >= (b + 1) / 2 ? 1 : 0);
}

/**
 * Turns a positive finite double into up to 16 digits and a power of ten,
 * from its bits, as fbc's hScaleDoubleToULL does.
 *
 * @param x    the number, more than 0
 * @param exp  receives the power of ten
 * @return     the digits
 */
static uint64_t scale_double(double x, int32_t *exp) {
    union {
        double   d;
        uint64_t u;
    } bits = { .d = x };

    int32_t  pow2 = (int32_t)(bits.u >> 52) - 1023, pow10 = 0;
    uint64_t v = bits.u & ((1ULL << 52) - 1);
    if (pow2 > -1023) {
        v |= 1ULL << 52; /* normalised */
    } else {
        pow2 += 1; /* denormal */
    }
    pow2 -= 52;

    /* Times two, dividing by five where it would not fit; halves,
     * multiplying by five where it does. */
    for (; pow2 > 0; pow2--) {
        if (v < 1ULL << 63) {
            v *= 2;
        } else {
            v = (v - 3) / 5 + 1;
            pow10++;
        }
    }
    for (; pow2 < 0; pow2++) {
        if (v <= 0x3333333333333333ULL) {
            v *= 5; /* times 10 / 2: one power of ten less */
            pow10--;
        } else {
            v = v / 2 + (v & (v / 2) & 1);
        }
    }

    int32_t digits = digit_count(v);
    if (digits > DOUBLE_DIGITS) {
        v = divide_pow10(v, digits - DOUBLE_DIGITS);
        pow10 += digits - DOUBLE_DIGITS;
    }
    *exp = pow10;
    return v;
}

/**
 * A DOUBLE or SINGLE to format (fb_PrintUsingDouble, fb_PrintUsingSingle).
 * -0 is negative, as its sign bit says.
 *
 * @param x       the number
 * @param single  whether it is a SINGLE
 * @return        it, for using_number
 */
using_value_t using_double(double x, bool single) {
    union {
        double   d;
        uint64_t u;
    } bits = { .d = x };

    using_value_t v         = { 1, 0, USING_FLOAT | (single ? USING_SINGLE : 0) };
    uint64_t      magnitude = bits.u & 0x7FFFFFFFFFFFFFFFULL;
    if (bits.u >> 63) {
        v.flags |= USING_NEGATIVE;
    }

    /* Zero, a finite number, or infinity, -1.#IND (0xFFF8...) or a NaN. */
    if (magnitude == 0) {
        v.digits = 0;
    } else if (magnitude < 0x7FF0000000000000ULL) {
        v.digits = scale_double(x < 0 ? -x : x, &v.exp);
    } else if (magnitude == 0x7FF0000000000000ULL) {
        v.flags |= USING_INF;
    } else {
        v.flags |= bits.u == 0xFFF8000000000000ULL ? USING_IND : USING_NAN;
    }
    return v;
}

/**
 * A whole number to format (fb_PrintUsingLongint, fb_PrintUsingULongint).
 *
 * @param x            the number; an unsigned one as its bits
 * @param is_unsigned  whether it is unsigned
 * @return             it, for using_number
 */
using_value_t using_whole(int64_t x, bool is_unsigned) {
    if (!is_unsigned && x < 0) {
        return (using_value_t){ 0 - (uint64_t)x, 0, USING_NEGATIVE };
    }
    return (using_value_t){ (uint64_t)x, 0, 0 };
}

/**
 * A BOOLEAN to format (fb_PrintUsingBoolean): true is -1, but "true" for &.
 *
 * @param x  the BOOLEAN
 * @return   it, for using_number
 */
using_value_t using_boolean(bool x) {
    return (using_value_t){ x ? 1 : 0, 0, USING_BOOLEAN | (x ? USING_NEGATIVE : 0) };
}

/**
 * The character of the format at a place, or -1 past its end.
 *
 * @param u  the format
 * @param i  how far past the place being read
 * @return   the character
 */
static int at(const using_format_t *u, uint32_t i) {
    return u->pos + i < u->length ? (unsigned char)u->text[u->pos + i] : -1;
}

/**
 * Whether a field starts at the place being read (fb_PrintUsingFmtStr's
 * test): #, !, &, \, ** or $$, .#, or + before #, $$, ** or .#.
 *
 * @param u  the format
 * @return   true if one does
 */
static bool field_starts(const using_format_t *u) {
    int c = at(u, 0), nc = at(u, 1), nnc = at(u, 2);
    switch (c) {
    case '#':
    case '!':
    case '&':
    case '\\':
        return true;
    case '*':
    case '$':
        return nc == c;
    case '.':
        return nc == '#';
    case '+':
        return nc == '#' || ((nc == '$' || nc == '*') && nnc == nc) || (nc == '.' && nnc == '#');
    default:
        return false;
    }
}

/**
 * Takes the format's text up to the next field: "_" before a character
 * makes it text (a last "_" is itself).
 *
 * @param u     the format
 * @param out   receives the text
 * @param room  how much out takes
 * @return      how much was taken; less than room once a field or the
 *              end is reached
 */
uint32_t using_literal(using_format_t *u, char *out, uint32_t room) {
    uint32_t n = 0;
    while (n < room && u->pos < u->length && !field_starts(u)) {
        if (at(u, 0) == '_' && u->pos + 1 < u->length) {
            u->pos++;
        }
        out[n++] = u->text[u->pos++];
    }
    return n;
}

/**
 * Reads a string's field, if one is next: !, &, or \ and spaces up to
 * another \ (its width counts both). Anything else is no field, and is
 * left for the text after.
 *
 * @param u      the format
 * @param width  receives a \  \ field's width
 * @return       the field's kind
 */
using_string_t using_string(using_format_t *u, uint32_t *width) {
    int c = at(u, 0);
    if (c == '!' || c == '&') {
        u->pos++;
        return c == '!' ? USING_FIRST : USING_ALL;
    }
    if (c != '\\' || (at(u, 1) != ' ' && at(u, 1) != '\\')) {
        return USING_NONE;
    }

    /* Spaces up to the closing \; a field not closed takes nothing, and
     * what ends it is text. */
    uint32_t i = 1;
    while (at(u, i) == ' ') {
        i++;
    }
    if (at(u, i) != '\\') {
        u->pos += i;
        return USING_NONE;
    }
    u->pos += i + 1;
    *width = i + 1;
    return USING_FIELD;
}

/**
 * Takes one character of a number's field into it, as hPrintNumber's
 * reading of the format does.
 *
 * @param n     the field so far
 * @param c     the character
 * @param last  the character before it, or -1
 * @return      false if it is not part of the field (which ends there)
 */
static bool field_char(number_t *n, int c, int last) {
    bool before = n->intdigs == 0 && n->decdigs == -1; /* nothing before the point yet */
    switch (c) {
    case '#':
        if (n->expdigs != 0) {
            return false;
        }
        *(n->decdigs != -1 ? &n->decdigs : &n->intdigs) += 1;
        return true;
    case '.':
    case ',':
        if (n->decdigs != -1 || n->expdigs != 0) {
            return false;
        }
        if (c == '.') {
            n->decdigs = 0;
        } else {
            n->commas = true;
            n->intdigs++;
        }
        return true;
    case '*':
        if (!before && !(n->intdigs == 1 && last == '*')) {
            return false;
        }
        n->pad = '*';
        n->intdigs++;
        return true;
    case '$':
        if (last != '*' && !before) {
            return false;
        }
        if (last != '*' && n->dollar) {
            n->intdigs++; /* the second of $$ */
        }
        n->dollar = true;
        return true;
    default:
        return false;
    }
}

/**
 * Takes a sign, a caret or & into a number's field, as hPrintNumber's
 * reading of the format does.
 *
 * @param n  the field so far
 * @param c  the character
 * @return   false if it is not part of the field (which ends there)
 */
static bool field_mark(number_t *n, int c) {
    bool before = n->intdigs == 0 && n->decdigs == -1;
    switch (c) {
    case '+':
    case '-':
        if (n->sign_start || (!before && n->expdigs != 0 && n->expdigs < MIN_EXP_DIGITS)) {
            return false;
        }
        n->plus                                   = n->plus || c == '+';
        *(before ? &n->sign_start : &n->sign_end) = true;
        return true;
    case '^':
        if (n->expdigs >= MAX_EXP_DIGITS) {
            return false;
        }
        n->expdigs++;
        return true;
    case '&':
        if (!before || n->sign_start) {
            return false;
        }
        n->amp = true;
        return true;
    default:
        return false;
    }
}

/**
 * Reads a number's field from the format: it ends at the first character
 * that does not fit it, or just after a sign that ends it or after &.
 *
 * @param u  the format
 * @param n  receives the field
 */
static void read_field(using_format_t *u, number_t *n) {
    int last   = -1;
    n->pad     = ' ';
    n->decdigs = -1;
    while (u->pos < u->length && !n->sign_end && !n->amp) {
        int c = at(u, 0);
        if (!field_char(n, c, last) && !field_mark(n, c)) {
            return;
        }
        u->pos++;
        last = c;
    }
}

/**
 * Puts a character in front of the text built so far; a text that does
 * not fit is cut short.
 *
 * @param n  the number
 * @param c  the character
 */
static void put_char(number_t *n, int c) {
    if (n->end > n->start) {
        *--n->end = (char)c;
    }
}

/**
 * Sets up INF, IND and NaN (1.#INF and the others: the digits 1.1234 are
 * a place holder) and a BOOLEAN for & ("true", "false"), then counts the
 * digits.
 *
 * @param n  the number
 */
static void special_values(number_t *n) {
    if (n->flags & (USING_INF | USING_IND | USING_NAN)) {
        n->chars   = (n->flags & USING_INF)   ? CHARS_INF
                     : (n->flags & USING_IND) ? CHARS_IND
                                              : CHARS_NAN;
        n->val     = 11234;
        n->val_exp = -4;
    }
    if (n->amp && (n->flags & USING_BOOLEAN)) {
        n->chars   = n->val != 0 ? CHARS_TRUE : CHARS_FALSE;
        n->val     = n->val != 0 ? 1234 : 12345;
        n->val_exp = 0;
        n->flags &= ~(uint32_t)USING_NEGATIVE;
    }
    n->val_digs  = n->val != 0 ? digit_count(n->val) : 0;
    n->val_zdigs = 0;
}

/**
 * Rounds the digits to fewer, keeping a power of ten that rounding up
 * reached as one digit 1.
 *
 * @param n      the number
 * @param drop   how many digits to drop
 * @param floor  the power of ten to keep if nothing is left
 */
static void drop_digits(number_t *n, int32_t drop, int32_t floor) {
    n->val = divide_pow10(n->val, drop);
    n->val_exp += drop;
    n->val_digs -= drop;
    if (n->val == 0) {
        n->val_digs = 0;
        n->val_exp  = floor;
    } else if (n->val == pow10_u64(n->val_digs)) {
        n->val = 1;
        n->val_exp += n->val_digs;
        n->val_digs = 1;
    }
}

/**
 * Makes the field of &: the number as it comes, a SINGLE to 7 digits,
 * without trailing zeros of a fraction; a float far from 1 in E notation.
 *
 * @param n  the number
 */
static void natural_field(number_t *n) {
    bool is_float = n->flags & USING_FLOAT, single = n->flags & USING_SINGLE;
    if (single && n->val_digs > SINGLE_DIGITS) {
        drop_digits(n, n->val_digs - SINGLE_DIGITS, -n->decdigs);
    }
    while (is_float && n->val_digs > 1 && n->val % 10 == 0) {
        n->val /= 10;
        n->val_digs--;
        n->val_exp++;
    }

    /* As many places as the digits need; E notation past 16 (a SINGLE's 7)
     * places, or for a number smaller than 0.001. */
    int32_t top = n->val_digs + n->val_exp;
    n->intdigs  = top > 0 ? top : 1;
    if (n->val_exp < 0) {
        n->decdigs = -n->val_exp;
    }
    if (is_float && (n->intdigs > 16 || (single && n->intdigs > 7) || top - 1 < -MIN_EXP_DIGITS)) {
        n->intdigs = 1;
        n->decdigs = n->val_digs - 1;
        n->expdigs = 2 + digit_count((uint64_t)(top - 1 < 0 ? 1 - top : top - 1));
        n->expdigs = n->expdigs < MIN_EXP_DIGITS + 1 ? MIN_EXP_DIGITS : n->expdigs;
    }
    n->sign_start = n->sign_start || (n->flags & USING_NEGATIVE);
}

/**
 * Keeps the places to what the text holds, and works out the point.
 *
 * @param n  the number
 */
static void crop_places(number_t *n) {
    if (n->intdigs + 1 + n->decdigs > MAX_DIGITS) {
        n->decdigs -= n->intdigs + 1 + n->decdigs - MAX_DIGITS;
        if (n->decdigs < -1) {
            n->intdigs -= -1 - n->decdigs;
            n->decdigs = -1;
        }
    }
    n->point = n->decdigs > -1;
    if (!n->point) {
        n->decdigs = 0;
    }
}

/**
 * Puts the sign at the end, if the field has one there; otherwise a
 * negative number without a sign in the field takes a place for its "-".
 *
 * @param n  the number
 */
static void end_sign(number_t *n) {
    bool negative = n->flags & USING_NEGATIVE;
    if (n->sign_end) {
        put_char(n, negative ? '-' : n->plus ? '+' : ' ');
    } else if (negative && !n->sign_start) {
        n->sign_start = true;
        n->intdigs--;
    }
}

/**
 * Fits the number to the places of a field without an exponent: rounded
 * to its decimals; with too many whole digits, more places and a "%", or
 * E notation if even three more would not do.
 *
 * @param n  the number
 */
static void fixed_point(number_t *n) {
    for (; n->expdigs > 0; n->expdigs--) {
        put_char(n, '^'); /* too few carets for an exponent: text */
    }
    uint64_t val0  = n->val;
    int32_t  digs0 = n->val_digs, exp0 = n->val_exp;
    if (n->val_exp < -n->decdigs) {
        drop_digits(n, -n->decdigs - exp0, -n->decdigs);
    }

    /* The whole digits, with their commas. */
    int32_t whole = n->val_digs + n->val_exp < 0 ? 0 : n->val_digs + n->val_exp;
    if (n->commas) {
        whole += (whole - 1) / 3;
    }
    if (whole > n->intdigs + MIN_EXP_DIGITS) {
        n->expdigs   = MIN_EXP_DIGITS;
        n->toobig    = 1;
        n->val       = val0;
        n->val_digs  = digs0;
        n->val_exp   = exp0;
        n->val_zdigs = 0;
        return;
    }
    if (whole > n->intdigs) {
        n->intdigs = whole;
        n->toobig  = 1;
    }
    if (n->val_exp > -n->decdigs) {
        n->val_zdigs = n->val_exp + n->decdigs; /* zeros up to the point's place */
        n->val_exp   = -n->decdigs;
    }
}

/**
 * Fits the number's digits to the places of a field with an exponent: a
 * positive number without a sign leaves the first place for one.
 *
 * @param n  the number
 */
static void exponent_digits(number_t *n) {
    n->commas = false;
    if (n->intdigs == -1 || (n->intdigs == 0 && n->decdigs == 0)) {
        n->intdigs++;
        n->toobig = 1;
    }
    int32_t total = n->intdigs + n->decdigs;
    n->val_exp += n->decdigs;
    if (!n->amp && !(n->flags & USING_NEGATIVE) && !n->sign_start && !n->sign_end && n->intdigs >= 1
        && total > 1) {
        total--;
    }

    if (n->val == 0) {
        n->val_exp   = 0;
        n->val_zdigs = n->decdigs;
    } else if (n->val_digs < total) {
        n->val_zdigs = total - n->val_digs;
        n->val_exp -= n->val_zdigs;
    } else if (n->val_digs > total) {
        n->val = divide_pow10(n->val, n->val_digs - total);
        n->val_exp += n->val_digs - total;
        n->val_digs  = total;
        n->val_zdigs = 0;
        if (n->val >= pow10_u64(n->val_digs)) {
            n->val /= 10;
            n->val_exp++;
        }
    }
}

/**
 * Puts the exponent: E, its sign and its digits, at least as many as the
 * carets ask for; more digits than one caret holds get a "%" before them.
 *
 * @param n  the number
 */
static void put_exponent(number_t *n) {
    char    sign = n->val_exp < 0 ? '-' : '+';
    int32_t e    = n->val_exp < 0 ? -n->val_exp : n->val_exp;
    for (; n->expdigs > MIN_EXP_DIGITS; n->expdigs--) {
        put_char(n, '0' + e % 10);
        e /= 10;
    }
    if (e > 9) {
        do {
            put_char(n, '0' + e % 10);
            e /= 10;
        } while (e > 9);
        put_char(n, '0' + e);
        put_char(n, '%');
    } else {
        put_char(n, '0' + e);
    }
    put_char(n, sign);
    put_char(n, 'E');
    n->expdigs = 0;
}

/**
 * Puts the next digit, from the last: a zero added after the digits, or
 * one of them (or of the text in place of them).
 *
 * @param n  the number
 */
static void put_digit(number_t *n) {
    if (n->val_zdigs > 0) {
        put_char(n, '0');
        n->val_zdigs--;
    } else if (n->val_digs > 0) {
        put_char(n, n->chars != 0 ? (int)(n->chars & 0xFF) : '0' + (int)(n->val % 10));
        n->chars >>= n->chars != 0 ? 8 : 0;
        n->val /= 10;
        n->val_digs--;
    } else {
        put_char(n, '0');
    }
}

/**
 * Puts the places before the point, from the last: digits, with a comma
 * before every third, a 0 if there are none; then the padding, after the
 * dollar and sign.
 *
 * @param n  the number
 */
static void put_whole(number_t *n) {
    for (int32_t i = 0;; i++, n->intdigs--) {
        if (n->commas && (i & 3) == 3 && n->val_digs > 0) {
            put_char(n, ',');
        } else if (n->val_zdigs > 0 || n->val_digs > 0 || (i == 0 && n->intdigs > 0)) {
            put_digit(n);
        } else {
            break;
        }
    }
    if (n->dollar) {
        put_char(n, '$');
    }
    if (n->sign_start) {
        put_char(n, (n->flags & USING_NEGATIVE) ? '-' : n->plus ? '+' : n->pad);
    }
    for (; n->intdigs > 0; n->intdigs--) {
        put_char(n, n->pad);
    }
    for (; n->toobig > 0; n->toobig--) {
        put_char(n, '%');
    }
}

/**
 * Builds the number's text into its field: hPrintNumber's steps after it
 * reads the field.
 *
 * @param n  the number, its field read
 */
static void build(number_t *n) {
    special_values(n);
    if (n->amp) {
        natural_field(n);
    }
    crop_places(n);
    end_sign(n);
    if (n->expdigs < MIN_EXP_DIGITS) {
        fixed_point(n);
    }
    if (n->expdigs > 0) {
        exponent_digits(n);
        put_exponent(n);
    }

    /* INF, IND or NaN with too few places: "%" and QB's cut-short text. */
    if (n->chars != 0 && n->val_digs < 5 && !(n->flags & USING_BOOLEAN)) {
        n->toobig = 1;
        n->chars  = n->val_digs > 1 ? CHARS_TRUNC >> (8 * (5 - n->val_digs)) : 0;
    }
    if (n->point) {
        for (; n->decdigs > 0; n->decdigs--) {
            put_digit(n);
        }
        put_char(n, '.');
    }
    put_whole(n);
}

/**
 * Formats a number by the field next in the format (none there: as for a
 * field without places, "%5"): the field is read, then the number put in.
 *
 * @param u    the format
 * @param v    the number
 * @param out  receives the text, USING_NUMBER_MAX bytes
 * @return     its length
 */
uint32_t using_number(using_format_t *u, using_value_t v, char *out) {
    number_t n = { 0 };
    read_field(u, &n);
    n.val     = v.digits;
    n.val_exp = v.exp;
    n.flags   = v.flags;
    n.start   = out;
    n.end     = out + USING_NUMBER_MAX;
    build(&n);

    /* The text was built at the end of out: move it to the start. */
    uint32_t length = (uint32_t)(out + USING_NUMBER_MAX - n.end);
    for (uint32_t i = 0; i < length; i++) {
        out[i] = n.end[i];
    }
    return length;
}
