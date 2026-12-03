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

static uint8_t *end_of(block_t *b) {
    return (uint8_t *)b + b->size;
}

/* Puts b into the free list at its address-ordered place and merges it with
 * the free blocks directly before and after it. */
static void insert_free(block_t *b) {
    block_t *prev = NULL, *next = free_list;
    while (next && next < b) {
        prev = next;
        next = next->next;
    }

    b->magic = MAGIC_FREE;
    b->next  = next;
    if (next && end_of(b) == (uint8_t *)next) {
        b->size += next->size;
        b->next  = next->next;
    }
    if (prev && end_of(prev) == (uint8_t *)b) {
        prev->size += b->size;
        prev->next  = b->next;
    } else if (prev) {
        prev->next = b;
    } else {
        free_list = b;
    }
}

/* Adds fresh pages to the heap, at least enough for a block of need bytes. */
static int grow(size_t need) {
    uint64_t pages = (need + PAGE_SIZE - 1) / PAGE_SIZE;
    if (pages < GROW_PAGES) {
        pages = GROW_PAGES;
    }
    uint64_t addr = page_alloc(pages);
    if (!addr) {
        return 0;
    }
    block_t *b = phys_to_virt(addr);
    b->size = pages * PAGE_SIZE;
    insert_free(b);
    return 1;
}

void *kmalloc(size_t size) {
    if (size == 0 || size > SIZE_MAX / 2) {
        return NULL;
    }
    size_t need = (size + HEADER + ALIGN - 1) & ~(size_t)(ALIGN - 1);
    if (need < MIN_BLOCK) {
        need = MIN_BLOCK;
    }

    for (;;) {
        for (block_t **link = &free_list; *link; link = &(*link)->next) {
            block_t *b = *link;
            if (b->size < need) {
                continue;
            }
            if (b->size - need >= MIN_BLOCK) {      /* split: the rest stays free */
                block_t *rest = (block_t *)((uint8_t *)b + need);
                rest->size  = b->size - need;
                rest->magic = MAGIC_FREE;
                rest->next  = b->next;
                *link       = rest;
                b->size     = need;
            } else {
                *link = b->next;
            }
            b->magic    = MAGIC_USED;
            used_bytes += b->size;
            return (uint8_t *)b + HEADER;
        }
        if (!grow(need)) {
            return NULL;
        }
    }
}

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

size_t heap_used(void) {
    return used_bytes;
}
