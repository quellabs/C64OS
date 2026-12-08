#include "drivers/usb/usb.h"
#include "drivers/kxt.h"
#include "lib/lib.h"

/* Standard requests and descriptor types (USB 2.0 spec, 9.4 and table 9-5). */
#define REQUEST_GET_DESCRIPTOR 6
#define DIR_IN_STANDARD_DEVICE 0x80

/* The class of a USB host controller: serial bus, USB. */
#define CLASS_SERIAL_BUS 0x0C
#define SUBCLASS_USB     0x03

#define STRING_MAX 255 /* a string descriptor's largest size */

/**
 * The number of host controllers an extension took.
 *
 * @return  the count
 */
size_t usb_controller_count(void) {
    size_t count = 0;
    for (size_t i = 0; i < kxt_device_count(); i++) {
        const device_t *d = kxt_device_get(i);
        count += d->bus == DEVICE_PCI && d->class_code == CLASS_SERIAL_BUS
                 && d->subclass == SUBCLASS_USB && d->extension;
    }
    return count;
}

/**
 * The number of USB devices found.
 *
 * @return  the count
 */
size_t usb_device_count(void) {
    size_t count = 0;
    for (size_t i = 0; i < kxt_device_count(); i++) {
        count += kxt_device_get(i)->bus == DEVICE_USB;
    }
    return count;
}

/**
 * A USB device found, in the order they were found.
 *
 * @param i  its number among the USB devices, from 0
 * @return   the device, or NULL past the last
 */
const device_t *usb_device_get(size_t i) {
    for (size_t n = 0; n < kxt_device_count(); n++) {
        const device_t *d = kxt_device_get(n);
        if (d->bus == DEVICE_USB && i-- == 0) {
            return d;
        }
    }
    return NULL;
}

/**
 * Runs a control transfer that reads (or moves no data): a request to the
 * device's host controller.
 *
 * @param device  the device
 * @param setup   the SETUP packet
 * @param data    receives what came in, at most setup->length bytes (4096
 *                at most); may be NULL when that is 0
 * @return        false if the device refused or did not answer
 */
bool usb_control(device_t *device, const usb_setup_t *setup, void *data) {
    io_request_t request = {
        .device = device, .command = CMD_USB_CONTROL, .length = setup->length, .data = data
    };
    memcpy(&request.offset, setup, sizeof *setup);
    return kxt_do_io(&request) == IO_OK;
}

/**
 * Reads a descriptor with GET_DESCRIPTOR.
 *
 * @param device   the device
 * @param type     USB_DESC_*
 * @param index    which one of that type
 * @param lang     language ID, for strings; else 0
 * @param buf      receives it
 * @param length   how many bytes to read at most
 * @return         false if the transfer failed
 */
static bool get_descriptor(device_t *device, uint8_t type, uint8_t index, uint16_t lang, void *buf,
                           uint16_t length) {
    usb_setup_t setup = {
        .request_type = DIR_IN_STANDARD_DEVICE,
        .request      = REQUEST_GET_DESCRIPTOR,
        .value        = (uint16_t)(type << 8 | index),
        .index        = lang,
        .length       = length,
    };
    return usb_control(device, &setup, buf);
}

/**
 * Sends a request that moves no data, such as SET_CONFIGURATION.
 *
 * @param device   the device
 * @param type     bmRequestType: direction, type and recipient
 * @param request  bRequest
 * @param value    wValue
 * @param index    wIndex
 * @return         false if the device refused or did not answer
 */
