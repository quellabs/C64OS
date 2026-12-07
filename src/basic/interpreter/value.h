/*
 * The interpreter's values: numbers, strings, arrays and records, and the
 * cells that hold them.
 *
 * A cell holds one value: a variable's, an array element's, or a result
 * being worked out. A cell of zeros is the number 0, and also the empty
 * string, so new variables need nothing but clearing. The tag says what
 * the cell owns, for giving it back: the type of a variable's value is
 * known from its symbol. A number says its type too: a whole number
 * (INTEGER and the others) is held as 64 bits, a DOUBLE or SINGLE as a
 * double; a cell of zeros is the DOUBLE 0, which reading a variable turns
 * into its type (numeric_value).
 *
 * Strings are immutable text in the heap with a count of their users, so
 * copying a string value only counts one more; NULL is "". An array lives
 * in the heap too, owned by one cell. A BYREF parameter's cell refers to
 * the cell it stands for, and so does an array parameter's.
 *
 * A record (a value of a TYPE) is a row of cells in the heap, one per
 * field, owned by one cell; copying it copies all of it, as in FreeBASIC.
 * A cell of zeros is an empty record too: the record is only made when a
 * field is first used (expression.c), so new variables and arrays of
 * records still need nothing but clearing.
 */
#ifndef SIXTYFOUR_BASIC_VALUE_H
#define SIXTYFOUR_BASIC_VALUE_H

#include <stdint.h>
#include "basic/ast/ast.h"
#include "basic/interpreter/heap.h"

#define ARRAY_DIMENSIONS_MAX 8 /* as in FreeBASIC */

typedef enum {
    CELL_NUMBER,
    CELL_STRING,
    CELL_ARRAY,
    CELL_REF,
    CELL_RECORD,
} cell_tag_t;

typedef struct {
    uint32_t refs; /* how many cells hold it */
    uint32_t length;
    char     text[]; /* length characters, then a NUL, as fbc ends its strings */
} basic_string_t;

typedef struct basic_array  basic_array_t;
typedef struct basic_record basic_record_t;
typedef struct cell         cell_t;

struct cell {
    cell_tag_t   tag;
    token_type_t kind; /* a number's type: TOK_INTEGER and the others (numeric.h);
                          TOK_NONE is a DOUBLE */

    union {
        double          number; /* a DOUBLE or SINGLE */
        int64_t         whole;  /* a whole number; an unsigned one as its bits */
        basic_string_t *string;
        basic_array_t  *array;
        basic_record_t *record;
        cell_t         *ref;
    };
};

struct basic_array {
    uint32_t dimensions;
    bool     fixed; /* its bounds never change: ERASE clears it, not frees it */
    int64_t  lower[ARRAY_DIMENSIONS_MAX];
    int64_t  upper[ARRAY_DIMENSIONS_MAX];
    uint64_t count; /* the number of elements */
    cell_t   cells[];
};

struct basic_record {
    uint32_t             count; /* the number of fields */
    const struct symbol *type;  /* its TYPE */
    cell_t               cells[];
};

cell_t          cell_number(double number);
cell_t          cell_whole(token_type_t kind, int64_t whole);
cell_t          cell_string(basic_string_t *string);
void            cell_clear(heap_t *heap, cell_t *cell);
void            cell_move(heap_t *heap, cell_t *dst, cell_t value);
cell_t          cell_copy(const cell_t *cell);
cell_t          cell_clone(heap_t *heap, const cell_t *cell, uint32_t line);
basic_string_t *string_new(heap_t *heap, const char *text, uint64_t length, uint32_t line);
basic_string_t *string_join(heap_t *heap, const basic_string_t *a, const basic_string_t *b,
                            uint32_t line);
basic_string_t *string_retain(basic_string_t *s);
void            string_release(heap_t *heap, basic_string_t *s);
uint32_t        string_length(const basic_string_t *s);
const char     *string_text(const basic_string_t *s);
int             string_compare(const basic_string_t *a, const basic_string_t *b);
basic_array_t  *array_new(heap_t *heap, uint32_t dimensions, const int64_t *lower,
                          const int64_t *upper, uint32_t line);
basic_array_t  *array_resize(heap_t *heap, basic_array_t *old, const basic_array_t *shape,
                             uint32_t line);
void            array_free(heap_t *heap, basic_array_t *array);
basic_record_t *record_new(heap_t *heap, uint32_t count, uint32_t line);

#endif
