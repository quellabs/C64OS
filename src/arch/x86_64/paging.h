/*
 * Page tables (x86-64, 4-level paging).
 *
 * The kernel keeps the loader's tables and edits them:
 *   upper half   the same in every address space: physical memory window (PHYS_WINDOW_BASE) and kernel image,
 *                from the loader; device registers (MMIO_BASE), mapped
 *                uncached with paging_map_mmio; the framebuffer and KERNAL
 *                extensions (KXT_BASE in kernel/extensions.h), with
 *                paging_map_kernel; all supervisor-only
 *   lower half   the public memory map (docs/memory-map.md), built with
 *                paging_map in 4 KiB pages; every address space has its own
 *
 * An address space is a set of page tables, named by the physical address
 * of its top one. Every function works on the one in use: the loader's, to
 * begin with.
 *
 * This layer allocates no memory itself: page-table pages come from a
 * callback and go back to another, so the kernel's page allocator stays above it.
 */
#ifndef SIXTYFOUR_ARCH_PAGING_H
#define SIXTYFOUR_ARCH_PAGING_H

#include <stdbool.h>
#include <stdint.h>
#include "shared/boot_info.h" /* PHYS_WINDOW_BASE */

/* Flags for paging_map. */
#define PAGE_WRITABLE 0x002ULL
#define PAGE_USER     0x004ULL /* reachable from ring 3 (once there is one) */
#define PAGE_NOCACHE  0x018ULL /* write-through + cache disable: for device registers */
#define PAGE_WC       0x008ULL /* write-combining (PAT entry 1, see paging_init): framebuffers */
#define PAGE_NOEXEC   0x8000000000000000ULL /* not executable, where the processor has NX */

/* Kernel area for device registers: one PML4 entry, 512 GiB, less its last
 * 256 MiB, which are the framebuffer's (MEMMAP_FB_BASE). */
#define MMIO_BASE 0xFFFFC00000000000ULL
#define MMIO_END  0xFFFFC07FF0000000ULL

/**
 * Kernel pointer to physical memory, through the physical memory window.
 *
 * @param phys  physical address
 * @return      the same memory, as a pointer the kernel can use
 */
static inline void *phys_to_virt(uint64_t phys) {
    return (void *)(uintptr_t)(phys + PHYS_WINDOW_BASE);
}

/**
 * Physical address of a pointer phys_to_virt gave, the reverse of it.
 *
 * @param virt  a pointer into the physical memory window
 * @return      its physical address
 */
static inline uint64_t virt_to_phys(const void *virt) {
    return (uint64_t)(uintptr_t)virt - PHYS_WINDOW_BASE;
}

/* Returns a physical page for a new page table, or 0 if there is none. */
typedef uint64_t (*page_table_alloc_t)(void);

/* Takes back the physical page of a page table no longer needed. */
typedef void (*page_table_free_t)(uint64_t page);

void paging_init(uint64_t pml4, page_table_alloc_t alloc, page_table_free_t release);

uint64_t paging_space(void);

uint64_t paging_space_new(void);

void paging_space_use(uint64_t space);

void paging_space_free(uint64_t space);

bool paging_map(uint64_t virt, uint64_t phys, uint64_t flags);

bool paging_map_kernel(uint64_t virt, uint64_t phys, uint64_t flags);

bool paging_translate(uint64_t virt, uint64_t *phys);

bool paging_unmap(uint64_t virt, uint64_t *phys);

bool paging_unmap_kernel(uint64_t virt, uint64_t *phys);

bool paging_user_accessible(uint64_t virt, uint64_t size, bool write);

bool paging_set_user(uint64_t virt, uint64_t size, bool user);

void *paging_map_mmio(uint64_t phys, uint64_t size);

#endif
