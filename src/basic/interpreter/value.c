/*
 * The interpreter's values (value.h): numbers and strings. Records, and
 * the memory values live in, are memory.c's.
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
