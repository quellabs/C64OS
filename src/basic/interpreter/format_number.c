/*
 * FORMAT's numbers (format.h): the digits of a number as a mask places
 * them, rounded as fbc's rtlib rounds them (str_format.c), and a number
 * written without a mask. See docs/basic.md, "Formatted text", for where
 * this differs from fbc on purpose.
 */

#include "basic/interpreter/format.h"
#include "basic/interpreter/number.h"
#include "lib/lib.h"

#define TWO_TO_64 18446744073709551616.0
#define FIX_MAX   19 /* fbc's FB_MAXFIXLEN: whole digits a ULONGINT always holds */

/**
 * Ten to a whole power, as fbc's pow(10, n) gives it (as 10 ^ n): a hair
 * above for some negative powers (10^-2 is 0.010000000000000002).
 *
 * @param n  the power
 * @return   10^n
 */
static double power10(int64_t n) {
    return number_power(10.0, (double)n);
}

/**
 * Writes a whole number's digits.
 *
 * @param u    the number
 * @param out  receives them, up to 20
 * @return     how many
 */
static int32_t whole_digits(uint64_t u, char *out) {
    char    reversed[20];
    int32_t count = 0;
    do {
        reversed[count++] = (char)('0' + u % 10);
        u /= 10;
    } while (u);
    for (int32_t i = 0; i < count; i++) {
        out[i] = reversed[count - 1 - i];
    }
    return count;
}

/**
 * Adds one at the last of some decimal digits, carrying.
 *
 * @param out    the digits, changed in place
 * @param count  how many
 * @return       1 if the carry goes past the first (999 becomes 000), else 0
 */
static int round_up(char *out, int32_t count) {
    int32_t i = count - 1;
    for (; i >= 0 && out[i] == '9'; i--) {
        out[i] = '0';
    }
    if (i < 0) {
        return 1;
    }
    out[i]++;
    return 0;
}

/**
 * Writes a fraction's first decimals as fbc's C library's %.*f does: its
 * first 17 significant digits, then zeros, rounded half up to so many
 * places.
 *
 * @param frac    the fraction, 0 or more and below 1
 * @param places  how many decimals
 * @param out     receives them (places of them, up to FORMAT_DIGITS)
 * @return        1 if they rounded up to 1.000..., else 0
 */
static int fraction_digits(double frac, int32_t places, char *out) {
    int32_t shown = places < FORMAT_DIGITS ? places : FORMAT_DIGITS;
    memset(out, '0', (size_t)shown);
    if (frac == 0) {
        return 0;
    }

    /* Place the digits: the first is -e - 1 places after the point. */
    char    digits[17];
    int     e     = number_significant(frac, digits, 17);
    int32_t first = -e - 1;
    if (first < 0) {
        return 1; /* rounded to 17 digits it is 1 */
    }
    for (int32_t k = 0; k < 17 && first + k < shown; k++) {
        out[first + k] = digits[k];
    }

    /* Round at the last place: the digit after it says up or not. */
    int32_t next = places - first;
    if (next < 0 || next >= 17 || digits[next] < '5') {
        return 0;
    }
    return round_up(out, shown);
}

/**
 * Splits a number into its whole digits, decimals and sign, as fbc's
 * fb_hGetNumberParts does: the decimals to so many places without the
 * zeros at the end, and a carry from them lost, the sign '+' for a number
 * above 0. For a mask 0 is as a number above 0 is, its whole part empty
 * (fbc writes its whole part "0" and its sign as a NUL).
 *
 * @param number  the number
 * @param places  how many decimals
 * @param masked  true for a mask
 * @param n       receives fix, frac and sign
 * @return        1 if the decimals rounded up to 1
 */
