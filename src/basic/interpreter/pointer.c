/*
 * Pointers (runtime.h): addresses, what they point to, and their
 * arithmetic, as fbc has them on a 64-bit machine.
 *
 * A pointer is the address of memory, a UINTEGER. Every read or write
 * through one is checked first: what it reaches must be memory the
 * program owns, in use (heap_owns): its variables, the text of its
 * strings, the elements of its arrays. An address of 0 is NULL POINTER
 * ACCESS, as fbc's -exx says; any other outside such memory, or memory
 * given back since (a variable of a call that has returned, an array
 * REDIM moved), ILLEGAL ADDRESS. fbc checks none of it: there the result
 * is undefined.
 */
#include "basic/interpreter/runtime.h"
#include "lib/lib.h"

/**
 * Checks that a pointer may reach some bytes, raising the error if not.
 *
 * @param in       the interpreter
 * @param address  the address
 * @param size     how many bytes
 * @param line     the program line, for the error
 */
void pointer_check(interp_t *in, uint64_t address, uint64_t size, uint32_t line) {
    if (address == 0) {
        interp_raise(in, BASIC_ERR_NULL_POINTER_ACCESS, line);
    }
    if (!heap_owns(in->heap, (const void *)(uintptr_t)address, size)
        && !graphics_holds(in, address, size)) {
        interp_raise(in, BASIC_ERR_ILLEGAL_ADDRESS, line);
    }
}

/**
 * The place a DEREF stands for: what its pointer points to, checked.
 *
 * @param in    the interpreter
 * @param node  the DEREF
 * @return      the place, of the type pointed to
 */
place_t pointer_place(interp_t *in, const ast_node_t *node) {
    cell_t   pointer = eval(in, node->a);
    uint64_t address = (uint64_t)numeric_value(pointer, TOK_UINTEGER).whole;
    uint64_t size    = node->symbol->size;

    /* PEEK and POKE with a type reach what they do without one. */
    uint8_t *peeked = (node->flags & AST_PEEKED) ? pointer_peeked(in, address, size) : NULL;
    if (peeked) {
        return place_at(peeked, node->symbol);
    }
    pointer_check(in, address, size, node->line);
    return place_at((uint8_t *)(uintptr_t)address, node->symbol);
}

/**
 * The memory PEEK and POKE reach at an address: the program's own, as a
 * pointer reaches it (pointer_check), or the BASIC area and screen
 * memory, which the machine finds (the tests' machine keeps them
 * elsewhere).
 *
 * @param in       the interpreter
 * @param address  the address
 * @param size     how many bytes
 * @return         where they are, or NULL if they cannot be reached
 */
uint8_t *pointer_peeked(interp_t *in, uint64_t address, uint64_t size) {
    if (address == 0) {
        return NULL;
    }
    if (heap_owns(in->heap, (const void *)(uintptr_t)address, size)
        || graphics_holds(in, address, size)) {
        return (uint8_t *)(uintptr_t)address;
    }
    return in->io->memory(in->io, address, size);
}

/**
 * The address of what a pointer points to, or of a field of it, worked
 * out without reaching the memory, which need not be the program's: @*p
 * is p, @p->x p plus x's offset (fbc's OFFSETOF takes it of a pointer
 * of 0).
 *
 * @param in       the interpreter
 * @param node     the place
 * @param address  gets the address
 * @return         true for a DEREF or a field (no array's) of one; false
 *                 for a place of another kind
 */
static bool unreached(interp_t *in, const ast_node_t *node, uint64_t *address) {
    if (node->kind == AST_DEREF) {
        *address = (uint64_t)numeric_value(eval(in, node->a), TOK_UINTEGER).whole;
        return true;
    }
    bool field = node->kind == AST_MEMBER && node->symbol->kind == SYM_VARIABLE
                 && !symbols_is_method(node->symbol) && !node->a;
    if (!field || !unreached(in, node->b, address)) {
        return false;
    }
    *address += node->symbol->offset;
    return true;
}

/**
 * The address of the text of a string that is no place's, given to a
 * ZSTRING PTR parameter (AST_TEXT): of a copy in a STRING of its own, as
 * fbc copies it into a temporary STRING; 0 for an empty one, which has
 * no text.
 *
 * @param in    the interpreter
 * @param node  the ADDRESS, its symbol the STRING
 * @return      the address, a UINTEGER
 */
