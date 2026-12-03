/*
 * Page tables (x86-64, 4-level paging).
 *
 * The kernel keeps the loader's tables and edits them:
 *   upper half   physical memory window (PHYS_WINDOW_BASE) and kernel image,
 *                from the loader; supervisor-only
 *   lower half   the public memory map (docs/memory-map.md), built with
 *                paging_map in 4 KiB pages
 *
 * This layer allocates no memory itself: page-table pages come from a
 * callback, so the kernel's page allocator stays above it.
 */
#ifndef C64OS_ARCH_PAGING_H
#define C64OS_ARCH_PAGING_H

#include <stdbool.h>
#include <stdint.h>
#include "shared/boot_info.h"   /* PHYS_WINDOW_BASE */

/* Flags for paging_map. */
#define PAGE_WRITABLE   0x002ULL
#define PAGE_USER       0x004ULL    /* reachable from ring 3 (once there is one) */

/* Kernel pointer to physical memory, through the window. */
static inline void *phys_to_virt(uint64_t phys) {
    return (void *)(uintptr_t)(phys + PHYS_WINDOW_BASE);
}

/* Returns a physical page for a new page table, or 0 if there is none. */
typedef uint64_t (*page_table_alloc_t)(void);

/* Takes over the loader's tables (pml4: physical address) and removes the
 * identity map, so the lower half is empty. Call only once nothing uses
 * identity-mapped addresses any more. */
void paging_init(uint64_t pml4, page_table_alloc_t alloc);

/* Maps the 4 KiB page at virt (lower half) to physical page phys. Returns
 * false if a page table could not be allocated or virt is already mapped. */
bool paging_map(uint64_t virt, uint64_t phys, uint64_t flags);

/* Physical address virt maps to, or false if it is not mapped. */
bool paging_translate(uint64_t virt, uint64_t *phys);

#endif
