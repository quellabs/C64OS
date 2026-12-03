#ifndef C64OS_KERNEL_H
#define C64OS_KERNEL_H

#include "shared/boot_info.h"

#define C64OS_VERSION "0.4"

/* What the loader handed over; valid for the kernel's whole lifetime
 * (it lives in LOADER_DATA memory, which the kernel never reuses). */
extern const boot_info_t *boot_info;

/* Called by kernel_entry (arch/x86_64/entry.asm) on the kernel stack. */
__attribute__((noreturn)) void kernel_main(const boot_info_t *info);

#endif
