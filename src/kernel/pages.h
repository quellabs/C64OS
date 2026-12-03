/*
 * Physical page allocator: hands out 4 KiB pages of RAM, one at a time or as
 * physically contiguous runs (which DMA-capable devices will need).
 *
 * It keeps one bit per page in a bitmap (1 = in use or not RAM), filled from
 * the boot memory map. Free RAM and the memory the firmware's boot services
 * held are available; the kernel image, boot info, memory map and the
 * loader's page tables stay reserved, and so does physical page 0, so that 0
 * can mean "no page".
 *
 * Addresses are physical. The kernel reaches the memory through
 * phys_to_virt (arch/x86_64/paging.h).
 */
#ifndef C64OS_PAGES_H
#define C64OS_PAGES_H

#include <stdint.h>
#include "shared/boot_info.h"

#define PAGE_SIZE 4096

/* Builds the bitmap from the boot memory map. Call once, after the kernel's
 * own GDT and IDT are loaded (the firmware's live in boot-services memory). */
void pages_init(const boot_info_t *bi);

/* Allocates count contiguous pages and returns the address of the first, or
 * 0 if no run that long is free. The contents are not cleared. */
uint64_t page_alloc(uint64_t count);

/* Returns count pages starting at addr. Panics if any of them is not in use. */
void page_free(uint64_t addr, uint64_t count);

/* Number of free pages. */
uint64_t pages_free(void);

#endif
