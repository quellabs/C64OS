/*
 * USB: the devices found on the USB host controllers.
 *
 * The controller drivers (xhci.c) find what is plugged into their ports,
 * give each device an address, and let usb_describe read its descriptors
 * through the device's control endpoint. The result is a list of devices
 * with their IDs, class and names, for SHOW USB. Devices behind a hub are
 * not found yet (the hub itself is listed), and no device is used yet:
 * keyboards, mice and storage need class drivers, which come later.
 */
#ifndef C64OS_USB_H
#define C64OS_USB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USB_MAX_DEVICES 32
#define USB_NAME_MAX    40 /* longest product or manufacturer name kept */

/* Port speeds, as xHCI reports them in PORTSC (xHCI spec, table 7-13). */
enum {
    USB_SPEED_FULL = 1,  /* 12 Mbit/s, USB 1.1 */
    USB_SPEED_LOW,       /* 1.5 Mbit/s, USB 1.1 */
    USB_SPEED_HIGH,      /* 480 Mbit/s, USB 2.0 */
    USB_SPEED_SUPER,     /* 5 Gbit/s, USB 3.0 */
    USB_SPEED_SUPER_PLUS /* 10 Gbit/s, USB 3.1 */
};

/* A device found on a root port. */
typedef struct {
    uint8_t  controller;                     /* which host controller, from 1 */
    uint8_t  port;                           /* which of its ports, from 1 */
    uint8_t  speed;                          /* USB_SPEED_* */
    uint16_t usb_version;                    /* bcdUSB from the device descriptor, such as 0x0200 */
    uint16_t vendor, product;                /* IDs */
    uint8_t  class_code, subclass, protocol; /* the device's class, or its first interface's */
    char     manufacturer[USB_NAME_MAX + 1];
    char     name[USB_NAME_MAX + 1]; /* the product name; may be empty */
} usb_device_t;

/* A SETUP packet: the first stage of a control transfer (USB 2.0 spec, 9.3). */
typedef struct __attribute__((packed)) {
    uint8_t  request_type;
    uint8_t  request;
    uint16_t value;
    uint16_t index;
    uint16_t length;
} usb_setup_t;

/* A device's control endpoint, as a controller driver offers it: in() runs
 * a control transfer that reads (or moves no data) and copies what came in
 * to data, at most setup->length bytes (4096 at most). */
typedef struct {
    bool  (*in)(void *context, const usb_setup_t *setup, void *data);
    void *context;
} usb_control_t;

/* Supplies count physically contiguous pages (contents undefined): returns
 * the physical address of the first, or 0 if memory has run out. */
typedef uint64_t (*usb_page_alloc_t)(uint64_t count);

int                 usb_init(usb_page_alloc_t alloc);
size_t              usb_controller_count(void);
size_t              usb_device_count(void);
const usb_device_t *usb_device_get(size_t i);

bool usb_describe(const usb_control_t *control, usb_device_t *device);
void usb_add_device(const usb_device_t *device);

const char *usb_class_name(const usb_device_t *device);
const char *usb_speed_name(uint8_t speed);

#endif