static int split(double number, int32_t places, bool masked, format_number_t *n) {
    double whole = number_fix(number);
    double frac  = number - whole;
    bool   neg   = number < 0;
    int    carry = fraction_digits(frac < 0 ? -frac : frac, places, n->frac);
    n->len_frac  = places < FORMAT_DIGITS ? places : FORMAT_DIGITS;
    while (n->len_frac > 0 && n->frac[n->len_frac - 1] == '0') {
        n->len_frac--;
    }

    /* The whole digits: a ULONGINT's, as many as there can be here. */
    double   size = neg ? -whole : whole;
    uint64_t u    = size >= TWO_TO_64 ? UINT64_MAX : (uint64_t)size;
    if (u == 0 && (neg || number > 0 || masked)) {
        n->len_fix = 0;
        n->sign    = neg ? '-' : '+';
        return carry;
    }
    n->len_fix = whole_digits(u, n->fix);
    n->sign    = neg ? '-' : u > 0 ? '+' : 0;
    return carry;
}

/**
 * Splits a number too big for a ULONGINT's digits: its first 16
 * significant digits, as PRINT shows them, then zeros. fbc scales such a
 * number down by its C library's pow and writes the ULONGINT's digits,
 * some of them wrong (7e300 as 7000000000000210944...).
 *
 * @param value  the number, 1e19 or more from 0
 * @param n      receives fix and sign, no decimals
 */
static void split_big(double value, format_number_t *n) {
    char digits[16];
    int  e     = number_significant(value < 0 ? -value : value, digits, 16);
    n->sign    = value < 0 ? '-' : '+';
    n->len_fix = 0;
    for (int k = 0; k <= e && n->len_fix < FORMAT_DIGITS; k++) {
        n->fix[n->len_fix++] = k < 16 ? digits[k] : '0';
    }
    n->len_frac = 0;
}

/**
 * Rounds a number to a mask's decimals as fbc's hRound does: a half and
 * less of the last place is dropped, VBDOS' way (2.55 to 2.5), worked out
 * in steps of 10^-15 against the binary fraction's noise.
 *
 * @param value   the number
 * @param places  the mask's decimals
 * @return        the number rounded
 */
static double mask_round(double value, int32_t places) {
    double whole = number_fix(value);
    double frac  = value - whole;
    if (places == 0) {
        int64_t steps = (int64_t)(frac * 1e15);
        if (steps > 500000000000000LL) {
            return -number_floor(-value);
        }
        return steps < -500000000000000LL ? number_floor(value) : value;
    }

    double p10 = power10(places);
    if (frac == 0 || !number_is_finite(p10)) {
        return value;
    }
    double  scaled = frac * p10;
    double  kept   = number_fix(scaled);
    int64_t steps  = (int64_t)((scaled - kept) * (1e15 / p10));
    int64_t half   = (int64_t)(5e14 / p10);
    if (steps > half) {
        kept += 1.0;
    } else if (steps < -half) {
        kept -= 1.0;
    }
    return whole + kept / p10;
}

/**
 * Writes the exponent's digits and how the mask's places take them.
 *
 * @param mask  the mask
 * @param n     the number, its exp_value set
 */
static void exponent_text(const format_mask_t *mask, format_number_t *n) {
    int64_t e  = n->exp_value;
    n->len_exp = 0;
    if (e < 0) {
        n->exp[n->len_exp++] = '-';
    }
    n->len_exp += whole_digits(e < 0 ? (uint64_t)-e : (uint64_t)e, n->exp + n->len_exp);
    n->index_exp = n->exp_adjust = e < 0 ? 1 : 0;
    n->skip_exp                  = mask->digits_exp - (n->len_exp - n->exp_adjust);
}

/**
 * Scales a number for a mask with an exponent: as many whole digits as
 * the mask has places before the point, at most a ULONGINT's.
 *
 * @param value    the number
 * @param mask     the mask
 * @param nonzero  whether the number is other than 0
 * @param n        the number's parts, exp_value the number's digits before the point
 * @return         the number scaled
 */
static double scale_to_exponent(double value, const format_mask_t *mask, bool nonzero,
                                format_number_t *n) {
    if (nonzero) {
        n->exp_value -= mask->digits_fix;
    }
    if (n->exp_value != 0 && -n->exp_value <= 308) {
        value *= power10(-n->exp_value);
    } else if (n->exp_value != 0) {
        value *= number_power(5.0, (double)-n->exp_value); /* 10^-e would be infinite */
        value *= number_power(2.0, (double)-n->exp_value);
    }
    while (value >= TWO_TO_64) {
        value /= 10.0;
        n->exp_value++;
    }
    exponent_text(mask, n);
    return value;
}

