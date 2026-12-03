/*
 * The public memory map: the lower half of the address space, with the same
 * areas at the same addresses on every PC. See docs/memory-map.md.
 */
#ifndef C64OS_MEMMAP_H
#define C64OS_MEMMAP_H

#include "shared/boot_info.h"

#define MEMMAP_BASIC_BASE    0x00010000ULL      /* BASIC area */
#define MEMMAP_BASIC_SIZE    0x01000000ULL      /* 16 MiB */
#define MEMMAP_FB_BASE       0xE0000000ULL      /* framebuffer */
#define MEMMAP_FB_MAX        0x10000000ULL      /* room for up to 256 MiB */
#define MEMMAP_DEVICES_BASE  0xF0000000ULL      /* device registers (not memory) */
#define MEMMAP_DEVICES_SIZE  0x00100000ULL

/* Takes over the page tables, removes the loader's identity map and maps the
 * areas above. Needs the page allocator; panics if memory runs out. */
void memmap_init(const boot_info_t *bi);

#endif
