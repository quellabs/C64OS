/*
 * Kernel heap: kmalloc / kfree for objects of any size.
 *
 * A first-fit list of free blocks, kept in address order so that neighbouring
 * free blocks merge. It grows by taking pages from the page allocator and
 * never gives them back. Blocks are 16-byte aligned. Not for use from
 * interrupt handlers.
 */
#ifndef SIXTYFOUR_HEAP_H
#define SIXTYFOUR_HEAP_H

#include <stddef.h>

void *kmalloc(size_t size);

void kfree(void *ptr);

size_t heap_used(void);

#endif
