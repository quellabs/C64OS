/*
 * The interpreter's heap: memory for strings, arrays and the frames of
 * SUB and FUNCTION calls, taken from a fixed area (part of
 * the BASIC area) and given back when no longer used.
 *
 * The area is a row of blocks, each with a header giving its size and
 * whether it is in use. Free blocks are also kept in a list in address
 * order, so that a block given back is merged with free neighbours; a
 * request takes the first block big enough. Running out raises OUT OF
 * MEMORY.
 *
 * An error stops the interpreter wherever it is, leaving behind the
 * strings it was working on and the frames of the calls it was in. To
 * take those back, the interpreter marks every block still in use
 * (heap_mark) and then lets heap_sweep free all the others.
 *
 * A block holds either the program's own memory (heap_alloc_owned: its
 * variables, a string's text, an array's elements) or the interpreter's
 * (its lists and notes). A pointer may reach only the first: heap_owns
 * says whether some bytes lie in one, within the bytes asked for. A used
 * block's header also keeps a check of its address and size, which a
 * header the program writes itself does not pass: an address taken from
 * memory the program may have changed (a string's text, in its
 * descriptor) is a block's only if heap_block says so.
 *
 * Memory the program takes itself (ALLOCATE, NEW) is kept: only the
 * program frees it, or the heap when the program that took it ends
 * (heap_free_kept); after an error heap_mark_kept marks it, and what it
 * holds the addresses of, so that heap_sweep leaves it.
 */
#ifndef SIXTYFOUR_BASIC_HEAP_H
#define SIXTYFOUR_BASIC_HEAP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "basic/errors.h"

typedef struct heap_block heap_block_t;

typedef struct {
    uint8_t       *base;
    size_t         size;   /* the whole area */
    heap_block_t  *free;   /* the free blocks, in address order */
    basic_error_t *errors; /* where OUT OF MEMORY is raised to */
    uintptr_t      key;    /* mixed into every used block's check */
    heap_block_t  *found;  /* the block heap_owns found last, while it is in use */
} heap_t;

void   heap_init(heap_t *heap, void *base, size_t size, basic_error_t *errors);
void  *heap_alloc(heap_t *heap, size_t size, uint32_t line);
void  *heap_alloc_zero(heap_t *heap, size_t size, uint32_t line);
void  *heap_alloc_owned(heap_t *heap, size_t size, uint32_t line);
bool   heap_owns(heap_t *heap, const void *at, size_t size);
bool   heap_room(heap_t *heap, const void *at, size_t *room);
bool   heap_block(const heap_t *heap, const void *memory, size_t *size);
void  *heap_alloc_kept(heap_t *heap, size_t size, uint8_t tag);
bool   heap_kept(const heap_t *heap, const void *memory, size_t *size);
void   heap_mark_kept(heap_t *heap);
void   heap_free_kept(heap_t *heap, uint8_t tag);
void   heap_free(heap_t *heap, void *memory);
size_t heap_available(const heap_t *heap);
bool   heap_mark(void *memory);
void   heap_sweep(heap_t *heap);

#endif
