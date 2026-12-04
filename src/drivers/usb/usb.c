#include "drivers/usb/usb.h"
#include "drivers/usb/usbhub.h"
#include "drivers/usb/usbkbd.h"
#include "drivers/usb/usbmsc.h"
#include "drivers/usb/xhci.h"
#include "drivers/timer.h"
#include "lib/lib.h"

/* Standard requests and descriptor types (USB 2.0 spec, 9.4 and table 9-5). */
#define REQUEST_GET_DESCRIPTOR 6
#define DIR_IN_STANDARD_DEVICE 0x80

#define STRING_MAX 255 /* a string descriptor's largest size */

static usb_device_t devices[USB_MAX_DEVICES];
static size_t       device_count;
static size_t       controller_count;

static void usb_tick(void);

/**
 * Finds the USB host controllers and the devices on their ports. Needs the
 * timer running (for timeouts and the waits USB requires).
 *
 * @param alloc  supplies pages for the controllers' rings and buffers
 * @return       number of controllers started
 */
int usb_init(usb_page_alloc_t alloc) {
    controller_count = (size_t)xhci_init(alloc);
    if (controller_count > 0) {
        timer_add_tick_hook(usb_tick);
    }
    return (int)controller_count;
}

/**
 * The number of host controllers started.
 *
 * @return  the count
 */
size_t usb_controller_count(void) {
    return controller_count;
}

/**
 * The number of devices found.
 *
 * @return  the count
 */
size_t usb_device_count(void) {
    return device_count;
}

/**
 * A device found, in the order they were found.
 *
 * @param i  its number, from 0
 * @return   the device, or NULL past the last
 */
const usb_device_t *usb_device_get(size_t i) {
    return i < device_count ? &devices[i] : NULL;
}

/**
 * Reads a descriptor with GET_DESCRIPTOR.
 *
 * @param bus      the device
 * @param type     USB_DESC_*
 * @param index    which one of that type
 * @param lang     language ID, for strings; else 0
 * @param buf      receives it
 * @param length   how many bytes to read at most
 * @return         false if the transfer failed
 */
static bool get_descriptor(const usb_bus_t *bus, uint8_t type, uint8_t index, uint16_t lang,
                           void *buf, uint16_t length) {
    usb_setup_t setup = {
        .request_type = DIR_IN_STANDARD_DEVICE,
        .request      = REQUEST_GET_DESCRIPTOR,
        .value        = (uint16_t)(type << 8 | index),
        .index        = lang,
        .length       = length,
    };
    return bus->control_in(bus->context, &setup, buf);
}

/**
 * Sends a request that moves no data, such as SET_CONFIGURATION.
 *
 * @param bus      the device
 * @param type     bmRequestType: direction, type and recipient
 * @param request  bRequest
 * @param value    wValue
 * @param index    wIndex
 * @return         false if the device refused or did not answer
 */
bool usb_request(const usb_bus_t *bus, uint8_t type, uint8_t request, uint16_t value,
                 uint16_t index) {
    usb_setup_t setup = { type, request, value, index, 0 };
    uint8_t     none;
    return bus->control_in(bus->context, &setup, &none);
}

/**
 * Reads a little-endian 16-bit value.
 *
 * @param p  its first byte
 * @return   the value
 */
static uint16_t le16(const uint8_t *p) {
    return (uint16_t)(p[0] | p[1] << 8);
}

/**
 * Reads the device's first configuration descriptor, with the interface,
 * endpoint and class descriptors that follow it.
 *
 * @param bus    the device
 * @param buf    receives it (USB_CONFIG_MAX bytes)
 * @param total  receives how many bytes were read
 * @return       false if it could not be read
 */
bool usb_read_config(const usb_bus_t *bus, uint8_t *buf, uint16_t *total) {
    /* The first 9 bytes give the whole configuration's length (bytes 2-3). */
    if (!get_descriptor(bus, USB_DESC_CONFIGURATION, 0, 0, buf, 9)) {
        return false;
    }
    *total = le16(buf + 2);
    *total = *total > USB_CONFIG_MAX ? USB_CONFIG_MAX : *total;
    return *total >= 9 && get_descriptor(bus, USB_DESC_CONFIGURATION, 0, 0, buf, *total);
}

