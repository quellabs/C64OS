/*
 * The interpreter's heap: memory for strings, arrays and the frames of
 * SUB and FUNCTION calls, taken from a fixed area (in BASIC.PRG, part of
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
 */
#ifndef C64OS_BASIC_HEAP_H
#define C64OS_BASIC_HEAP_H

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
} heap_t;

void   heap_init(heap_t *heap, void *base, size_t size, basic_error_t *errors);
void  *heap_alloc(heap_t *heap, size_t size, uint32_t line);
void  *heap_alloc_zero(heap_t *heap, size_t size, uint32_t line);
void   heap_free(heap_t *heap, void *memory);
size_t heap_available(const heap_t *heap);
bool   heap_mark(void *memory);
void   heap_sweep(heap_t *heap);

#endif
