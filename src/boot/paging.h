/*
 * Builds the page tables the kernel starts with:
 *   - physical memory [0, identity_limit) identity-mapped with 2 MiB pages,
 *     and mapped a second time at window_base (sharing the same tables),
 *   - the kernel image mapped at its link address with 4 KiB pages.
 * Everything is supervisor-only, read/write, executable; the kernel replaces
 * these tables with its own once it manages memory itself.
 */
#ifndef SIXTYFOUR_PAGING_H
#define SIXTYFOUR_PAGING_H

#include "boot/efi.h"

uint64_t paging_build(EFI_BOOT_SERVICES *bs, uint64_t identity_limit, uint64_t window_base,
                      uint64_t kernel_virt, uint64_t kernel_phys, uint64_t kernel_size);

void paging_activate(uint64_t pml4);

#endif
