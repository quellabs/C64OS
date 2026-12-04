/*
 * NVMe driver: SSDs on the PCI Express bus (M.2 and U.2 drives).
 *
 * Finds every NVMe controller, sets up one admin and one I/O queue pair on
 * each, and adds each namespace (normally one per drive) to the drive list.
 * Reads only, for now, and by polling: commands are waited for, one at a
 * time, without interrupts. Data goes through a small bounce buffer, so the
 * caller's buffer can be any kernel memory.
 */
#ifndef SIXTYFOUR_NVME_H
#define SIXTYFOUR_NVME_H

#include <stdint.h>

/* Supplies count physically contiguous pages (contents undefined): returns
 * the physical address of the first, or 0 if memory has run out. */
typedef uint64_t (*nvme_page_alloc_t)(uint64_t count);

int nvme_init(nvme_page_alloc_t alloc);

#endif
