/*
 * Memory for views and their texts: a first-fit heap over memory the
 * platform hands out (k_mem_grow in a program), with freed blocks kept in
 * a list by address and joined to their neighbours.
 */
#include "tvision/tvision.h"
#include "lib/lib.h"

#define ALIGN     16
#define GROW_STEP (256 * 1024) /* the heap grows by at least this much */

/* A block: its size, header included, and while free the next free one. */
typedef struct block {
    size_t        size;
    struct block *next;
} block_t;

#define HEADER ((sizeof(block_t) + ALIGN - 1) & ~(size_t)(ALIGN - 1))

static void    *(*grow_heap)(size_t bytes);
static block_t *free_list;

/**
 * Sets where more memory comes from, and forgets all blocks.
 *
 * @param grow  returns bytes more memory, or NULL
 */
void tv_memory_init(void *(*grow)(size_t bytes)) {
    grow_heap = grow;
    free_list = NULL;
}

/**
 * Puts a block into the free list, in address order, joined to the free
 * blocks right before and after it.
 *
 * @param b  the block
 */
static void release(block_t *b) {
    block_t **link = &free_list;
    while (*link && *link < b) {
        link = &(*link)->next;
    }
    b->next = *link;
    *link   = b;

    /* Join the next block, then join this one to the one before. */
    if (b->next && (uint8_t *)b + b->size == (uint8_t *)b->next) {
        b->size += b->next->size;
        b->next = b->next->next;
    }
    block_t *before = free_list;
    while (before && before->next != b) {
        before = before->next;
    }
    if (before && (uint8_t *)before + before->size == (uint8_t *)b) {
        before->size += b->size;
        before->next = b->next;
    }
}

/**
 * Takes a block of at least size bytes from the free list.
 *
 * @param size  the block's size, header included
 * @return      the block, or NULL if no free block is that big
 */
static block_t *take(size_t size) {
    for (block_t **link = &free_list; *link; link = &(*link)->next) {
        block_t *b = *link;
        if (b->size < size) {
            continue;
        }

        /* Split off the rest, if it is big enough to be a block. */
        if (b->size - size >= HEADER + ALIGN) {
            block_t *rest = (block_t *)((uint8_t *)b + size);
            rest->size    = b->size - size;
            rest->next    = b->next;
            b->size       = size;
            *link         = rest;
        } else {
            *link = b->next;
        }
        return b;
    }
    return NULL;
}

/**
 * Allocates memory.
 *
 * @param bytes  how many bytes
 * @return       the memory, aligned to 16 bytes, or NULL
 */
void *tv_alloc(size_t bytes) {
    size_t   size = (HEADER + bytes + ALIGN - 1) & ~(size_t)(ALIGN - 1);
    block_t *b    = take(size);

    /* Out of free blocks: grow the heap and try again. */
    if (!b && grow_heap) {
        size_t   more  = size > GROW_STEP ? size : GROW_STEP;
        block_t *fresh = grow_heap(more);
        if (fresh) {
            fresh->size = more;
            release(fresh);
            b = take(size);
        }
    }
    return b ? (uint8_t *)b + HEADER : NULL;
}

/**
 * Allocates memory set to 0.
 *
 * @param bytes  how many bytes
 * @return       the memory, or NULL
 */
void *tv_alloc_zero(size_t bytes) {
    void *p = tv_alloc(bytes);
    if (p) {
        memset(p, 0, bytes);
    }
    return p;
}

/**
 * Frees memory from tv_alloc.
 *
 * @param p  the memory; NULL does nothing
 */
void tv_free(void *p) {
    if (p) {
        release((block_t *)((uint8_t *)p - HEADER));
    }
}

/**
 * Copies a string into memory of its own.
 *
 * @param s  the string; NULL gives NULL
 * @return   the copy, or NULL
 */
char *tv_strdup(const char *s) {
    if (!s) {
        return NULL;
    }
    size_t n    = strlen(s) + 1;
    char  *copy = tv_alloc(n);
    if (copy) {
        memcpy(copy, s, n);
    }
    return copy;
}
