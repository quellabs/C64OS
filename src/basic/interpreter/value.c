/*
 * The interpreter's values (value.h).
 */
#include "basic/interpreter/value.h"

/**
 * A number, as a value.
 *
 * @param number  the number
 * @return        a cell holding it
 */
cell_t cell_number(double number) {
    cell_t c = { .tag = CELL_NUMBER, .number = number };
    return c;
}

/**
 * A whole number, as a value.
 *
 * @param kind   its type: TOK_INTEGER and the others
 * @param whole  the number; an unsigned one as its bits
 * @return       a cell holding it
 */
cell_t cell_whole(token_type_t kind, int64_t whole) {
    cell_t c = { .tag = CELL_NUMBER, .kind = kind, .whole = whole };
    return c;
}

/**
 * A string, as a value. The cell takes over the reference.
 *
 * @param string  the string, or NULL for ""
 * @return        a cell holding it
 */
cell_t cell_string(basic_string_t *string) {
    cell_t c = { .tag = CELL_STRING, .string = string };
    return c;
}

static void record_free(heap_t *heap, basic_record_t *record);

/**
 * Gives back what a cell owns, and leaves it holding the number 0.
 *
 * @param heap  the heap
 * @param cell  the cell
 */
void cell_clear(heap_t *heap, cell_t *cell) {
    if (cell->tag == CELL_STRING) {
        string_release(heap, cell->string);
    } else if (cell->tag == CELL_ARRAY) {
        array_free(heap, cell->array);
    } else if (cell->tag == CELL_RECORD) {
        record_free(heap, cell->record);
    }
    *cell = cell_number(0);
}

/**
 * Puts a value into a cell, giving back what the cell held. The cell takes
 * over the value.
 *
 * @param heap   the heap
 * @param dst    the cell
 * @param value  the value
 */
void cell_move(heap_t *heap, cell_t *dst, cell_t value) {
    cell_clear(heap, dst);
    *dst = value;
}

/**
 * A copy of a number or string value, with one more user of the string.
 *
 * @param cell  the cell to copy
 * @return      the copy
 */
cell_t cell_copy(const cell_t *cell) {
    if (cell->tag == CELL_STRING) {
        return cell_string(string_retain(cell->string));
    }
    return cell->tag == CELL_NUMBER ? *cell : cell_number(0);
}

/**
 * Makes a string from text.
 *
 * @param heap    the heap
 * @param text    the text; NULL with a length leaves it to be filled in
 * @param length  its length
 * @param line    the program line, for the error
 * @return        the string, with one user; NULL for ""
 */
basic_string_t *string_new(heap_t *heap, const char *text, uint64_t length, uint32_t line) {
    if (length == 0) {
        return NULL;
    }
    if (length > UINT32_MAX - 16) {
        basic_raise(heap->errors, BASIC_ERR_OUT_OF_MEMORY, line);
    }

    basic_string_t *s = heap_alloc(heap, sizeof(basic_string_t) + length + 1, line);
    s->refs           = 1;
    s->length         = (uint32_t)length;
    for (uint64_t i = 0; text && i < length; i++) {
        s->text[i] = text[i];
    }
    s->text[length] = '\0'; /* as fbc ends a string: s[LEN(s)] reads it */
    return s;
}

/**
 * Joins two strings.
 *
 * @param heap  the heap
 * @param a     the first
 * @param b     the second
 * @param line  the program line, for the error
 * @return      a new string, with one user
 */
basic_string_t *string_join(heap_t *heap, const basic_string_t *a, const basic_string_t *b,
                            uint32_t line) {
    uint32_t        la = string_length(a), lb = string_length(b);
    basic_string_t *s = string_new(heap, NULL, (uint64_t)la + lb, line);
    for (uint32_t i = 0; i < la; i++) {
        s->text[i] = a->text[i];
    }
    for (uint32_t i = 0; i < lb; i++) {
        s->text[la + i] = b->text[i];
    }
    return s;
}

/**
 * Counts one more user of a string.
 *
 * @param s  the string, or NULL
 * @return   s
 */
basic_string_t *string_retain(basic_string_t *s) {
    if (s) {
        s->refs++;
    }
    return s;
}

/**
 * Counts one user less of a string, freeing it after the last.
 *
 * @param heap  the heap
 * @param s     the string, or NULL
 */
void string_release(heap_t *heap, basic_string_t *s) {
    if (s && --s->refs == 0) {
        heap_free(heap, s);
    }
}

/**
 * A string's length.
 *
 * @param s  the string, or NULL
 * @return   its length in bytes
 */
uint32_t string_length(const basic_string_t *s) {
    return s ? s->length : 0;
}

/**
 * A string's text, not NUL-terminated.
 *
 * @param s  the string, or NULL
 * @return   its text
 */
const char *string_text(const basic_string_t *s) {
    return s ? s->text : "";
}

/**
 * Compares two strings byte by byte, as FreeBASIC does.
 *
 * @param a  the first
 * @param b  the second
 * @return   below 0, 0 or above 0 as a is before, equal to or after b
 */
int string_compare(const basic_string_t *a, const basic_string_t *b) {
    uint32_t    la = string_length(a), lb = string_length(b);
    const char *ta = string_text(a), *tb = string_text(b);
    for (uint32_t i = 0; i < la && i < lb; i++) {
        if (ta[i] != tb[i]) {
            return (uint8_t)ta[i] - (uint8_t)tb[i];
        }
    }
    return la < lb ? -1 : la > lb ? 1 : 0;
}

