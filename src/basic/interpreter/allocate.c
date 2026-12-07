/*
 * Memory the program takes itself (runtime.h): ALLOCATE, CALLOCATE,
 * REALLOCATE and DEALLOCATE, and the operators NEW and DELETE that make
 * values in it and destroy them, as in FreeBASIC; and CLEAR, which fills
 * memory.
 *
 * The memory is the program's own (heap_alloc_kept): a pointer may reach
 * it until the program gives it back. What a program did not give back
 * goes when it ends, as a FreeBASIC program's goes when its process ends;
 * at READY., when CLR or NEW forgets the variables. Memory that is not
 * the program's to give back is ILLEGAL ADDRESS, where fbc's result is
 * undefined. As in fbc, asking for more than there is gives a pointer of
 * 0, not an error.
 */
#include "basic/interpreter/runtime.h"
#include "lib/lib.h"

/* Whose the memory is (heap_free_kept): the prompt's lines', or the
 * program's. */
#define TAKER_PROMPT  1
#define TAKER_PROGRAM 2

/**
 * Whose the memory taken now is: the program's, or the prompt's.
 *
 * @param in  the interpreter
 * @return    the taker, for heap_alloc_kept
 */
uint8_t allocate_taker(const interp_t *in) {
    return in->in_program ? TAKER_PROGRAM : TAKER_PROMPT;
}

/**
 * The address a pointer holds, as memory.
 *
 * @param in    the interpreter
 * @param node  the pointer's expression
 * @return      the address
 */
static uint8_t *address_of(interp_t *in, const ast_node_t *node) {
    cell_t pointer = numeric_value(eval(in, node), TOK_UINTEGER);
    return (uint8_t *)(uintptr_t)pointer.whole;
}

/**
 * Checks that an address is memory the program took itself, which it may
 * give back: ILLEGAL ADDRESS if not.
 *
 * @param in    the interpreter
 * @param at    the address, not 0
 * @param line  the program line, for the error
 * @return      the bytes taken there
 */
static size_t taken(interp_t *in, const uint8_t *at, uint32_t line) {
    size_t size;
    if (!heap_kept(in->heap, at, &size)) {
        interp_raise(in, BASIC_ERR_ILLEGAL_ADDRESS, line);
    }
    return size;
}

/**
 * Takes memory, cleared to zeros.
 *
 * @param in    the interpreter
 * @param size  how many bytes
 * @return      the memory; NULL if there is not enough
 */
static uint8_t *take(interp_t *in, uint64_t size) {
    if (size > SIZE_MAX) {
        return NULL;
    }
    return heap_alloc_kept(in->heap, (size_t)size, allocate_taker(in));
}

/**
 * Works out REALLOCATE(p, size): new memory of the size, with as much of
 * what p's held as fits, p's given back. A p of 0 is ALLOCATE; a size of
 * 0 gives p back and 0, as C's realloc does. If there is not enough
 * memory, p stays as it is and the result is 0.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the new memory's address
 */
static uint8_t *reallocate(interp_t *in, const ast_node_t *node) {
    uint8_t *old  = address_of(in, node->a);
    uint64_t size = (uint64_t)eval_integer(in, node->a->next);
    size_t   had  = old ? taken(in, old, node->line) : 0;
    if (size == 0) {
        heap_free(in->heap, old);
        return NULL;
    }

    uint8_t *memory = take(in, size);
    if (memory && old) {
        memcpy(memory, old, had < size ? had : (size_t)size);
        heap_free(in->heap, old);
    }
    return memory;
}

/**
 * Works out ALLOCATE(size), CALLOCATE(count[, size]) or REALLOCATE(p,
 * size): the address of memory of the program's own, cleared to zeros
 * (fbc's ALLOCATE leaves what was there); 0 if there is not enough.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the address, a UINTEGER
 */
cell_t allocate_function(interp_t *in, const ast_node_t *node) {
    const uint8_t *memory;
    if (node->op == TOK_REALLOCATE) {
        memory = reallocate(in, node);
    } else if (node->op == TOK_CALLOCATE && node->a->next) {
        uint64_t count = (uint64_t)eval_integer(in, node->a);
        uint64_t size  = (uint64_t)eval_integer(in, node->a->next);
        memory         = size && count > UINT64_MAX / size ? NULL : take(in, count * size);
    } else {
        memory = take(in, (uint64_t)eval_integer(in, node->a));
    }
    return cell_whole(TOK_UINTEGER, (int64_t)(uintptr_t)memory);
}

/**
 * Works out CLEAR(memory, value, bytes), fbc's memset: the bytes from the
 * memory's address on set to the value (its lowest 8 bits; 0 if left
 * out), checked as a pointer's are (pointer_check); the address back.
 * What check_types made of the memory is its address (expect_memory).
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the address, a UINTEGER
 */
