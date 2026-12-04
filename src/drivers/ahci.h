/*
 * AHCI driver: SATA disks and SSDs, on the AHCI controller that PC chipsets
 * have for their SATA ports.
 *
 * Finds every AHCI controller, takes it over from the firmware, and adds
 * each port with an ATA disk on it to the drive list. Reads only, for now,
 * and by polling: one command at a time (command slot 0), waited for
 * without interrupts. Data goes through a bounce buffer per port, so the
 * caller's buffer can be any kernel memory. CD/DVD drives (ATAPI) and port
 * multipliers are not supported.
 */
#ifndef SIXTYFOUR_AHCI_H
#define SIXTYFOUR_AHCI_H

#include <stdint.h>

/* Supplies count physically contiguous pages (contents undefined): returns
 * the physical address of the first, or 0 if memory has run out. */
typedef uint64_t (*ahci_page_alloc_t)(uint64_t count);

int ahci_init(ahci_page_alloc_t alloc);

#endif
