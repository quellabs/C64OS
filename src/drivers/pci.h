/*
 * PCI bus: finds the devices on the PCI (and PCI Express) buses and reads
 * their configuration space, through the legacy I/O ports 0xCF8/0xCFC that
 * every PC has. (The memory-mapped PCI Express interface, which reaches the
 * extended configuration space, can come later.)
 */
#ifndef SIXTYFOUR_PCI_H
#define SIXTYFOUR_PCI_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t  bus, dev, fn;   /* where it is: written as bus:dev.fn */
    uint16_t vendor, device; /* IDs, as assigned by the PCI-SIG and the vendor */
    uint8_t  class_code, subclass, prog_if, revision;
} pci_device_t;

uint32_t pci_read32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t offset);

void pci_write32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t offset, uint32_t value);

uint64_t pci_bar_address(const pci_device_t *device, int index);

void pci_enable_device(const pci_device_t *device);

/* Called by pci_enumerate for each device; context is passed through. */
typedef void (*pci_visit_t)(const pci_device_t *device, void *context);
void         pci_enumerate(pci_visit_t visit, void *context);

size_t pci_find_class(uint8_t class_code, uint8_t subclass, uint8_t prog_if, pci_device_t *list,
                      size_t max);

const char *pci_class_name(const pci_device_t *device);

const char *pci_vendor_name(uint16_t vendor);

#endif