cell_t allocate_clear(interp_t *in, const ast_node_t *node) {
    const ast_node_t *value = node->a->next;
    uint8_t          *at    = address_of(in, node->a);
    int64_t           byte  = value->kind == AST_OMITTED ? 0 : eval_integer(in, value);
    uint64_t          bytes = (uint64_t)eval_integer(in, value->next);
    if (bytes > 0) {
        pointer_check(in, (uint64_t)(uintptr_t)at, bytes, node->line);
        memset(at, (int)(byte & 0xFF), (size_t)bytes);
    }
    return cell_whole(TOK_UINTEGER, (int64_t)(uintptr_t)at);
}

/**
 * Runs DEALLOCATE p: gives memory back. A p of 0 does nothing.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
void allocate_free(interp_t *in, const ast_node_t *node) {
    uint8_t *at = address_of(in, node->a);
    if (at) {
        taken(in, at, node->line);
        heap_free(in->heap, at);
    }
}

/**
 * Makes one value NEW makes, in memory of zeros: from its starting value,
 * by the constructor it names in the place itself; else as a variable
 * without one starts (a record made by its constructor without
 * arguments; 0 and "" are the zeros).
 *
 * @param in    the interpreter
 * @param node  the NEW
 * @param at    where
 */
static void new_one(interp_t *in, const ast_node_t *node, uint8_t *at) {
    const symbol_t   *type  = node->target;
    const ast_node_t *value = node->a;
    if (value && value->kind == AST_CONSTRUCT) {
        cell_t result = call_procedure(in, value->symbol, at, value->a, node->line);
        cell_clear(in->heap, &result);
    } else if (value) {
        place_write(in, place_at(at, type), settle_start(in, value, eval(in, value)), node->line);
    } else if (type->record) {
        record_build(in, at, type->record, node->line);
    }
}

/**
 * Works out NEW: memory for the value, or for count of them, each made
 * (unless {ANY}); or, with an address, the values made there, in memory
 * the program has (checked). A count below 0, or more than there is
 * memory for, gives 0, as fbc's does.
 *
 * @param in    the interpreter
 * @param node  the NEW
 * @return      the address, a pointer to the type
 */
cell_t eval_new(interp_t *in, const ast_node_t *node) {
    uint64_t size  = node->target->size;
    int64_t  count = (node->flags & AST_ARRAY) ? eval_integer(in, node->b) : 1;
    if (count < 0 || (size && (uint64_t)count > UINT64_MAX / size)) {
        return cell_whole(TOK_UINTEGER, 0);
    }

    /* The memory: the program's own, or new. */
    uint64_t bytes = (uint64_t)count * size;
    uint8_t *at;
    if (node->d) {
        at = address_of(in, node->d);
        pointer_check(in, (uint64_t)(uintptr_t)at, bytes, node->line);
        if (!(node->flags & AST_UNMADE)) {
            memset(at, 0, (size_t)bytes);
        }
    } else if (!(at = take(in, bytes))) {
        return cell_whole(TOK_UINTEGER, 0);
    }

    /* The values in it. */
    for (int64_t i = 0; i < count && !(node->flags & AST_UNMADE); i++) {
        new_one(in, node, at + (uint64_t)i * size);
    }
    return cell_whole(TOK_UINTEGER, (int64_t)(uintptr_t)at);
}

/**
 * The TYPE a record DELETE destroys is of: its own, if a VIRTUAL
 * destructor says so (a pointer to a base may point to it); else the
 * TYPE the pointer points to, as fbc calls that TYPE's destructor.
 *
 * @param at    the record
 * @param type  the TYPE the pointer points to
 * @return      the TYPE
 */
static const symbol_t *deleted_type(const uint8_t *at, const symbol_t *type) {
    for (const symbol_t *t = type; t; t = t->base) {
        if (t->destructor && (t->destructor->flags & SYM_VIRTUAL)) {
            return record_type(at, type);
        }
    }
    return type;
}

/**
 * Destroys one value DELETE gives back: a record's destructor runs, and
 * the strings and arrays in it go.
 *
 * @param in    the interpreter
 * @param at    the value
 * @param type  what the pointer points to
 * @param line  the program line, for errors
 */
static void delete_one(interp_t *in, uint8_t *at, const symbol_t *type, uint32_t line) {
    if (!type->record) {
        memory_release(in->heap, at, type, false);
        return;
    }
    const symbol_t *record = deleted_type(at, type->record);
    record_name_type(at, record);
    destroy_place(in, place_at(at, record), line);
    memory_release(in->heap, at, record, false);
}

/**
 * Runs DELETE p, or DELETE[] p: the value p points to is destroyed, or
 * every one NEW made there, the last first; then the memory is given
 * back. A p of 0 does nothing; any other must be memory NEW took (ILLEGAL
 * ADDRESS).
 *
 * @param in    the interpreter
 * @param node  the DELETE
 */
void exec_delete(interp_t *in, const ast_node_t *node) {
    uint8_t *at = address_of(in, node->a);
    if (!at) {
        return;
    }
    size_t          bytes = taken(in, at, node->line);
    const symbol_t *type  = node->a->target;
    if (type->declared != TOK_ANY && type->size) {
        uint64_t count = (node->flags & AST_ARRAY) ? bytes / type->size : 1;
        while (count-- > 0) {
            delete_one(in, at + count * type->size, type, node->line);
        }
    }
    heap_free(in->heap, at);
}