/**
 * The power of ten of a ULONGINT's first digit, as fbc's fb_IntLog10_64.
 *
 * @param u  the number
 * @return   the power; -1 for 0
 */
static int32_t whole_log10(uint64_t u) {
    int32_t p = -1;
    for (; u; u /= 10) {
        p++;
    }
    return p;
}

/**
 * Drops a number with no exponent below 10^-(places+1) to 0, as fbc drops
 * one below 10^-places; one between is left to mask_round, which rounds
 * 0.009 to 0.01 with two places, where fbc gives 0.00.
 *
 * @param value  the number, below 1e19 from 0
 * @param mask   the mask
 * @param n      the number's parts, exp_value the number's digits before the point
 * @return       the number, or 0
 */
static double drop_small(double value, const format_mask_t *mask, format_number_t *n) {
    if (n->exp_value < 0 && -n->exp_value > mask->digits_frac) {
        value = 0.0;
    }
    n->exp_value = 0;
    return value;
}

/**
 * Splits a number into the parts a mask places, as fbc's fb_hProcessMask
 * prepares it: times 100 for "%", less the digits commas drop, scaled to
 * the exponent, rounded, then split.
 *
 * @param value  the number, finite
 * @param mask   the mask, a number's
 * @param n      receives the parts
 */
void format_number(double value, const format_mask_t *mask, format_number_t *n) {
    memset(n, 0, sizeof *n);
    value *= mask->percent ? 100.0 : 1.0;
    value /= power10(mask->digits_omit);

    /* value is 0.ddd times 10^exp_value. */
    bool nonzero = value != 0;
    n->exp_value = nonzero ? number_exponent(value < 0 ? -value : value) + 1 : 0;
    if (!mask->exponent && n->exp_value > FIX_MAX) {
        split_big(value, n);
        n->skip_fix = mask->digits_fix - n->len_fix;
        return;
    }
    value =
        mask->exponent ? scale_to_exponent(value, mask, nonzero, n) : drop_small(value, mask, n);
    value = mask_round(value, mask->digits_frac);

    /* Rounded up to one digit more than the places: one place on. */
    if (mask->exponent && whole_log10((uint64_t)(value < 0 ? -value : value)) == mask->digits_fix) {
        value /= 10.0;
        n->exp_value++;
        exponent_text(mask, n);
    }
    split(value, mask->digits_frac, true, n);
    n->skip_fix = mask->digits_fix - n->len_fix;
}

/**
 * Writes a number for FORMAT without a mask, as fbc's fb_hBuildDouble
 * does: its whole digits, then up to 11 decimals without the zeros at the
 * end, nothing before the point below 1 (.5). Where fbc loses the number
 * this writes it: one too big for a ULONGINT as split_big does (fbc: ""),
 * a fraction that rounds up carried (2.9999999999999 is 3, fbc: 2), one
 * that rounds to nothing 0 (1e-12, fbc: "").
 *
 * @param value  the number, finite
 * @param out    receives the text (FORMAT_DIGITS + 64 bytes)
 * @return       its length
 */
uint32_t format_general(double value, char *out) {
    format_number_t n;
    if (value >= TWO_TO_64 || value <= -TWO_TO_64) {
        split_big(value, &n);
    } else if (split(value, 11, false, &n)) {
        double whole = number_fix(value);
        split(whole + (value < 0 ? -1.0 : 1.0), 0, false, &n);
    }
    if (n.len_fix == 0 && n.len_frac == 0) {
        out[0] = '0';
        return 1;
    }

    /* The sign only if minus, the digits, the point only before decimals. */
    uint32_t length = 0;
    if (n.sign == '-') {
        out[length++] = '-';
    }
    memcpy(out + length, n.fix, (size_t)n.len_fix);
    length += (uint32_t)n.len_fix;
    if (n.len_frac) {
        out[length++] = '.';
        memcpy(out + length, n.frac, (size_t)n.len_frac);
        length += (uint32_t)n.len_frac;
    }
    return length;
}