static cell_t text_address(interp_t *in, const ast_node_t *node) {
    place_t copy = variable_place(in, node->symbol);
    place_write(in, copy, eval(in, node->a), node->line);
    const fb_string_t *d = descriptor_at(in->heap, copy.at);
    return cell_whole(TOK_UINTEGER, (int64_t)(uintptr_t)d->data);
}

/**
 * Works out @x, VARPTR(x), STRPTR(s), SADD(s) or PROCPTR(f): the address
 * of a place, or of a string's text (0 for an empty STRING, which has
 * none); of a SUB or FUNCTION, its symbol's, which only a procedure
 * pointer uses (procedure_at), 0 for an ABSTRACT member procedure, which
 * has none (fbc's null pointer). A literal's place (literal_place) gets
 * its text again first, whatever was written through a pointer to it.
 *
 * @param in    the interpreter
 * @param node  the ADDRESS
 * @return      the address, a UINTEGER
 */
cell_t pointer_address(interp_t *in, const ast_node_t *node) {
    const symbol_t *target = node->target;
    if (target->kind == SYM_SUB || target->kind == SYM_FUNCTION) {
        const symbol_t *proc     = target->paired ? target->paired : target;
        bool            abstract = proc->flags & SYM_ABSTRACT;
        return cell_whole(TOK_UINTEGER, abstract ? 0 : (int64_t)(uintptr_t)target); /* @f */
    }
    if (node->flags & AST_TEXT) {
        return text_address(in, node);
    }
    uint64_t address;
    if (node->op != TOK_STRPTR && unreached(in, node->a, &address)) {
        return cell_whole(TOK_UINTEGER, (int64_t)address);
    }
    place_t        p  = target_place(in, node->a);
    const uint8_t *at = p.at;
    if (p.sym->flags & SYM_LITERAL) {
        memcpy(p.at, p.sym->node->text, p.sym->node->length); /* @"hi": its text */
    }
    if (node->op == TOK_STRPTR && !p.sym->width && !(p.sym->flags & SYM_ZSTRING)) {
        at = (const uint8_t *)descriptor_at(in->heap, p.at)->data;
    }
    return cell_whole(TOK_UINTEGER, (int64_t)(uintptr_t)at);
}

/**
 * Works out an operator with a pointer among its operands that is not a
 * comparison (check_types allows "+" and "-", pointer_binary): a pointer
 * moved by a count of what it points to, or the count between two.
 *
 * @param in    the interpreter
 * @param node  the BINARY
 * @return      the value: a pointer, a UINTEGER; or the count, an INTEGER
 */
cell_t pointer_arithmetic(interp_t *in, const ast_node_t *node) {
    const symbol_t *target = node->a->target ? node->a->target : node->b->target;
    uint64_t        size   = target->size;
    if (node->a->target && node->b->target) {
        cell_t  a    = eval(in, node->a);
        cell_t  b    = eval(in, node->b);
        int64_t gone = (int64_t)((uint64_t)a.whole - (uint64_t)b.whole);
        return cell_whole(TOK_INTEGER, gone / (int64_t)size);
    }

    /* The pointer, and the count it moves by, as fbc's left to right. */
    bool     left    = node->a->target != NULL;
    int64_t  first   = left ? 0 : eval_integer(in, node->a);
    cell_t   pointer = eval(in, left ? node->a : node->b);
    int64_t  count   = left ? eval_integer(in, node->b) : first;
    uint64_t moved   = (uint64_t)count * size;
    uint64_t address = (uint64_t)pointer.whole;
    address          = node->op == TOK_MINUS ? address - moved : address + moved;
    return cell_whole(TOK_UINTEGER, (int64_t)address);
}

/**
 * How many bytes come before the first NUL.
 *
 * @param text  the bytes
 * @param most  how many there are
 * @return      the NUL's place, or most if there is none
 */
static size_t nul_at(const uint8_t *text, size_t most) {
    size_t i = 0;
    while (i < most && text[i] != 0) {
        i++;
    }
    return i;
}