/**
 * Takes the class of the device's first interface, for a device that says
 * its class is defined per interface (device class 0): most do.
 *
 * @param bus     the device
 * @param device  the device; its class fields are filled in
 */
static void read_interface_class(const usb_bus_t *bus, usb_device_t *device) {
    static uint8_t buf[USB_CONFIG_MAX];
    uint16_t       total;
    if (!usb_read_config(bus, buf, &total)) {
        return;
    }

    /* Walk the descriptors, each starting with its length and type, to the
     * first interface descriptor (USB 2.0 spec, table 9-12). */
    for (uint16_t off = 0; off + 9 <= total && buf[off] >= 2; off += buf[off]) {
        if (buf[off + 1] == USB_DESC_INTERFACE) {
            device->class_code = buf[off + 5];
            device->subclass   = buf[off + 6];
            device->protocol   = buf[off + 7];
            return;
        }
    }
}

/**
 * Reads a string descriptor as plain ASCII: other characters become '?'.
 *
 * @param bus      the device
 * @param index    the string's index; 0 means the device has none
 * @param lang     the language ID to ask for
 * @param out      receives the text, NUL-terminated (USB_NAME_MAX + 1 bytes)
 */
static void read_string(const usb_bus_t *bus, uint8_t index, uint16_t lang, char *out) {
    static uint8_t buf[STRING_MAX];

    out[0] = '\0';
    if (index == 0 || !get_descriptor(bus, USB_DESC_STRING, index, lang, buf, STRING_MAX)) {
        return;
    }

    /* After the length and type come UTF-16LE characters (table 9-16). */
    size_t n = 0;
    for (size_t i = 2; i + 1 < buf[0] && n < USB_NAME_MAX; i += 2) {
        uint16_t c = le16(buf + i);
        out[n++]   = c >= 0x20 && c < 0x7F ? (char)c : '?';
    }

    /* Drop the trailing spaces some devices pad their names with. */
    while (n > 0 && out[n - 1] == ' ') {
        n--;
    }
    out[n] = '\0';
}

/**
 * Reads the manufacturer and product names, in the device's first
 * language (string descriptor 0 lists the languages).
 *
 * @param bus      the device
 * @param desc     the device descriptor
 * @param device   the device; its names are filled in
 */
static void read_names(const usb_bus_t *bus, const uint8_t *desc, usb_device_t *device) {
    uint8_t langs[4];

    if (desc[14] == 0 && desc[15] == 0) {
        return; /* no manufacturer or product string */
    }
    if (!get_descriptor(bus, USB_DESC_STRING, 0, 0, langs, sizeof langs) || langs[0] < 4) {
        return;
    }
    uint16_t lang = le16(langs + 2);
    read_string(bus, desc[14], lang, device->manufacturer);
    read_string(bus, desc[15], lang, device->name);
}

/**
 * Reads what a device is: its device descriptor (IDs, class), the class of
 * its first interface if the device leaves that to its interfaces, and its
 * names. The device must have an address; its port, speed and controller
 * are filled in by the caller.
 *
 * @param bus      the device
 * @param device   receives the description
 * @return         false if not even the device descriptor could be read
 */
static bool describe(const usb_bus_t *bus, usb_device_t *device) {
    uint8_t desc[18];
    if (!get_descriptor(bus, USB_DESC_DEVICE, 0, 0, desc, sizeof desc)) {
        return false;
    }

    /* The device descriptor's fields (USB 2.0 spec, table 9-8). */
    device->usb_version = le16(desc + 2);
    device->class_code  = desc[4];
    device->subclass    = desc[5];
    device->protocol    = desc[6];
    device->vendor      = le16(desc + 8);
    device->product     = le16(desc + 10);

    if (device->class_code == 0) {
        read_interface_class(bus, device);
    }
    read_names(bus, desc, device);
    return true;
}

/**
 * Sets up a device a controller driver found: reads what it is, adds it to
 * the device list and offers it to the class drivers. Devices past
 * USB_MAX_DEVICES are left out.
 *
 * @param bus     the device, with an address
 * @param device  its port, speed and controller; the rest is filled in
 */
