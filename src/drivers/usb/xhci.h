/*
 * xHCI driver: USB host controllers of the eXtensible Host Controller
 * Interface (the USB 3 controller of every modern PC; it runs USB 1 and 2
 * devices too).
 *
 * Takes each controller over from the firmware, resets it, and finds the
 * devices on its root ports: resets each port that has one, gives the
 * device a slot and an address, and hands it to usb_setup_device. The hub
 * driver brings the devices behind a hub back here (attach_child), to be
 * set up with their route and, if they need one, a hub's TT. Class
 * drivers may open an interrupt IN endpoint on a device (a keyboard's
 * reports). Everything is polled, without interrupts: during setup one
 * command or transfer at a time, afterwards xhci_poll on every timer tick.
 */
#ifndef SIXTYFOUR_XHCI_H
#define SIXTYFOUR_XHCI_H

#include "drivers/usb/usb.h"

int  xhci_init(usb_page_alloc_t alloc);
void xhci_poll(void);

#endif
