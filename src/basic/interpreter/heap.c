/*
 * The interpreter's heap (heap.h).
 */
#include "basic/interpreter/heap.h"

/* Every block starts with this header, 16 bytes, so that the memory after
 * it is 16-byte aligned. Sizes are multiples of 16 and count the header,
 * which leaves the low bits of size free for the flags below. next links
 * free blocks; a used block has check instead: its address, the bytes
 * asked for and the heap's key, mixed (check_of). */
struct heap_block {
    size_t size;

    union {
        heap_block_t *next;
        uintptr_t     check;
    };
};

#define HEADER    sizeof(heap_block_t)
#define MIN_BLOCK (2 * HEADER) /* a header and the smallest payload */
#define USED      ((size_t)1)  /* the block is in use */
#define MARKED    ((size_t)2)  /* heap_mark found it still in use */
#define OWNED     ((size_t)4)  /* it is the program's memory (heap_alloc_owned) */
#define FLAGS     ((size_t)15)

/**
 * The check a used block keeps of itself: its address and the bytes asked
 * for, mixed with the heap's key, from which the bytes come back.
 *
 * @param heap   the heap
 * @param b      the block
 * @param asked  the bytes asked for, or the check to undo
 * @return       the check, or the bytes asked for from a check
 */
static uintptr_t check_of(const heap_t *heap, const heap_block_t *b, uintptr_t asked) {
    return asked ^ (uintptr_t)b ^ heap->key;
}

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
    heap->key    = ((uintptr_t)base * 0x9E3779B97F4A7C15u) ^ 0x5A17C0DEu;
    heap->found  = NULL;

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
        b->check = check_of(heap, b, size);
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
 * Takes memory from the heap for the program's own values, cleared to
 * zeros: memory a pointer may reach (heap_owns).
 *
 * @param heap  the heap
 * @param size  how many bytes
 * @param line  the program line, for the error
 * @return      the memory; raises OUT OF MEMORY if there is not enough
 */
void *heap_alloc_owned(heap_t *heap, size_t size, uint32_t line) {
    uint8_t      *memory = heap_alloc_zero(heap, size, line);
    heap_block_t *b      = (heap_block_t *)(memory - HEADER);
    b->size |= OWNED;
    return memory;
}

/**
 * Whether memory is a block of the program's memory in use, as
 * heap_alloc_owned gave it: at a block's start, in the heap, its header's
 * check passing.
 *
 * @param heap    the heap
 * @param memory  the address
 * @param size    gets the bytes asked for; may be NULL
 * @return        true if it is
 */
bool heap_block(const heap_t *heap, const void *memory, size_t *size) {
    const uint8_t *at = memory;
    if (((uintptr_t)at & FLAGS) || at < heap->base + HEADER || at >= heap->base + heap->size) {
        return false;
    }
    const heap_block_t *b     = (const heap_block_t *)(at - HEADER);
    uintptr_t           asked = check_of(heap, b, b->check);
    if ((b->size & (USED | OWNED)) != (USED | OWNED) || asked > block_size(b) - HEADER
        || (const uint8_t *)b + block_size(b) > heap->base + heap->size) {
        return false;
    }
    if (size) {
        *size = asked;
    }
    return true;
}

/**
 * How many bytes of the program's own memory there are from an address
 * on, to the end of what was asked for of the block it is in.
 *
 * @param heap  the heap
 * @param at    the address
 * @param room  gets the bytes from at on
 * @return      true if at lies in a block of the program's memory in use
 */
bool heap_room(heap_t *heap, const void *at, size_t *room) {
    const uint8_t *p = at;
    if (p < heap->base || p >= heap->base + heap->size) {
        return false;
    }

    /* The block found last, else the one the address is in, walked to. */
    heap_block_t *b = heap->found;
    if (!b || p < (uint8_t *)b || p >= (uint8_t *)b + block_size(b)) {
        b = (heap_block_t *)heap->base;
        while ((uint8_t *)b + block_size(b) <= p) {
            b = (heap_block_t *)((uint8_t *)b + block_size(b));
        }
    }
    if ((b->size & (USED | OWNED)) != (USED | OWNED)) {
        return false;
    }
    heap->found          = b;
    const uint8_t *start = (const uint8_t *)b + HEADER;
    size_t         asked = check_of(heap, b, b->check);
    if (p < start || (size_t)(p - start) > asked) {
        return false;
    }
    *room = asked - (size_t)(p - start);
    return true;
}

/**
 * Whether bytes lie in the program's own memory: in one block of it, in
 * use, within the bytes asked for.
 *
 * @param heap  the heap
 * @param at    the first byte
 * @param size  how many
 * @return      true if they do
 */
bool heap_owns(heap_t *heap, const void *at, size_t size) {
    size_t room;
    return heap_room(heap, at, &room) && size <= room;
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
    heap->found     = NULL;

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
    heap->found         = NULL;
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
