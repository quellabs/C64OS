/*
 * The interpreter's heap (heap.h).
 */
#include "basic/interpreter/heap.h"

/* Every block starts with this header, 16 bytes, so that the memory after
 * it is 16-byte aligned. Sizes are multiples of 16 and count the header,
 * which leaves the low bits of size free for the flags below. next links
 * free blocks only. */
struct heap_block {
    size_t        size;
    heap_block_t *next;
};

#define HEADER    sizeof(heap_block_t)
#define MIN_BLOCK (2 * HEADER) /* a header and the smallest payload */
#define USED      ((size_t)1)  /* the block is in use */
#define MARKED    ((size_t)2)  /* heap_mark found it still in use */
#define FLAGS     ((size_t)15)

/**
 * A block's size, without its flags.
 *
 * @param b  the block
 * @return   its size in bytes, header included
 */
static size_t block_size(const heap_block_t *b) {
    return b->size & ~FLAGS;
}

/**
 * Sets up a heap in an area: one free block covering it all.
 *
 * @param heap    the heap
 * @param base    the area, 16-byte aligned
 * @param size    its size in bytes
 * @param errors  where OUT OF MEMORY is raised to
 */
void heap_init(heap_t *heap, void *base, size_t size, basic_error_t *errors) {
    heap->base   = base;
    heap->size   = size & ~FLAGS;
    heap->free   = base;
    heap->errors = errors;

    heap->free->size = heap->size;
    heap->free->next = NULL;
}

/**
 * Takes memory from the heap.
 *
 * @param heap  the heap
 * @param size  how many bytes
 * @param line  the program line, for the error
 * @return      the memory, 16-byte aligned and not cleared; raises OUT OF
 *              MEMORY if no free block is big enough
 */
void *heap_alloc(heap_t *heap, size_t size, uint32_t line) {
    if (size > heap->size) {
        basic_raise(heap->errors, BASIC_ERR_OUT_OF_MEMORY, line);
    }
    size_t need = ((size + FLAGS) & ~FLAGS) + HEADER;

    /* The first free block big enough; split off what is not needed. */
    for (heap_block_t **link = &heap->free; *link; link = &(*link)->next) {
        heap_block_t *b = *link;
        if (b->size < need) {
            continue;
        }
        if (b->size - need >= MIN_BLOCK) {
            heap_block_t *rest = (heap_block_t *)((uint8_t *)b + need);
            rest->size         = b->size - need;
            rest->next         = b->next;
            b->size            = need;
            *link              = rest;
        } else {
            *link = b->next;
        }
        b->size |= USED;
        return (uint8_t *)b + HEADER;
    }
    basic_raise(heap->errors, BASIC_ERR_OUT_OF_MEMORY, line);
}

/**
 * Takes memory from the heap, cleared to zeros.
 *
 * @param heap  the heap
 * @param size  how many bytes
 * @param line  the program line, for the error
 * @return      the memory; raises OUT OF MEMORY if there is not enough
 */
void *heap_alloc_zero(heap_t *heap, size_t size, uint32_t line) {
    uint8_t *memory = heap_alloc(heap, size, line);
    for (size_t i = 0; i < size; i++) {
        memory[i] = 0;
    }
    return memory;
}

/**
 * Gives memory back to the heap, merging it with free neighbours.
 *
 * @param heap    the heap
 * @param memory  what heap_alloc gave; NULL does nothing
 */
void heap_free(heap_t *heap, void *memory) {
    if (!memory) {
        return;
    }
    heap_block_t *b = (heap_block_t *)((uint8_t *)memory - HEADER);
    b->size         = block_size(b);

    /* Find its place in the address-ordered list. */
    heap_block_t *prev = NULL, *next = heap->free;
    while (next && next < b) {
        prev = next;
        next = next->next;
    }

    /* Merge with the block after it, then with the one before. */
    if (next && (uint8_t *)b + b->size == (uint8_t *)next) {
        b->size += next->size;
        next = next->next;
    }
    b->next = next;
    if (prev && (uint8_t *)prev + prev->size == (uint8_t *)b) {
        prev->size += b->size;
        prev->next = b->next;
    } else if (prev) {
        prev->next = b;
    } else {
        heap->free = b;
    }
}

/**
 * How much of the heap is free, in all (FRE).
 *
 * @param heap  the heap
 * @return      the free bytes, headers included
 */
size_t heap_available(const heap_t *heap) {
    size_t total = 0;
    for (const heap_block_t *b = heap->free; b; b = b->next) {
        total += b->size;
    }
    return total;
}

/**
 * Marks memory as still in use, for heap_sweep.
 *
 * @param memory  what heap_alloc gave
 * @return        true if it was marked already
 */
bool heap_mark(void *memory) {
    heap_block_t *b   = (heap_block_t *)((uint8_t *)memory - HEADER);
    bool          was = b->size & MARKED;
    b->size |= MARKED;
    return was;
}

/**
 * Frees every block in use that heap_mark did not mark, and clears the
 * marks. The free list is built anew, in one walk over all the blocks,
 * merging free neighbours on the way.
 *
 * @param heap  the heap
 */
void heap_sweep(heap_t *heap) {
    heap_block_t **tail = &heap->free;
    heap_block_t  *run  = NULL; /* the free block being grown */
    const uint8_t *end  = heap->base + heap->size;

    for (uint8_t *p = heap->base; p < end;) {
        heap_block_t *b    = (heap_block_t *)p;
        size_t        size = block_size(b);
        p += size;

        /* A block still in use stays, and ends the free run before it. */
        if ((b->size & USED) && (b->size & MARKED)) {
            b->size &= ~MARKED;
            run = NULL;
            continue;
        }

        /* Anything else is free: it grows the run, or starts one. */
        if (run) {
            run->size += size;
        } else {
            run       = b;
            run->size = size;
            *tail     = run;
            tail      = &run->next;
        }
    }
    *tail = NULL;
}
