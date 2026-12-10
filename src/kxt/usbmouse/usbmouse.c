/*
 * USB mice (USBMOUSE.KXT): the HID class extension for mice, and for tablets
 * that say where they point, such as QEMU's. It reads a mouse's report
 * descriptor (hid.h) rather than use the boot protocol, which has no wheel.
 *
 * As USBKBD.KXT, it keeps a request (CMD_USB_INTERRUPT_IN) waiting at the
 * host controller, whose reply brings a report. What it says goes to the
 * KERNAL (mouse_event), which keeps the place and draws the pointer.
 */
#include "kxt/usbmouse/hid.h"
#include "lib/lib.h"

#define MAX_MICE       4
#define REPORT_MAX     64   /* bytes of a report */
#define DESCRIPTOR_MAX 1024 /* bytes of a report descriptor */

/* Interface class, subclass and protocols (HID spec 4.1-4.3). */
#define CLASS_HID         3
#define SUBCLASS_BOOT     1
#define PROTOCOL_KEYBOARD 1
#define PROTOCOL_MOUSE    2

#define ENDPOINT_IN        0x80
#define ENDPOINT_INTERRUPT 3

/* Descriptor types and requests (HID spec 7.1, 7.2; USB 2.0 spec, 9.4). */
#define DESC_HID               0x21
#define DESC_REPORT            0x22
#define TYPE_STANDARD_DEVICE   0x00
#define TYPE_CLASS_INTERFACE   0x21
#define TYPE_INTERFACE_IN      0x81
#define REQUEST_GET_DESCRIPTOR 6
#define REQUEST_SET_CONFIG     9
#define REQUEST_SET_IDLE       0x0A
#define REQUEST_SET_PROTOCOL   0x0B
#define REPORT_PROTOCOL        1

/* An interface that may be a mouse, from the configuration descriptor. */
typedef struct {
    uint8_t        number;
    bool           hid, boot;
    uint16_t       descriptor; /* the length of its report descriptor */
    usb_endpoint_t endpoint;   /* its interrupt IN endpoint */
} interface_t;

typedef struct {
    hid_mouse_t  layout; /* where things are in its reports */
    io_request_t request;
    uint8_t      report[REPORT_MAX];
} mouse_t;

static const kxt_api_t *api;
static mouse_t          mice[MAX_MICE];
static size_t           mouse_count;

/**
 * The reply to a mouse's waiting request: a report came in. Hands it on
 * and sends the request again, to wait for the next. After a failure the
 * host controller has closed the endpoint, and the mouse lies still.
 *
 * @param request  the request (its user is the mouse)
 */
static KXT_CALL void report_came(io_request_t *request) {
    mouse_t      *m = request->user;
    mouse_event_t event;
    if (request->error != IO_OK) {
        return;
    }
    if (hid_read_mouse(&m->layout, m->report, (uint32_t)request->actual, &event)) {
        api->mouse_event(&event);
    }
    api->begin_io(request);
}

/**
 * Reads an interface's report descriptor, and whether it is a mouse's.
 *
 * @param device     the USB device
 * @param interface  the interface
 * @param layout     receives where things are in the mouse's reports
 * @return           true if it is a mouse's
 */
static bool is_mouse(device_t *device, const interface_t *interface, hid_mouse_t *layout) {
    static uint8_t buf[DESCRIPTOR_MAX];

    uint16_t length =
        interface->descriptor < sizeof buf ? interface->descriptor : (uint16_t)sizeof buf;
    usb_setup_t setup = { .request_type = TYPE_INTERFACE_IN,
                          .request      = REQUEST_GET_DESCRIPTOR,
                          .value        = DESC_REPORT << 8,
                          .index        = interface->number,
                          .length       = length };
    return api->usb_control(device, &setup, buf) && hid_parse_mouse(buf, length, layout);
}

/**
 * Has a mouse send its reports: opens its interrupt endpoint and sends
 * the request that waits for them.
 *
 * @param device     the USB device
 * @param interface  the mouse's interface
 * @param m          the mouse, with its layout
 * @return           false if the mouse or the controller refused
 */
static bool listen(device_t *device, interface_t *interface, mouse_t *m) {
    if (interface->boot
        && !api->usb_request(device, TYPE_CLASS_INTERFACE, REQUEST_SET_PROTOCOL, REPORT_PROTOCOL,
                             interface->number)) {
        return false;
    }
    /* Reports only as it moves; a refusal does no harm. */
    api->usb_request(device, TYPE_CLASS_INTERFACE, REQUEST_SET_IDLE, 0, interface->number);

    io_request_t open = { .device  = device,
                          .command = CMD_USB_INTERRUPT_OPEN,
                          .data    = &interface->endpoint };
    if (api->do_io(&open) != IO_OK) {
        return false;
    }
    m->request = (io_request_t){ .device  = device,
                                 .command = CMD_USB_INTERRUPT_IN,
                                 .data    = m->report,
                                 .length  = sizeof m->report,
                                 .reply   = report_came,
                                 .user    = m };
    api->begin_io(&m->request);
    return true;
}

