/*
 * PCI bus: finds the devices on the PCI (and PCI Express) buses and reads
 * their configuration space, through the legacy I/O ports 0xCF8/0xCFC that
 * every PC has. (The memory-mapped PCI Express interface, which reaches the
 * extended configuration space, can come later.)
 */
#ifndef C64OS_PCI_H
#define C64OS_PCI_H

#include <stdint.h>

typedef struct {
    uint8_t  bus, dev, fn;          /* where it is: written as bus:dev.fn */
    uint16_t vendor, device;        /* IDs, as assigned by the PCI-SIG and the vendor */
    uint8_t  class_code, subclass, prog_if, revision;
} pci_device_t;

/* Reads a 32-bit register from a device's configuration space (offset is
 * rounded down to a multiple of 4). */
uint32_t pci_read32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t offset);

/* Calls visit for every device found, in bus:dev.fn order. */
typedef void (*pci_visit_t)(const pci_device_t *device, void *context);
void pci_enumerate(pci_visit_t visit, void *context);

/* A readable name for the device's type ("USB CONTROLLER (XHCI)"), or NULL
 * if the class is not one we know. */
const char *pci_class_name(const pci_device_t *device);

/* The vendor's name for well-known vendor IDs ("INTEL"), or NULL. */
const char *pci_vendor_name(uint16_t vendor);

#endif
