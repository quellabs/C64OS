/*
 * The signatures of BASIC's built-in functions and command statements
 * (docs/basic.md, the tables of functions and statements): how many
 * arguments each takes, of which types, and what a function gives. The
 * semantic analysis checks calls against them; what they do is the
 * interpreter's (interpreter/functions.c and commands.c).
 *
 * Argument types are written one letter per argument:
 *   D  a number           S  a string           X  either
 *   A  a whole array, written as its name: UBOUND(scores)
 *   V  a numeric variable, which the statement fills (SCREENINFO w, h)
 */
#ifndef SIXTYFOUR_BASIC_BUILTINS_H
#define SIXTYFOUR_BASIC_BUILTINS_H

#include <stdint.h>
#include "basic/ast/ast.h"

/* Builtin flags. */
enum {
    BUILTIN_OPTIONAL_FIRST = 1 << 0, /* with fewer arguments, the first is the one left out */
    BUILTIN_OMIT           = 1 << 1, /* arguments may be left empty: COLOR , 2 */
};

typedef struct {
    token_type_t keyword;
    basic_type_t result; /* TYPE_NONE for a statement */
    uint8_t      min;    /* the fewest arguments */
    uint8_t      max;    /* the most; args has this many letters */
    const char  *args;
    uint8_t      flags;
} builtin_t;

const builtin_t *builtin_function(token_type_t keyword);
const builtin_t *builtin_command(token_type_t keyword);

#endif
