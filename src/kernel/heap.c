#include "kernel/heap.h"
#include "kernel/pages.h"
#include "kernel/panic.h"
#include "arch/x86_64/paging.h"
#include <stdint.h>

#define ALIGN       16
#define HEADER      16          /* size + magic; the payload starts after it */
#define MIN_BLOCK   32          /* header plus room for the free-list link */
#define GROW_PAGES  16          /* take at least 64 KiB from the page allocator */

#define MAGIC_USED  0x55534544C64B4C42ULL
#define MAGIC_FREE  0x46524545C64B4C42ULL

typedef struct block {
    uint64_t      size;         /* whole block in bytes, header included */
    uint64_t      magic;        /* MAGIC_USED or MAGIC_FREE */
    struct block *next;         /* free blocks only: next free block by address */
} block_t;

static block_t *free_list;
static size_t   used_bytes;

/**
 * The address just past a block.
 *
 * @param b  the block
 * @return   the first byte after it
 */
static uint8_t *end_of(block_t *b) {
    return (uint8_t *)b + b->size;
}

/**
 * Puts a block into the free list at its address-ordered place and merges it
 * with free blocks directly before and after it.
 *
 * @param b  the block to free; its size must be set
 */
static void insert_free(block_t *b) {
    /* Find the free blocks on either side of it. */
    block_t *prev = NULL, *next = free_list;
    while (next && next < b) {
        prev = next;
        next = next->next;
    }

    /* Link it in before next, swallowing next if they touch. */
    b->magic = MAGIC_FREE;
    b->next  = next;
    if (next && end_of(b) == (uint8_t *)next) {
        b->size += next->size;
        b->next  = next->next;
    }

    /* Link prev to it, or let prev swallow it if they touch. */
    if (prev && end_of(prev) == (uint8_t *)b) {
        prev->size += b->size;
        prev->next  = b->next;
    } else if (prev) {
        prev->next = b;
    } else {
        free_list = b;
    }
}

/**
 * Adds fresh pages to the heap: enough for a block of the given size, and at
 * least GROW_PAGES.
 *
 * @param need  size of the block that did not fit, header included
 * @return      0 if the page allocator is out of memory, else 1
 */
static int grow(size_t need) {
    uint64_t pages = (need + PAGE_SIZE - 1) / PAGE_SIZE;
    if (pages < GROW_PAGES) {
        pages = GROW_PAGES;
    }

    uint64_t addr = page_alloc(pages);
    if (!addr) {
        return 0;
    }

    /* The pages become one free block. */
    block_t *b = phys_to_virt(addr);
    b->size = pages * PAGE_SIZE;
    insert_free(b);
    return 1;
}

/**
 * Takes a free block out of the free list for use. If it is bigger than
 * needed by at least MIN_BLOCK, the rest is split off and stays free.
 *
 * @param link  the free-list link that points to the block
 * @param need  bytes needed, header included
 * @return      the block's payload
 */
static void *take_block(block_t **link, size_t need) {
    block_t *b = *link;
    if (b->size - need >= MIN_BLOCK) {
        block_t *rest = (block_t *)((uint8_t *)b + need);
        rest->size    = b->size - need;
        rest->magic   = MAGIC_FREE;
        rest->next    = b->next;
        *link         = rest;
        b->size       = need;
    } else {
        *link = b->next;
    }

    b->magic = MAGIC_USED;
    used_bytes += b->size;
    return (uint8_t *)b + HEADER;
}

/**
 * Allocates memory from the kernel heap, first fit. Blocks are 16-byte
 * aligned; the contents are not cleared. Not for use in interrupt handlers.
 *
 * @param size  bytes needed
 * @return      the block, or NULL if size is 0 or memory has run out
 */
void *kmalloc(size_t size) {
    if (size == 0 || size > SIZE_MAX / 2) {
        return NULL;
    }

    /* The block holds a header and the payload, rounded up to ALIGN. */
    size_t need = (size + HEADER + ALIGN - 1) & ~(size_t)(ALIGN - 1);
    if (need < MIN_BLOCK) {
        need = MIN_BLOCK;
    }

    /* The first free block that fits; if none does, grow and try again. */
    for (;;) {
        for (block_t **link = &free_list; *link; link = &(*link)->next) {
            if ((*link)->size >= need) {
                return take_block(link, need);
            }
        }
        if (!grow(need)) {
            return NULL;
        }
    }
}

/**
 * Frees a block from kmalloc. Panics on a pointer that is not a live heap
 * block, including a second free of the same block.
 *
 * @param ptr  the block, or NULL (ignored)
 */
void kfree(void *ptr) {
    if (!ptr) {
        return;
    }
    block_t *b = (block_t *)((uint8_t *)ptr - HEADER);
    if ((uintptr_t)ptr % ALIGN != 0 || b->magic != MAGIC_USED) {
        panic("KFREE: NOT A HEAP BLOCK, OR FREED TWICE");
    }

    used_bytes -= b->size;
    insert_free(b);
}

/**
 * Bytes in live heap blocks, headers included.
 *
 * @return  bytes in use
 */
size_t heap_used(void) {
    return used_bytes;
}