/**
 * Reads a ZSTRING a pointer points to: its characters up to the first
 * NUL, which must lie in the same memory.
 *
 * @param in    the interpreter
 * @param at    where it starts, checked for one byte
 * @param line  the program line, for errors
 * @return      the string
 */
cell_t zstring_read(interp_t *in, const uint8_t *at, uint32_t line) {
    size_t room = 0;
    heap_room(in->heap, at, &room);
    size_t length = nul_at(at, room);
    if (length == room) {
        interp_raise(in, BASIC_ERR_ILLEGAL_ADDRESS, line); /* no NUL in its memory */
    }
    return cell_string(string_new(in->heap, (const char *)at, length, line));
}

/**
 * Writes a string where a ZSTRING pointer points: its characters up to the
 * first NUL, then a NUL, as fbc's fb_StrAssign does, all of which must lie
 * in the same memory.
 *
 * @param in    the interpreter
 * @param at    where it starts, checked for one byte
 * @param s     the string
 * @param line  the program line, for errors
 */
void zstring_write(interp_t *in, uint8_t *at, const basic_string_t *s, uint32_t line) {
    const char *text = string_text(s);
    size_t      keep = nul_at((const uint8_t *)text, string_length(s));
    if (!heap_owns(in->heap, at, keep + 1)) {
        interp_raise(in, BASIC_ERR_ILLEGAL_ADDRESS, line);
    }
    memcpy(at, text, keep);
    at[keep] = 0;
}

/**
 * The procedure a procedure pointer holds the address of: one whose
 * address the program took, alike to the pointer's type, or a member
 * procedure whose THIS is of a TYPE extending the one the type's takes,
 * as a slot of a table of virtual procedures is called (eval_indirect
 * checks the record). 0 is NULL POINTER ACCESS; any other address, or a
 * procedure of another type, ILLEGAL ADDRESS, where fbc's call would go
 * astray.
 *
 * @param in       the interpreter
 * @param address  the pointer's value
 * @param type     the procedure type it points to
 * @param line     the program line, for the error
 * @return         the SUB or FUNCTION
 */
const symbol_t *procedure_at(interp_t *in, uint64_t address, const symbol_t *type, uint32_t line) {
    if (!address) {
        interp_raise(in, BASIC_ERR_NULL_POINTER_ACCESS, line);
    }
    for (const symbol_t *p = in->procedures; p; p = p->addressed) {
        bool alike = symbols_same_procedure(p, type) || symbols_same_but_this(p, type);
        if ((uint64_t)(uintptr_t)p == address && alike) {
            return p;
        }
    }
    interp_raise(in, BASIC_ERR_ILLEGAL_ADDRESS, line);
}

/**
 * Works out a call through a procedure pointer: the procedure it holds
 * (procedure_at), called with the arguments as one of the pointer's type.
 * One that holds a member procedure that is not STATIC takes its record
 * as the first argument, THIS, which must be of the procedure's TYPE or
 * one extending it (ILLEGAL ADDRESS else, where fbc's call would go
 * astray): a slot of a table of virtual procedures may hold one of a
 * TYPE that extends the one the pointer's type takes.
 *
 * @param in    the interpreter
 * @param node  the INDIRECT
 * @return      a FUNCTION's result (a SUB's is 0), which the caller owns
 */
cell_t eval_indirect(interp_t *in, const ast_node_t *node) {
    cell_t          pointer = numeric_value(eval(in, node->b), TOK_UINTEGER);
    const symbol_t *proc    = procedure_at(in, (uint64_t)pointer.whole, node->symbol, node->line);
    if (proc->paired && !proc->owner) {
        /* A member procedure's type: the first argument is THIS's record. */
        uint8_t        *self  = record_address(in, node->a);
        const symbol_t *taken = node->symbol->node->a->symbol->record;
        const symbol_t *owner = proc->paired->owner;
        const symbol_t *have  = record_type(self, taken);
        if (have != owner && !symbols_base_level(have, owner)) {
            interp_raise(in, BASIC_ERR_ILLEGAL_ADDRESS, node->line);
        }
        return call_typed(in, proc->paired, node->symbol, self, node->a->next, node->line);
    }
    return call_typed(in, proc, node->symbol, NULL, node->a, node->line);
}
