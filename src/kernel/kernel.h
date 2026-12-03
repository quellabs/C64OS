#ifndef C64OS_KERNEL_H
#define C64OS_KERNEL_H

#include "shared/boot_info.h"

#define C64OS_VERSION "0.6"

/* What the loader handed over, through the physical memory window; valid
 * for the kernel's whole lifetime (it lives in LOADER_DATA memory, which the
 * kernel never reuses). Addresses inside it are physical. */
extern const boot_info_t *boot_info;

/* Called by kernel_entry (arch/x86_64/entry.asm) on the kernel stack, with
 * the physical address of the boot info. */
__attribute__((noreturn)) void kernel_main(uint64_t boot_info_phys);

#endif
