/*
 * The interpreter's heap (heap.h).
 */
#include "basic/interpreter/heap.h"
#include "lib/lib.h"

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
#define KEPT      ((size_t)8)  /* the program took it itself (heap_alloc_kept) */
#define FLAGS     ((size_t)15)

/* A used block's check keeps the bytes asked for in its low bits, and for
 * a kept block whose it is (heap_alloc_kept) in its top byte. */
#define TAG_SHIFT 56
#define ASKED     (((uintptr_t)1 << TAG_SHIFT) - 1)

/* How deep heap_mark_kept follows addresses in the memory it marks. */
#define SCAN_DEPTH 32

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
 * The bytes asked for of a used block, from its check.
 *
 * @param heap  the heap
 * @param b     the block
 * @return      the bytes
 */
static size_t asked_of(const heap_t *heap, const heap_block_t *b) {
    return check_of(heap, b, b->check) & ASKED;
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
 * Takes a block from the heap, if there is one big enough.
 *
 * @param heap  the heap
 * @param size  how many bytes
 * @return      the memory, 16-byte aligned and not cleared; NULL if no
 *              free block is big enough
 */
static void *take(heap_t *heap, size_t size) {
    if (size > heap->size) {
        return NULL;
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
    return NULL;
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
    void *memory = take(heap, size);
    if (!memory) {
        basic_raise(heap->errors, BASIC_ERR_OUT_OF_MEMORY, line);
    }
    return memory;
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
 * Takes memory the program asks for itself (ALLOCATE, NEW), cleared to
 * zeros: the program's own (heap_owns), kept until it gives it back
 * (heap_free) or heap_free_kept frees whose it is; heap_sweep keeps it,
 * and what it holds the address of (heap_mark_kept).
 *
 * @param heap  the heap
 * @param size  how many bytes
 * @param tag   whose it is, 1 to 255 (heap_free_kept)
 * @return      the memory; NULL if there is not enough
 */
void *heap_alloc_kept(heap_t *heap, size_t size, uint8_t tag) {
    uint8_t *memory = take(heap, size);
    if (!memory) {
        return NULL;
    }
    for (size_t i = 0; i < size; i++) {
        memory[i] = 0;
    }
    heap_block_t *b = (heap_block_t *)(memory - HEADER);
    b->size |= OWNED | KEPT;
    b->check = check_of(heap, b, size | (uintptr_t)tag << TAG_SHIFT);
    return memory;
}

/**
 * Whether memory is a block heap_alloc_kept gave, in use.
 *
 * @param heap    the heap
 * @param memory  the address
 * @param size    gets the bytes asked for; may be NULL
 * @return        true if it is
 */
bool heap_kept(const heap_t *heap, const void *memory, size_t *size) {
    if (!heap_block(heap, memory, size)) {
        return false;
    }
    const heap_block_t *b = (const heap_block_t *)((const uint8_t *)memory - HEADER);
    return b->size & KEPT;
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
    uintptr_t           asked = asked_of(heap, b);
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
    size_t         asked = asked_of(heap, b);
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
 * Marks the blocks of the program's memory whose addresses a block holds,
 * and theirs in turn, down to a depth: what a pointer may need. Anything
 * that looks like the start of one is taken for one.
 *
 * @param heap   the heap
 * @param b      the block, marked
 * @param depth  how deep this is
 */
static void mark_held(const heap_t *heap, const heap_block_t *b, uint32_t depth) {
    const uint8_t *start = (const uint8_t *)b + HEADER;
    size_t         words = asked_of(heap, b) / sizeof(uintptr_t);
    for (size_t i = 0; i < words; i++) {
        uintptr_t word;
        memcpy(&word, start + i * sizeof word, sizeof word);
        void *held = (void *)word;
        if (heap_block(heap, held, NULL) && !heap_mark(held) && depth < SCAN_DEPTH) {
            mark_held(heap, (const heap_block_t *)((uint8_t *)held - HEADER), depth + 1);
        }
    }
}

/**
 * Marks the memory the program took itself (heap_alloc_kept) as still in
 * use, and what it holds the address of, as a string's text or a
 * record's array in it: heap_sweep keeps them.
 *
 * @param heap  the heap
 */
void heap_mark_kept(heap_t *heap) {
    const uint8_t *end = heap->base + heap->size;
    for (uint8_t *p = heap->base; p < end; p += block_size((heap_block_t *)p)) {
        const heap_block_t *b = (const heap_block_t *)p;
        if ((b->size & (USED | KEPT)) == (USED | KEPT)) {
            heap_mark(p + HEADER);
        }
    }
    for (uint8_t *p = heap->base; p < end; p += block_size((heap_block_t *)p)) {
        const heap_block_t *b = (const heap_block_t *)p;
        if ((b->size & (USED | KEPT)) == (USED | KEPT)) {
            mark_held(heap, b, 0);
        }
    }
}

/**
 * Frees the memory one taker took itself (heap_alloc_kept) and kept: a
 * program's, as it ends.
 *
 * @param heap  the heap
 * @param tag   whose
 */
void heap_free_kept(heap_t *heap, uint8_t tag) {
    const uint8_t *end = heap->base + heap->size;
    for (uint8_t *p = heap->base; p < end;) {
        heap_block_t *b     = (heap_block_t *)p;
        size_t        size  = block_size(b);
        bool          kept  = (b->size & (USED | KEPT)) == (USED | KEPT);
        uint8_t       whose = (uint8_t)(check_of(heap, b, b->check) >> TAG_SHIFT);

        /* Freeing merges it with free neighbours, the header after it left
         * as it was: the walk goes on past it all the same. */
        p += size;
        if (kept && whose == tag) {
            heap_free(heap, (uint8_t *)b + HEADER);
        }
    }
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