/**
 * Makes an array, every element 0 or "".
 *
 * @param heap        the heap
 * @param dimensions  how many it has, 1 to ARRAY_DIMENSIONS_MAX
 * @param lower       the lower bound of each
 * @param upper       the upper bound of each
 * @param line        the program line, for the error
 * @return            the array; raises WRONG NUMBER OF DIMENSIONS for too
 *                    many dimensions, ILLEGAL FUNCTION CALL for an upper
 *                    bound below the lower one, OUT OF MEMORY if it does
 *                    not fit
 */
basic_array_t *array_new(heap_t *heap, uint32_t dimensions, const int64_t *lower,
                         const int64_t *upper, uint32_t line) {
    if (dimensions == 0 || dimensions > ARRAY_DIMENSIONS_MAX) {
        basic_raise(heap->errors, BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, line);
    }

    /* The number of elements, which must fit the heap. */
    uint64_t count = 1;
    for (uint32_t i = 0; i < dimensions; i++) {
        if (upper[i] < lower[i]) {
            basic_raise(heap->errors, BASIC_ERR_ILLEGAL_FUNCTION_CALL, line);
        }
        uint64_t size = (uint64_t)(upper[i] - lower[i]) + 1;
        if (size > heap->size / sizeof(cell_t) || count * size > heap->size / sizeof(cell_t)) {
            basic_raise(heap->errors, BASIC_ERR_OUT_OF_MEMORY, line);
        }
        count *= size;
    }

    size_t         bytes = sizeof(basic_array_t) + count * sizeof(cell_t);
    basic_array_t *a     = heap_alloc_zero(heap, bytes, line);
    a->dimensions        = dimensions;
    a->count             = count;
    for (uint32_t i = 0; i < dimensions; i++) {
        a->lower[i] = lower[i];
        a->upper[i] = upper[i];
    }
    return a;
}

/**
 * Gives an array a new shape, keeping its elements in the order they are
 * stored in, as FreeBASIC's REDIM PRESERVE does: elements past the new end
 * are dropped, new ones are 0 or "".
 *
 * @param heap   the heap
 * @param old    the array; freed
 * @param shape  the new dimensions and bounds
 * @param line   the program line, for the error
 * @return       the new array
 */
basic_array_t *array_resize(heap_t *heap, basic_array_t *old, const basic_array_t *shape,
                            uint32_t line) {
    basic_array_t *a = array_new(heap, shape->dimensions, shape->lower, shape->upper, line);

    /* Move the elements that fit over; give back the others. */
    for (uint64_t i = 0; i < old->count; i++) {
        if (i < a->count) {
            a->cells[i] = old->cells[i];
        } else {
            cell_clear(heap, &old->cells[i]);
        }
    }
    heap_free(heap, old);
    return a;
}

/**
 * Gives back an array and what its elements hold.
 *
 * @param heap   the heap
 * @param array  the array, or NULL
 */
void array_free(heap_t *heap, basic_array_t *array) {
    if (!array) {
        return;
    }
    for (uint64_t i = 0; i < array->count; i++) {
        cell_clear(heap, &array->cells[i]);
    }
    heap_free(heap, array);
}

/**
 * Makes a record, every field 0, "" or an empty record. Array fields are
 * for the caller to make.
 *
 * @param heap   the heap
 * @param count  the number of fields
 * @param line   the program line, for the error
 * @return       the record; raises OUT OF MEMORY if it does not fit
 */
basic_record_t *record_new(heap_t *heap, uint32_t count, uint32_t line) {
    basic_record_t *r =
        heap_alloc_zero(heap, sizeof(basic_record_t) + count * sizeof(cell_t), line);
    r->count = count;
    return r;
}

/**
 * Gives back a record and what its fields hold.
 *
 * @param heap    the heap
 * @param record  the record
 */
static void record_free(heap_t *heap, basic_record_t *record) {
    for (uint32_t i = 0; i < record->count; i++) {
        cell_clear(heap, &record->cells[i]);
    }
    heap_free(heap, record);
}

/**
 * A copy of a value with all it holds: a record or an array copied cell
 * by cell, and what they hold in turn; a string or number as cell_copy.
 *
 * @param heap  the heap
 * @param cell  the cell to copy
 * @param line  the program line, for the error
 * @return      the copy, which the caller owns
 */
cell_t cell_clone(heap_t *heap, const cell_t *cell, uint32_t line) {
    cell_t copy = *cell;
    if (cell->tag == CELL_RECORD) {
        copy.record       = record_new(heap, cell->record->count, line);
        copy.record->type = cell->record->type;
        for (uint32_t i = 0; i < cell->record->count; i++) {
            copy.record->cells[i] = cell_clone(heap, &cell->record->cells[i], line);
        }
    } else if (cell->tag == CELL_ARRAY && cell->array) {
        const basic_array_t *a = cell->array;
        copy.array             = array_new(heap, a->dimensions, a->lower, a->upper, line);
        copy.array->fixed      = a->fixed;
        for (uint64_t i = 0; i < a->count; i++) {
            copy.array->cells[i] = cell_clone(heap, &a->cells[i], line);
        }
    } else {
        copy = cell_copy(cell);
    }
    return copy;
}