/**
 * Takes one interface, if it is a mouse's.
 *
 * @param device     the USB device
 * @param interface  the interface
 * @return           true if it is now a mouse in use
 */
static bool take(device_t *device, interface_t *interface) {
    mouse_t *m = &mice[mouse_count];
    if (!is_mouse(device, interface, &m->layout) || !listen(device, interface, m)) {
        return false;
    }
    mouse_count++;
    device->extension_data = m;
    api->mouse_add();
    return true;
}

/**
 * Takes in a descriptor of a configuration: an interface's, or one that
 * belongs to the interface before it.
 *
 * @param interface  the interface; updated
 * @param d          the descriptor, whole
 * @return           true if the interface is a HID one, now complete
 */
static bool take_descriptor(interface_t *interface, const uint8_t *d) {
    if (d[1] == USB_DESC_INTERFACE && d[0] >= 9) {
        *interface = (interface_t){ .number = d[2],
                                    .hid    = d[5] == CLASS_HID && d[3] == 0,
                                    .boot   = d[6] == SUBCLASS_BOOT };
    } else if (d[1] == DESC_HID && d[0] >= 9 && d[6] == DESC_REPORT) {
        interface->descriptor = (uint16_t)(d[7] | d[8] << 8);
    } else if (interface->hid && d[1] == USB_DESC_ENDPOINT && d[0] >= 7 && (d[2] & ENDPOINT_IN)
               && (d[3] & 3) == ENDPOINT_INTERRUPT) {
        interface->endpoint.address    = d[2];
        interface->endpoint.max_packet = (uint16_t)((d[4] | d[5] << 8) & 0x7FF);
        interface->endpoint.interval   = d[6];
        return interface->descriptor > 0;
    }
    return false;
}

/**
 * Whether to look at a device (the tag's probe): not if its first interface
 * is a keyboard's. A keyboard with a mouse in it is a keyboard, one that
 * is first a mouse (its extra buttons are keys) a mouse: only one
 * interface of a device can be listened to.
 *
 * @param kernal  the extension API
 * @param device  the USB device
 * @return        true to look
 */
static KXT_CALL bool probe(const kxt_api_t *kernal, const device_t *device) {
    (void)kernal;
    const uint8_t *first = device->interfaces[0];
    return device->interface_count == 0 || first[0] != CLASS_HID || first[1] != SUBCLASS_BOOT
           || first[2] != PROTOCOL_KEYBOARD;
}

/**
 * Takes a device if it is (or has) a mouse (the tag's start).
 *
 * @param kernal  the extension API
 * @param device  the USB device
 * @return        true if it is now a mouse in use
 */
static KXT_CALL bool start(const kxt_api_t *kernal, device_t *device) {
    static uint8_t buf[USB_CONFIG_MAX];
    uint16_t       total;
    api = kernal;
    if (mouse_count == MAX_MICE || !api->usb_read_config(device, buf, &total)
        || !api->usb_request(device, TYPE_STANDARD_DEVICE, REQUEST_SET_CONFIG, buf[5], 0)) {
        return false;
    }

    interface_t interface = { 0 };
    for (uint32_t at = 0; at + 2 <= total && buf[at] >= 2 && at + buf[at] <= total; at += buf[at]) {
        if (take_descriptor(&interface, buf + at) && take(device, &interface)) {
            return true;
        }
    }
    return false;
}

/* What it is for: boot mice, which it gets before USBKBD.KXT gets one that
 * also has a keyboard's interface, and any other HID device, to see. */
static const kxt_match_t matches[] = {
    { .bus        = DEVICE_USB,
     .class_code = CLASS_HID,
     .subclass   = SUBCLASS_BOOT,
     .prog_if    = PROTOCOL_MOUSE },
    { .bus = DEVICE_USB, .class_code = CLASS_HID },
    { 0 },
};

/* The tag: the file's ELF entry point points here. */
const kxt_tag_t kxt_tag = {
    .magic    = KXT_MAGIC,
    .api      = KXT_API_VERSION,
    .priority = 1,
    .name     = "USBMOUSE",
    .version  = 1,
    .revision = 0,
    .matches  = matches,
    .probe    = probe,
    .start    = start,
};
