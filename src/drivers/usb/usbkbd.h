/*
 * USB keyboards: the HID class driver for keyboards, in the boot protocol
 * (HID spec 1.11, appendix B), which every USB keyboard offers so that a
 * PC's firmware can read it without understanding report descriptors.
 *
 * Each report lists the modifier keys and up to six keys held down; a key
 * that was not in the last report has just been pressed. Keys go into the
 * shared key buffer (keyboard.h) as the PS/2 driver puts them there: a US
 * layout with Shift and Caps Lock, ESC as KEY_CLEAR, Ctrl with a letter as
 * KEY_CTRL. USB keyboards do not
 * repeat keys themselves, so a held key is repeated here: after half a
 * second, 30 times a second.
 */
#ifndef SIXTYFOUR_USBKBD_H
#define SIXTYFOUR_USBKBD_H

#include <stdbool.h>
#include <stddef.h>
#include "drivers/usb/usb.h"

bool   usbkbd_attach(const usb_bus_t *bus);
void   usbkbd_tick(void);
size_t usbkbd_count(void);

#endif
