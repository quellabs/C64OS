/*
 * xHCI driver: USB host controllers of the eXtensible Host Controller
 * Interface (the USB 3 controller of every modern PC; it runs USB 1 and 2
 * devices too).
 *
 * Takes each controller over from the firmware, resets it, and finds the
 * devices on its root ports: resets each port that has one, gives the
 * device a slot and an address, and has usb_describe read its descriptors.
 * Everything is polled, one command or transfer at a time, without
 * interrupts.
 */
#ifndef C64OS_XHCI_H
#define C64OS_XHCI_H

#include "drivers/usb/usb.h"

int xhci_init(usb_page_alloc_t alloc);

#endif
