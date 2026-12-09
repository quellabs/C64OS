/*
 * FORMAT, the function FreeBASIC's string.bi declares: a number written
 * by a mask. format.c reads the mask, as fbc's fb_hProcessMask does in two
 * passes: the first finds out what it asks for (format_mask_t), the second
 * writes the text. format_number.c splits a number into the digits the
 * second pass places, and writes one without a mask.
 */

#ifndef SIXTYFOUR_BASIC_FORMAT_H
#define SIXTYFOUR_BASIC_FORMAT_H

#include <stdbool.h>
#include <stdint.h>

/* The most digits a part of a number has: a DOUBLE's 309 whole ones with
 * fbc's 19 more, or as many decimals as can be other than 0 (1074 + 17
 * would be the exact value's, but %f shows only 17 significant ones). */
#define FORMAT_DIGITS 400

typedef enum {
    MASK_UNKNOWN,
    MASK_NUMBER,
    MASK_DATETIME,
} mask_kind_t;

/* What a mask asks for, as the first pass finds it (fbc's FormatMaskInfo). */
typedef struct {
    mask_kind_t kind;
    bool        decimal_point; /* a "." */
    bool        thousands;     /* a "," between digits */
    bool        percent;       /* a "%": the number times 100 */
    bool        exponent;      /* "E+" or "E-" and so on */
    bool        exponent_plus; /* "E+": a plus sign before a positive exponent */
    bool        sign;          /* a "+" or "-" says where the sign goes */
    bool        sign_plus;     /* that it is a "+": a plus sign too */
    bool        ampm;          /* "AM/PM", "A/P", "t" or "tt": a 12-hour clock */
    int32_t     digits_fix;    /* the digit places before the point */
    int32_t     digits_frac;   /* after it */
    int32_t     digits_omit;   /* digits dropped by commas: 3 for "0,." */
    int32_t     digits_exp;    /* the exponent's digit places */
} format_mask_t;

/* A number in the parts the second pass places. */
typedef struct {
    char    fix[FORMAT_DIGITS + 32];
    int32_t len_fix;
    int32_t index_fix; /* how many are placed */
    int32_t skip_fix;  /* places left before the first digit; below 0, digits too many */
    char    frac[FORMAT_DIGITS];
    int32_t len_frac;
    int32_t index_frac;
    char    exp[16];
    int32_t len_exp;
    int32_t index_exp;
    int32_t exp_adjust; /* 1 if exp starts with a minus sign */
    int32_t skip_exp;
    int64_t exp_value;
    char    sign; /* '+' or '-'; 0 when there is no number */
} format_number_t;

void     format_number(double value, const format_mask_t *mask, format_number_t *n);
uint32_t format_general(double value, char *out);

#endif
