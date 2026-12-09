/*
 * Numbers for the interpreter: the mathematical functions, rounding, and
 * turning numbers into text and back.
 *
 * BASIC has no C library, so the functions are built on the x87 FPU's
 * own instructions (fsin, fyl2x, f2xm1 and so on), worked out in its 80-bit
 * long double and rounded to double at the end.
 *
 * Numbers are shown as fbc's PRINT shows them, its C library's %.16g:
 * up to 16 significant digits, 0.5, 1234567, 1e+020, 1e-005
 * (docs/basic.md, "Built-in functions").
 */
#ifndef SIXTYFOUR_BASIC_NUMBER_H
#define SIXTYFOUR_BASIC_NUMBER_H

#include <stdbool.h>
#include <stdint.h>
#include "basic/errors.h"
#include "basic/token.h"

#define NUMBER_TEXT_MAX 24 /* the longest text number_format makes, "-1.234567890123456e-308" */

bool     number_is_finite(double x);
double   number_round(double x);
double   number_floor(double x);
double   number_fix(double x);
double   number_sqrt(double x);
double   number_sin(double x);
double   number_cos(double x);
double   number_tan(double x);
double   number_atn(double x);
double   number_asin(double x);
double   number_acos(double x);
double   number_exp(double x);
double   number_log(double x);
double   number_power(double x, double y);
int      number_significant(double x, char *digits, uint32_t want);
int      number_exponent(double x);
uint32_t number_format(double x, char *out);
uint32_t number_format_single(double x, char *out);
int      number_scan(const char *text, uint32_t length, basic_error_t *errors, uint32_t line,
                     token_t *t);
double   number_val(const char *text, uint32_t length);
uint64_t number_val_longint(const char *text, uint32_t length);
int32_t  number_val_long(const char *text, uint32_t length);
uint32_t number_val_ulong(const char *text, uint32_t length);

#endif
