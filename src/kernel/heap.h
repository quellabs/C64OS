/*
 * Kernel heap: kmalloc / kfree for objects of any size.
 *
 * A first-fit list of free blocks, kept in address order so that neighbouring
 * free blocks merge. It grows by taking pages from the page allocator and
 * never gives them back. Blocks are 16-byte aligned. Not for use from
 * interrupt handlers.
 */
#ifndef C64OS_HEAP_H
#define C64OS_HEAP_H

#include <stddef.h>

/* Returns a block of at least size bytes (contents not cleared), or NULL if
 * size is 0 or memory has run out. */
void *kmalloc(size_t size);

/* Frees a block from kmalloc. NULL is ignored; a pointer that is not a live
 * kmalloc block (including a second free of the same block) panics. */
void kfree(void *ptr);

/* Bytes in live blocks, headers included. */
size_t heap_used(void);

#endif