bool usb_request(device_t *device, uint8_t type, uint8_t request, uint16_t value, uint16_t index) {
    usb_setup_t setup = { type, request, value, index, 0 };
    return usb_control(device, &setup, NULL);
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
 * @param device  the device
 * @param buf    receives it (USB_CONFIG_MAX bytes)
 * @param total  receives how many bytes were read
 * @return       false if it could not be read
 */
bool usb_read_config(device_t *device, uint8_t *buf, uint16_t *total) {
    /* The first 9 bytes give the whole configuration's length (bytes 2-3). */
    if (!get_descriptor(device, USB_DESC_CONFIGURATION, 0, 0, buf, 9)) {
        return false;
    }
    *total = le16(buf + 2);
    *total = *total > USB_CONFIG_MAX ? USB_CONFIG_MAX : *total;
    return *total >= 9 && get_descriptor(device, USB_DESC_CONFIGURATION, 0, 0, buf, *total);
}

/**
 * Reads the classes of the device's interfaces, for matching extensions to
 * it; a device that says its class is defined per interface (device class
 * 0, as most do) takes its first interface's class as its own.
 *
 * @param device  the device; its interface classes are filled in
 */
static void read_interfaces(device_t *device) {
    static uint8_t buf[USB_CONFIG_MAX];
    uint16_t       total;
    if (!usb_read_config(device, buf, &total)) {
        return;
    }

    /* Walk the descriptors, each starting with its length and type, to the
     * interface descriptors (USB 2.0 spec, table 9-12). An interface with
     * alternate settings is counted once. */
    for (uint16_t off = 0; off + 9 <= total && buf[off] >= 2; off += buf[off]) {
        const uint8_t *d = buf + off;
        if (d[1] == USB_DESC_INTERFACE && d[3] == 0
            && device->interface_count < DEVICE_INTERFACES_MAX) {
            memcpy(device->interfaces[device->interface_count++], d + 5, 3);
        }
    }
    if (device->class_code == 0 && device->interface_count > 0) {
        device->class_code = device->interfaces[0][0];
        device->subclass   = device->interfaces[0][1];
        device->prog_if    = device->interfaces[0][2];
    }
}

/**
 * Reads a string descriptor as plain ASCII: other characters become '?'.
 *
 * @param device   the device
 * @param index    the string's index; 0 means the device has none
 * @param lang     the language ID to ask for
 * @param out      receives the text, NUL-terminated (DEVICE_NAME_MAX + 1 bytes)
 */
static void read_string(device_t *device, uint8_t index, uint16_t lang, char *out) {
    static uint8_t buf[STRING_MAX];

    out[0] = '\0';
    if (index == 0 || !get_descriptor(device, USB_DESC_STRING, index, lang, buf, STRING_MAX)) {
        return;
    }

    /* After the length and type come UTF-16LE characters (table 9-16). */
    size_t n = 0;
    for (size_t i = 2; i + 1 < buf[0] && n < DEVICE_NAME_MAX; i += 2) {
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
 * Reads the manufacturer and product names and the serial number, in the
 * device's first language (string descriptor 0 lists the languages). A
 * serial number becomes the device's ID.
 *
 * @param device  the device; its names (and ID) are filled in
 * @param desc    its device descriptor
 */
static void read_names(device_t *device, const uint8_t *desc) {
    static char serial[DEVICE_NAME_MAX + 1];
    uint8_t     langs[4];

    /* iManufacturer, iProduct, iSerialNumber (USB 2.0 spec, table 9-8). */
    if (desc[14] == 0 && desc[15] == 0 && desc[16] == 0) {
        return;
    }
    if (!get_descriptor(device, USB_DESC_STRING, 0, 0, langs, sizeof langs) || langs[0] < 4) {
        return;
    }
    uint16_t lang = le16(langs + 2);
    read_string(device, desc[14], lang, device->manufacturer);
    read_string(device, desc[15], lang, device->name);
    read_string(device, desc[16], lang, serial);
    if (serial[0]) {
        memcpy(device->id, serial, sizeof serial);
    }
}

/**
 * Reads what a device is: its device descriptor (IDs, class), its
 * interfaces' classes, and its names. Its ID is where it sits, unless it
 * has a serial number.
 *
 * @param device  the device, with its place, host and unit; the rest is
 *                filled in
 * @return        false if not even the device descriptor could be read
 */
static bool describe(device_t *device) {
    uint8_t desc[18];
    if (!get_descriptor(device, USB_DESC_DEVICE, 0, 0, desc, sizeof desc)) {
        return false;
    }

    /* The device descriptor's fields (USB 2.0 spec, table 9-8). */
    device->usb_version = le16(desc + 2);
    device->class_code  = desc[4];
    device->subclass    = desc[5];
    device->prog_if     = desc[6];
    device->vendor      = le16(desc + 8);
    device->product     = le16(desc + 10);

    memcpy(device->id, "USB ", 4);
    usb_port_name(device, device->id + 4);
    read_interfaces(device);
    read_names(device, desc);
    return true;
}

/**
 * Takes in a device a host controller's extension gave an address: reads
 * what it is, lists it and offers it to the extensions. A hub is listed
 * before its extension adds the devices behind it, so it comes first.
 *
 * @param host   the host controller
 * @param place  where the device is plugged in
 * @param unit   the host controller extension's handle for it
 * @return       the listed device, or NULL if it could not be read or the
 *               list is full
 */
device_t *usb_add(device_t *host, const usb_place_t *place, void *unit) {
    device_t device = { .bus = DEVICE_USB, .usb = *place, .host = host, .host_unit = unit };
    if (!describe(&device)) {
        return NULL;
    }

    device_t *listed = kxt_device_add(&device);
    if (listed) {
        kxt_bind(listed);
    }
    return listed;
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
void usb_port_name(const device_t *device, char *out) {
    out    = put_small(out, device->usb.controller);
    *out++ = '-';
    out    = put_small(out, device->usb.port);

    /* One hub port per 4 bits of the route, nearest the root first. */
    for (uint32_t route = device->usb.route; route & 0xF; route >>= 4) {
        *out++ = '.';
        out    = put_small(out, route & 0xF);
    }
    *out = 0;
}

/**
 * The name of a HID device's type: keyboards and mice say so in their
 * boot-interface protocol (HID spec 1.11, 4.3).
 *
 * @param device  a HID device
 * @return        "KEYBOARD", "MOUSE" or "HID"
 */
static const char *hid_name(const device_t *device) {
    if (device->subclass == 1 && device->prog_if == 1) {
        return "KEYBOARD";
    }
    if (device->subclass == 1 && device->prog_if == 2) {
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
const char *usb_class_name(const device_t *device) {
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
