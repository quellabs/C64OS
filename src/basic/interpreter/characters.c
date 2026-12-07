/*
 * The characters of a string, s[i] (runtime.h): read and written as
 * UBYTEs, as fbc's string indexing gives them (cStrIdxOrMemberDeref).
 *
 * The index counts from 0. fbc does not check it: past the end it reads
 * and writes whatever memory is there. Here a STRING's characters run
 * from 0 to its length less one, and a STRING * n's or ZSTRING * n's from
 * 0 to n - 1, those past the text it holds being NULs. Just past them is
 * the NUL that ends the text, as in fbc: it may be read and written,
 * which changes no length (an empty STRING has none, nor has a ZSTRING *
 * n: it reads 0 and takes nothing, where fbc fails).
 * Any other index is OUT OF BOUNDS ARRAY ACCESS.
 */
#include "basic/interpreter/runtime.h"

/**
 * Finds the character s[i] stands for: the string's place and the index,
 * each worked out once. The string must be a place: a variable, an
 * element or a field (check_types).
 *
 * @param in    the interpreter
 * @param node  the INDEX
 * @return      the character's place
 */
char_place_t char_place(interp_t *in, const ast_node_t *node) {
    char_place_t at = { .line = node->line };
    at.place        = target_place(in, node->a);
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
static int64_t room(interp_t *in, const char_place_t *at, uint64_t length) {
    int64_t limit = at->width ? (int64_t)at->width : (int64_t)length;
    if (at->index < 0 || at->index > limit) {
        interp_raise(in, BASIC_ERR_OUT_OF_BOUNDS_ARRAY_ACCESS, at->line);
    }
    return limit;
}

/**
 * Reads a character of a string's value, as a UBYTE: 0 past its text.
 *
 * @param in      the interpreter
 * @param string  the string (NULL for "")
 * @param at      the character; its place is not used
 * @return        its code
 */
static cell_t char_of(interp_t *in, const basic_string_t *string, const char_place_t *at) {
    uint32_t length = string_length(string);
    int64_t  limit  = room(in, at, length);
    bool     held   = at->index < length || (string && at->index == limit && limit == length);
    return cell_whole(TOK_UBYTE, held ? (uint8_t)string->text[at->index] : 0);
}

/**
 * Where a character of a string in memory is: in a STRING's text, the NUL
 * after it included; in a STRING * n's n characters, its NUL included; in
 * a ZSTRING * n's n bytes; in the bytes a ZSTRING PTR points to, any of
 * them the program owns (pointer_check).
 *
 * @param in  the interpreter
 * @param at  the character
 * @return    its address; NULL for none there (an empty STRING's NUL, a
 *            ZSTRING * n's past its n bytes)
 */
static uint8_t *char_address(interp_t *in, const char_place_t *at) {
    if (!at->width && (at->place.sym->flags & SYM_ZSTRING)) {
        uint64_t address = (uint64_t)(uintptr_t)at->place.at + (uint64_t)at->index;
        pointer_check(in, address, 1, at->line);
        return (uint8_t *)(uintptr_t)address;
    }
    if (at->width) {
        room(in, at, 0);
        bool past = (at->place.sym->flags & SYM_ZSTRING) && at->index == at->width;
        return past ? NULL : at->place.at + at->index;
    }
    const fb_string_t *d = descriptor_at(in->heap, at->place.at);
    room(in, at, (uint64_t)d->length);
    return d->data ? (uint8_t *)d->data + at->index : NULL;
}

/**
 * Reads the character at a place.
 *
 * @param in  the interpreter
 * @param at  the character
 * @return    its code, a UBYTE
 */
cell_t char_read(interp_t *in, const char_place_t *at) {
    const uint8_t *c = char_address(in, at);
    return cell_whole(TOK_UBYTE, c ? *c : 0);
}

/**
 * Writes a character of a string: the number fitted to a UBYTE, as fbc
 * puts a value into one. Written over the NUL after a STRING's text, it
 * changes no length.
 *
 * @param in     the interpreter
 * @param at     the character
 * @param value  the number, which this takes over
 */
void char_write(interp_t *in, const char_place_t *at, cell_t value) {
    uint8_t *c = char_address(in, at);
    if (c) {
        *c = (uint8_t)numeric_value(value, TOK_UBYTE).whole;
    }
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
