/*
 * FreeBASIC's numeric types (docs/basic.md, "Types"): which type a value
 * of an operator or built-in function has, from its operands' types. The
 * semantic analysis uses it to choose among overloads, the interpreter to
 * work out values, so both see the types fbc sees (64-bit fbc).
 *
 * A type is its keyword: TOK_INTEGER, TOK_UBYTE, TOK_DOUBLE and the
 * others; TOK_NONE stands for DOUBLE. As in fbc, an operator works on
 * INTEGER or UINTEGER at least (a BYTE is made an INTEGER first), and on
 * a DOUBLE when either operand is one (ast-node-bop.bas, astNewBOP).
 *
 * A BOOLEAN is a whole number of its own, -1 for true and 0 for false:
 * next to a number it is an INTEGER, and only the bitwise operators, "=",
 * "<>", ANDALSO and ORELSE take it (numeric_boolean_operator); on two
 * BOOLEANs they give a BOOLEAN.
 */
#ifndef SIXTYFOUR_BASIC_NUMERIC_H
#define SIXTYFOUR_BASIC_NUMERIC_H

#include <stdbool.h>
#include <stdint.h>
#include "basic/token.h"

bool         numeric_whole(token_type_t type);
bool         numeric_unsigned(token_type_t type);
uint32_t     numeric_bits(token_type_t type);
token_type_t numeric_promoted(token_type_t type);
token_type_t numeric_higher(token_type_t a, token_type_t b);
token_type_t numeric_operands(token_type_t op, token_type_t a, token_type_t b);
bool         numeric_boolean_operator(token_type_t op);
token_type_t numeric_binary(token_type_t op, token_type_t a, token_type_t b);
token_type_t numeric_unary(token_type_t op, token_type_t type);
token_type_t numeric_builtin(token_type_t function, token_type_t arg);
token_type_t numeric_signedness(token_type_t type, bool is_unsigned);
token_type_t numeric_sized(double bits, bool is_unsigned);
int64_t      numeric_wrap(int64_t x, token_type_t type);
double       numeric_whole_double(int64_t x, token_type_t type);
double       numeric_single(double x);
uint32_t     numeric_bytes(token_type_t type);

#endif
