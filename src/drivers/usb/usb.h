/*
 * USB: the devices found on the USB host controllers, and the class
 * drivers that use them.
 *
 * The controller drivers (xhci.c) find what is plugged into their ports,
 * give each device an address, and hand it to usb_setup_device as a
 * usb_bus_t: the device's control endpoint, plus a way to open interrupt
 * endpoints. usb_setup_device reads its descriptors into the device list
 * (for SHOW USB) and offers it to the class drivers; so far there is one,
 * for keyboards (usbkbd.c). Devices behind a hub are not found yet (the
 * hub itself is listed).
 *
 * Nothing interrupts: a timer tick hook polls the controllers 60 times a
 * second and passes incoming reports to the class drivers.
 */
#ifndef C64OS_USB_H
#define C64OS_USB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USB_MAX_DEVICES 32
#define USB_NAME_MAX    40   /* longest product or manufacturer name kept */
#define USB_CONFIG_MAX  1024 /* the most of a configuration descriptor read */

/* Port speeds, as xHCI reports them in PORTSC (xHCI spec, table 7-13). */
enum {
    USB_SPEED_FULL = 1,  /* 12 Mbit/s, USB 1.1 */
    USB_SPEED_LOW,       /* 1.5 Mbit/s, USB 1.1 */
    USB_SPEED_HIGH,      /* 480 Mbit/s, USB 2.0 */
    USB_SPEED_SUPER,     /* 5 Gbit/s, USB 3.0 */
    USB_SPEED_SUPER_PLUS /* 10 Gbit/s, USB 3.1 */
};

/* Descriptor types (USB 2.0 spec, table 9-5). */
#define USB_DESC_DEVICE        1
#define USB_DESC_CONFIGURATION 2
#define USB_DESC_STRING        3
#define USB_DESC_INTERFACE     4
#define USB_DESC_ENDPOINT      5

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
    bool     in_use;                 /* a class driver took it */
} usb_device_t;

/* A SETUP packet: the first stage of a control transfer (USB 2.0 spec, 9.3). */
typedef struct __attribute__((packed)) {
    uint8_t  request_type;
    uint8_t  request;
    uint16_t value;
    uint16_t index;
    uint16_t length;
} usb_setup_t;

/* An endpoint, as its endpoint descriptor gives it (USB 2.0 spec, table 9-13). */
typedef struct {
    uint8_t  address;    /* number in bits 0-3, bit 7 set for IN */
    uint16_t max_packet; /* bytes per packet */
    uint8_t  interval;   /* bInterval: how often to poll, in the speed's units */
} usb_endpoint_t;

/* Receives what came in on an interrupt endpoint, in the timer interrupt
 * (or with interrupts off). */
typedef void (*usb_report_t)(void *driver, const uint8_t *data, uint32_t length);

/* A device, as a controller driver offers it to USB and the class drivers.
 * control_in runs a control transfer that reads (or moves no data) and
 * copies what came in to data, at most setup->length bytes (4096 at most).
 * interrupt_in opens an interrupt IN endpoint: from then on, each report
 * that comes in is passed to report. Both return false on failure. */
typedef struct {
    bool  (*control_in)(void *context, const usb_setup_t *setup, void *data);
    bool  (*interrupt_in)(void *context, const usb_endpoint_t *endpoint, usb_report_t report,
                          void *driver);
    void *context;
} usb_bus_t;

/* Supplies count physically contiguous pages (contents undefined): returns
 * the physical address of the first, or 0 if memory has run out. */
typedef uint64_t (*usb_page_alloc_t)(uint64_t count);

int                 usb_init(usb_page_alloc_t alloc);
size_t              usb_controller_count(void);
size_t              usb_device_count(void);
const usb_device_t *usb_device_get(size_t i);

void usb_setup_device(const usb_bus_t *bus, usb_device_t *device);
bool usb_read_config(const usb_bus_t *bus, uint8_t *buf, uint16_t *total);
bool usb_request(const usb_bus_t *bus, uint8_t type, uint8_t request, uint16_t value,
                 uint16_t index);

const char *usb_class_name(const usb_device_t *device);
const char *usb_speed_name(uint8_t speed);

#endif
