#ifndef SIXTYFOUR_KERNEL_H
#define SIXTYFOUR_KERNEL_H

#include "shared/abi.h"
#include "shared/boot_info.h"

#define SIXTYFOUR_VERSION "0.6"

/* What the loader handed over, through the physical memory window; valid
 * for the kernel's whole lifetime (it lives in LOADER_DATA memory, which the
 * kernel never reuses). Addresses inside it are physical. */
extern const boot_info_t *boot_info;

ASM_CALL __attribute__((noreturn)) void kernel_main(uint64_t boot_info_phys);

#endif
