/*
 * The characters of a string, s[i] (runtime.h): read and written as
 * UBYTEs, as fbc's string indexing gives them (cStrIdxOrMemberDeref).
 *
 * The index counts from 0. fbc does not check it: past the end it reads
 * and writes whatever memory is there. Here a STRING's characters run
 * from 0 to its length less one, and a STRING * n's or ZSTRING * n's from
 * 0 to n - 1, those past the text it holds being NULs (writing one there
 * fills the gap with NULs). Just past them is the NUL that ends the text,
 * as in fbc: it may be read and written, which changes no length (an
 * empty STRING has none: it reads 0 and takes nothing, where fbc fails).
 * Any other index is OUT OF BOUNDS ARRAY ACCESS.
 */
#include "basic/interpreter/runtime.h"

/**
 * Finds the character s[i] stands for: the string's cell and the index,
 * each worked out once. The string must be a place: a variable, an
 * element or a field (check_types).
 *
 * @param in    the interpreter
 * @param node  the INDEX
 * @return      the character's place
 */
char_place_t char_place(interp_t *in, const ast_node_t *node) {
    char_place_t at = { .line = node->line };
    at.cell         = target_cell(in, node->a);
    at.width        = node->a->symbol->width;
    at.index        = eval_integer(in, node->b);
    return at;
}

/**
 * Checks that a character's index is within the string, or just past its
 * end.
 *
 * @param in      the interpreter
 * @param at      the character
 * @param length  how long the string's text is
 * @return        how many characters the string has room for: its
 *                length, or n for a STRING * n or ZSTRING * n
 */
static int64_t room(interp_t *in, const char_place_t *at, uint32_t length) {
    int64_t limit = at->width ? (int64_t)at->width : (int64_t)length;
    if (at->index < 0 || at->index > limit) {
        interp_raise(in, BASIC_ERR_OUT_OF_BOUNDS_ARRAY_ACCESS, at->line);
    }
    return limit;
}

/**
 * Reads a character of a string, as a UBYTE: 0 past its text.
 *
 * @param in      the interpreter
 * @param string  the string (NULL for "")
 * @param at      the character; its cell is not used
 * @return        its code
 */
static cell_t char_of(interp_t *in, const basic_string_t *string, const char_place_t *at) {
    uint32_t length = string_length(string);
    int64_t  limit  = room(in, at, length);
    bool     held   = at->index < length || (string && at->index == limit && limit == length);
    return cell_whole(TOK_UBYTE, held ? (uint8_t)string->text[at->index] : 0);
}

/**
 * Reads the character at a place.
 *
 * @param in  the interpreter
 * @param at  the character
 * @return    its code, a UBYTE
 */
cell_t char_read(interp_t *in, const char_place_t *at) {
    return char_of(in, at->cell->string, at);
}

/**
 * Makes a string's text its cell's own, at least so long, before one of
 * its characters is written: another cell may share it, and a STRING * n
 * may hold less text than the character's place (NULs fill the gap). The
 * NUL after the text, as written, goes with it.
 *
 * @param in      the interpreter
 * @param at      the character
 * @param length  how long the text must be
 * @return        the string, its own
 */
static basic_string_t *own_text(interp_t *in, const char_place_t *at, uint32_t length) {
    basic_string_t *old = at->cell->string;
    uint32_t        had = string_length(old);
    if (old && old->refs == 1 && had >= length) {
        return old;
    }
    uint32_t        size = had > length ? had : length;
    basic_string_t *text = string_new(in->heap, NULL, size, at->line);
    for (uint32_t i = 0; i <= size; i++) {
        text->text[i] = old && i <= had ? old->text[i] : '\0';
    }
    cell_move(in->heap, at->cell, cell_string(text));
    return text;
}

/**
 * Writes a character of a string: the number fitted to a UBYTE, as fbc
 * puts a value into one.
 *
 * @param in     the interpreter
 * @param at     the character
 * @param value  the number, which this takes over
 */
void char_write(interp_t *in, const char_place_t *at, cell_t value) {
    int64_t limit = room(in, at, string_length(at->cell->string));
    if (limit == 0) {
        return; /* an empty STRING's NUL */
    }
    uint32_t        length = (uint32_t)(at->index < limit ? at->index + 1 : limit);
    basic_string_t *text   = own_text(in, at, length);
    text->text[at->index]  = (char)numeric_value(value, TOK_UBYTE).whole;
}

/**
 * Works out s[i] where a value is wanted: the character of a variable's,
 * element's or field's string, or of any other string's value: the one
 * IIF picks, or one in parentheses, ("ab")[1].
 *
 * @param in    the interpreter
 * @param node  the INDEX
 * @return      its code, a UBYTE
 */
cell_t eval_index(interp_t *in, const ast_node_t *node) {
    bool place = node->a->kind == AST_NAME || node->a->kind == AST_MEMBER;
    if (place) {
        char_place_t at = char_place(in, node);
        return char_read(in, &at);
    }
    cell_t       string = eval(in, node->a);
    char_place_t at     = { .line = node->line, .index = eval_integer(in, node->b) };
    cell_t       code   = char_of(in, string.string, &at);
    cell_clear(in->heap, &string);
    return code;
}
