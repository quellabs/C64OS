/*
 * USB hubs: the class driver that finds the devices plugged into a hub
 * (USB 2.0 spec, chapter 11; USB 3.2 spec, chapter 10).
 *
 * It selects the hub's configuration, reads its hub descriptor, tells the
 * controller the device is a hub, powers the ports, and resets each port
 * that has a device on it. The controller driver then sets up that device
 * like one on a root port (usb_bus_t's attach_child), which may be a hub
 * again. This happens once, at start-up; the hub's status change endpoint
 * is not used, so devices plugged in later are not seen.
 *
 * A USB 3 hub is two hubs in one: a SuperSpeed hub on a USB 3 root port
 * and a USB 2 hub on the matching USB 2 root port. Each is found and
 * scanned on its own; slower devices plug into the USB 2 half.
 */
#ifndef SIXTYFOUR_USBHUB_H
#define SIXTYFOUR_USBHUB_H

#include <stdbool.h>
#include "drivers/usb/usb.h"

bool usbhub_attach(const usb_bus_t *bus, const usb_device_t *device);

#endif