void usb_setup_device(const usb_bus_t *bus, usb_device_t *device) {
    if (device_count == USB_MAX_DEVICES || !describe(bus, device)) {
        return;
    }

    /* Listed before a hub driver adds the devices behind it, so that a hub
     * comes before its devices. */
    usb_device_t *listed = &devices[device_count++];
    *listed              = *device;
    listed->in_use       = usbkbd_attach(bus) || usbhub_attach(bus, listed) || usbmsc_attach(bus);
}

/**
 * Waits a number of milliseconds, at least one timer tick (USB's waits:
 * after a reset, for power to settle, between retries).
 *
 * @param ms  how long
 */
void usb_delay_ms(uint32_t ms) {
    uint64_t end = timer_ticks() + ms * TIMER_HZ / 1000 + 1;
    while (timer_ticks() < end) {
        __asm__ volatile("pause");
    }
}

/**
 * Writes a number of at most two digits.
 *
 * @param out    where to write it
 * @param value  the number, below 100
 * @return       just past the last digit
 */
static char *put_small(char *out, uint32_t value) {
    if (value >= 10) {
        *out++ = (char)('0' + value / 10);
    }
    *out++ = (char)('0' + value % 10);
    return out;
}

/**
 * Names where a device is plugged in, for SHOW USB: the controller, the
 * root port, and the hub ports on the way, such as "1-4.2".
 *
 * @param device  the device
 * @param out     receives the name (USB_PORT_NAME + 1 bytes)
 */
void usb_port_name(const usb_device_t *device, char *out) {
    out    = put_small(out, device->controller);
    *out++ = '-';
    out    = put_small(out, device->port);

    /* One hub port per 4 bits of the route, nearest the root first. */
    for (uint32_t route = device->route; route & 0xF; route >>= 4) {
        *out++ = '.';
        out    = put_small(out, route & 0xF);
    }
    *out = 0;
}

/**
 * Runs on every timer tick: takes in what the devices sent, and lets the
 * class drivers do their timed work (key repeat).
 */
static void usb_tick(void) {
    xhci_poll();
    usbkbd_tick();
}

/**
 * The name of a HID device's type: keyboards and mice say so in their
 * boot-interface protocol (HID spec 1.11, 4.3).
 *
 * @param device  a HID device
 * @return        "KEYBOARD", "MOUSE" or "HID"
 */
static const char *hid_name(const usb_device_t *device) {
    if (device->subclass == 1 && device->protocol == 1) {
        return "KEYBOARD";
    }
    if (device->subclass == 1 && device->protocol == 2) {
        return "MOUSE";
    }
    return "HID";
}

/**
 * The name of a device's class (the USB-IF's class codes).
 *
 * @param device  the device
 * @return        the name, or NULL for a class without one here
 */
const char *usb_class_name(const usb_device_t *device) {
    switch (device->class_code) {
    case 0x01:
        return "AUDIO";
    case 0x02:
        return "COMMUNICATIONS";
    case 0x03:
        return hid_name(device);
    case 0x06:
        return "IMAGE";
    case 0x07:
        return "PRINTER";
    case 0x08:
        return "MASS STORAGE";
    case 0x09:
        return "HUB";
    case 0x0A:
        return "CDC DATA";
    case 0x0B:
        return "SMART CARD";
    case 0x0E:
        return "VIDEO";
    case 0x10:
        return "AUDIO/VIDEO";
    case 0xDC:
        return "DIAGNOSTIC";
    case 0xE0:
        return "WIRELESS";
    case 0xEF:
        return "MISCELLANEOUS";
    case 0xFE:
        return "APPLICATION";
    case 0xFF:
        return "VENDOR SPECIFIC";
    default:
        return NULL;
    }
}

/**
 * A port speed as text.
 *
 * @param speed  USB_SPEED_*
 * @return       such as "480M", or "?" for an unknown speed
 */
const char *usb_speed_name(uint8_t speed) {
    switch (speed) {
    case USB_SPEED_LOW:
        return "1.5M";
    case USB_SPEED_FULL:
        return "12M";
    case USB_SPEED_HIGH:
        return "480M";
    case USB_SPEED_SUPER:
        return "5G";
    case USB_SPEED_SUPER_PLUS:
        return "10G";
    default:
        return "?";
    }
}
