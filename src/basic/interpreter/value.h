/*
 * The interpreter's values, and the memory that holds them.
 *
 * Every variable, array element and field lives in memory, as fbc lays
 * it out on a 64-bit machine (the layout pass, visitors/layout.c): a
 * number in its type's bytes, a BOOLEAN in one byte (0 or 1), a STRING as
 * fbc's descriptor (fb_string_t) of text in the heap, a STRING * n as its
 * n characters and a NUL, a ZSTRING * n as its n bytes, a record as its
 * fields one after the other, and an array as fbc's descriptor
 * (fb_array_t) of its elements in the heap; but a fixed array that is a
 * field holds its elements in the record itself. Memory of zeros is 0,
 * "", an array not sized yet, and a record whose fields are so; a record
 * of a TYPE with RTTI starts with the address of its TYPE's table of
 * virtual procedures, as fbc's (memory_tables).
 *
 * A place is where a value lives: its address, and the symbol whose type
 * it is of (a variable's, an array's for its elements, a field's, or a
 * TYPE's for a whole record).
 *
 * A cell holds a value being worked out: a number, a string or a record.
 * A number says its type: a whole number (INTEGER and the others) is held
 * as 64 bits, a DOUBLE or SINGLE as a double; a cell of zeros is the
 * DOUBLE 0. A string is immutable text in the heap with a count of its
 * users, so copying a string value only counts one more; NULL is "". A
 * record is a block of the heap with its TYPE and its bytes, owned by one
 * cell; what its fields hold (strings, arrays) is the record's own, as a
 * variable's is.
 */
#ifndef SIXTYFOUR_BASIC_VALUE_H
#define SIXTYFOUR_BASIC_VALUE_H

#include <stdbool.h>
#include <stdint.h>
#include "basic/ast/ast.h"
#include "basic/interpreter/heap.h"

#define ARRAY_DIMENSIONS_MAX 8 /* as in FreeBASIC */

typedef enum {
    CELL_NUMBER,
    CELL_STRING,
    CELL_RECORD,
} cell_tag_t;

typedef struct {
    uint32_t refs; /* how many cells hold it */
    uint32_t length;
    char     text[]; /* length characters, then a NUL, as fbc ends its strings */
} basic_string_t;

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
        basic_record_t *record;
    };
};

/* A record as a value. */
struct basic_record {
    const struct symbol *type; /* its TYPE */
    uint64_t             pad;  /* the bytes start 16-byte aligned, as the heap's blocks */
    uint8_t              bytes[];
};

/* fbc's descriptor of a STRING (FBSTRING): what a STRING variable holds. */
typedef struct {
    char   *data;   /* the text, a NUL after it; NULL for "" */
    int64_t length; /* its length */
    int64_t size;   /* the bytes data has room for */
} fb_string_t;

/* One dimension of an array, in fbc's descriptor (FBARRAYDIM). */
typedef struct {
    int64_t elements; /* how many indexes it has */
    int64_t lower;
    int64_t upper;
} fb_dimension_t;

/* fbc's descriptor of an array (FBARRAY): what an array variable holds. */
typedef struct {
    uint8_t       *data; /* where the element whose indexes are all 0 would be */
    uint8_t       *ptr;  /* the elements, the last index counting fastest; NULL if none */
    int64_t        size; /* their bytes */
    int64_t        element_len;
    int64_t        dimensions; /* 0 while it has no elements */
    int64_t        flags;      /* how many dimensions it has room for, and FB_ARRAY_FIXED */
    fb_dimension_t dims[];
} fb_array_t;

/* Where a value lives: its address and its type. */
typedef struct {
    uint8_t        *at;
    const symbol_t *sym;   /* the variable, the array (for an element), the field, or the
                              TYPE of a whole record */
    bool            array; /* at is a whole array: its descriptor, or a fixed array field's
                              elements */
} place_t;

/* The dimensions and bounds of an array to make. */
typedef struct {
    uint32_t dimensions;
    int64_t  lower[ARRAY_DIMENSIONS_MAX];
    int64_t  upper[ARRAY_DIMENSIONS_MAX];
} array_shape_t;

#define FB_ARRAY_ROOM 0x0F /* flags: how many dimensions the descriptor has room for */
#define FB_ARRAY_FIXED \
    0x20 /* flags: its bounds never change (fbc's FBARRAY_FLAGS_FIXED_LEN):
                               ERASE clears it, not frees it */

cell_t          cell_number(double number);
cell_t          cell_whole(token_type_t kind, int64_t whole);
cell_t          cell_string(basic_string_t *string);
cell_t          cell_copy(const cell_t *cell);
basic_string_t *string_new(heap_t *heap, const char *text, uint64_t length, uint32_t line);
basic_string_t *string_join(heap_t *heap, const basic_string_t *a, const basic_string_t *b,
                            uint32_t line);
basic_string_t *string_retain(basic_string_t *s);
void            string_release(heap_t *heap, basic_string_t *s);
uint32_t        string_length(const basic_string_t *s);
const char     *string_text(const basic_string_t *s);
int             string_compare(const basic_string_t *a, const basic_string_t *b);

#endif
