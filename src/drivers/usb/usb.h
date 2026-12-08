/*
 * USB: the devices on the USB host controllers.
 *
 * A host controller's extension (XHCI.KXT) finds what is plugged into its
 * ports, gives each device an address and adds it here (usb_add). The
 * core reads the device's descriptors, through control transfers sent to
 * the host controller as requests, lists the device (for SHOW USB) and
 * offers it to the extensions, which match it by class or IDs: keyboards,
 * hubs and storage such as USB sticks. The hub extension has the host
 * controller set up the devices on a hub's ports (CMD_USB_ATTACH), which
 * come back here the same way, so hubs behind hubs work too. All of this
 * happens once, at start-up: devices plugged in later are not seen.
 *
 * Class extensions talk to their device only through requests (shared/kxt.h):
 * the KERNAL passes a USB command for a USB device on to its host
 * controller's extension.
 */
#ifndef SIXTYFOUR_USB_H
#define SIXTYFOUR_USB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "shared/kxt.h"

#define USB_PORT_NAME 20 /* longest usb_port_name, such as "4-15.15.15.15.15" */

device_t *usb_add(device_t *host, const usb_place_t *place, void *unit);
bool      usb_control(device_t *device, const usb_setup_t *setup, void *data);
bool usb_request(device_t *device, uint8_t type, uint8_t request, uint16_t value, uint16_t index);
bool usb_read_config(device_t *device, uint8_t *buf, uint16_t *total);

size_t          usb_controller_count(void);
size_t          usb_device_count(void);
const device_t *usb_device_get(size_t i);

void        usb_port_name(const device_t *device, char *out);
const char *usb_class_name(const device_t *device);
const char *usb_speed_name(uint8_t speed);

#endif
