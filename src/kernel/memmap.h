/*
 * The public memory map: the lower half of the address space, with the same
 * areas at the same addresses on every PC. Every task has a lower half of
 * its own, in its address space: the same addresses, but its own memory.
 * See docs/memory-map.md.
 */
#ifndef SIXTYFOUR_MEMMAP_H
#define SIXTYFOUR_MEMMAP_H

#include <stdbool.h>
#include "shared/boot_info.h"
#include "shared/kernal.h"

#define MEMMAP_KERNAL_TABLE KERNAL_TABLE       /* KERNAL jump table, one page */
#define MEMMAP_BASIC_BASE   0x01000000ULL      /* BASIC area */
#define MEMMAP_BASIC_SIZE   0x01000000ULL      /* 16 MiB */
#define MEMMAP_ROM_BASE     0x02000000ULL      /* BASIC's "ROM": its image, then its stack */
#define MEMMAP_ROM_SIZE     0x02000000ULL      /* 32 MiB, up to 0x04000000 (then reserved) */
#define MEMMAP_STACK_SIZE   0x00100000ULL      /* BASIC's stack: its area's top 1 MiB */
#define MEMMAP_PROGRAM_BASE 0x100000000ULL     /* a .PRG's code and data, then its heap */
#define MEMMAP_LOAD_BASE    0x400000000000ULL  /* a .PRG file while it is loaded (64 TiB) */
#define MEMMAP_PROGRAM_TOP  0x7FFFFFFFF000ULL  /* a .PRG's stack ends here, under 128 TiB */
#define MEMMAP_SCREEN_REGS  SCREEN_REGS_BASE   /* screen registers, one page */
#define MEMMAP_SCREEN_TEXT  SCREEN_TEXT_BASE   /* text memory */
#define MEMMAP_SCREEN_BMP   SCREEN_BITMAP_BASE /* bitmap */
#define MEMMAP_DEVICES_BASE 0xF0000000ULL      /* device registers (not memory) */
#define MEMMAP_DEVICES_SIZE 0x00100000ULL

/* The framebuffer, in the upper half: the kernel draws on it whichever
 * task is running. */
#define MEMMAP_FB_BASE 0xFFFFC07FF0000000ULL
#define MEMMAP_FB_MAX  0x10000000ULL /* room for up to 256 MiB */

void memmap_init(const boot_info_t *bi);

bool memmap_add(uint64_t base, uint64_t size, uint64_t flags);
void memmap_remove(uint64_t base, uint64_t size);

#endif
