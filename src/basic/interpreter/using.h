/*
 * PRINT USING's formats (docs/basic.md, "The screen"), as FreeBASIC's
 * run-time library reads them (rtlib/io_printusg.c): a format string is
 * text, with fields that the values after USING fill in turn:
 *   #, . , + - $$ ** **$ ^^^^   a number's field
 *   & ! \  \                    a string's field (& also takes a number)
 *   _x                          the character x itself
 * The format is read on from where the last value left it, and from its
 * start again once used up.
 */
#ifndef SIXTYFOUR_BASIC_USING_H
#define SIXTYFOUR_BASIC_USING_H

#include <stdbool.h>
#include <stdint.h>

#define USING_NUMBER_MAX 2048 /* the room a number's text may take */

/* A format being read: its text, and where the next value's field is. */
typedef struct {
    const char *text;
    uint32_t    length;
    uint32_t    pos;
} using_format_t;

/* A number to format: digits * 10^exp, with USING_* flags. */
typedef struct {
    uint64_t digits;
    int32_t  exp;
    uint32_t flags;
} using_value_t;

/* What a string's field takes from the string. */
typedef enum {
    USING_NONE,  /* no string field is next: nothing */
    USING_FIRST, /* !: its first character, or a space */
    USING_ALL,   /* &: all of it */
    USING_FIELD, /* \  \: so many characters, padded with spaces */
} using_string_t;

using_value_t  using_double(double x, bool single);
using_value_t  using_whole(int64_t x, bool is_unsigned);
using_value_t  using_boolean(bool x);
uint32_t       using_literal(using_format_t *u, char *out, uint32_t room);
using_string_t using_string(using_format_t *u, uint32_t *width);
uint32_t       using_number(using_format_t *u, using_value_t v, char *out);

#endif
