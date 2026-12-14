/*
 * USB keyboards (USBKBD.KXT): the HID class extension for keyboards, in the
 * boot protocol (HID spec 1.11, appendix B), which every USB keyboard
 * offers so that a PC's firmware can read it without understanding report
 * descriptors.
 *
 * A request (CMD_USB_INTERRUPT_IN) always waits at the host controller;
 * the controller replies to it with each report that comes in, and the
 * reply sends it again. Each report lists the modifier keys and up to six
 * keys held down; a key that was not in the last report has just been
 * pressed. Keys go to the KERNAL's key buffer as the PS/2 extension puts
 * them there: a US layout with Shift and Caps Lock, ESC as KEY_CLEAR,
 * Ctrl with a letter as KEY_CTRL, Alt with a function key as KEY_SCREEN
 * and with a letter or digit as KEY_ALT, SHIFT with TAB and the cursor keys
 * as KEY_SHIFT_TAB and KEY_SHIFT (shared/keys.h).
 * Which keys are down is told to it as well, as scancodes (hold_changes).
 * USB keyboards do not repeat keys themselves, so a held key is repeated
 * here, on the timer tick: after half a second, 30 times a second.
 */
#include "shared/keys.h"
#include "shared/kxt.h"
#include "lib/lib.h"

#define MAX_KEYBOARDS 4

/* Interface class, subclass and protocol of a boot keyboard (HID spec 4.1-4.3). */
#define CLASS_HID          3
#define SUBCLASS_BOOT      1
#define PROTOCOL_KEYBOARD  1
#define ENDPOINT_IN        0x80
#define ENDPOINT_INTERRUPT 3

/* Requests: SET_CONFIGURATION (USB 2.0 spec, 9.4.7) and the HID class
 * requests SET_IDLE and SET_PROTOCOL (HID spec 7.2). */
#define TYPE_STANDARD_DEVICE 0x00
#define TYPE_CLASS_INTERFACE 0x21
#define REQUEST_SET_CONFIG   9
#define REQUEST_SET_IDLE     0x0A
#define REQUEST_SET_PROTOCOL 0x0B
#define BOOT_PROTOCOL        0

/* Modifier bits in byte 0 of a report; usage IDs of keys (HID usage tables, 10). */
#define MOD_SHIFT   0x22 /* left or right Shift */
#define MOD_CTRL    0x11 /* left or right Ctrl */
#define MOD_ALT     0x44 /* left or right Alt */
#define USAGE_FIRST 0x04 /* A */
#define USAGE_CAPS  0x39
#define ROLLOVER    0x01 /* more keys held than a report can list */

#define REPEAT_DELAY (KXT_TICKS_HZ / 2) /* ticks before a held key repeats */
#define REPORT_MAX   64                 /* bytes of a report kept: a boot report has 8 */
#define REPEAT_EVERY 2                  /* ticks between repeats: 30 a second */

/* Usage IDs 0x04-0x38 as characters, US layout, unshifted and shifted. ESC
 * is 0x1B here and becomes KEY_CLEAR, or KEY_STOP with Ctrl. Non-US # and \ (0x32) is the US \. */
// clang-format off
static const char keymap_normal[] =
    "abcdefghijklmnopqrstuvwxyz" "1234567890"
    "\r\x1b\b\t " "-=[]\\\\;'`,./";
static const char keymap_shift[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ" "!@#$%^&*()"
    "\r\x1b\b\t " "_+{}||:\"~<>?";
// clang-format on

/* Usage IDs 0x04-0x65 as scancodes of set 1, as a PS/2 keyboard's: keys
 * that mean the same share one. 0: none. */
// clang-format off
static const uint8_t scancodes[] = {
    0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32, /* A-M */
    0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C, /* N-Z */
    0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B,                   /* 1-0 */
    0x1C, 0x01, 0x0E, 0x0F, 0x39,                   /* Return, ESC, backspace, Tab, space */
    0x0C, 0x0D, 0x1A, 0x1B, 0x2B, 0x2B, 0x27, 0x28, 0x29, 0x33, 0x34, 0x35, /* - to / */
    0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, /* Caps Lock, F1-F10 */
    0x57, 0x58, 0x00, 0x46, 0x00,       /* F11, F12, Print Screen, Scroll Lock, Pause */
    0x52, 0x47, 0x49, 0x53, 0x4F, 0x51, /* Insert, Home, Page Up, Delete, End, Page Down */
    0x4D, 0x4B, 0x50, 0x48,             /* right, left, down, up */
    0x45, 0x35, 0x37, 0x0C, 0x4E, 0x1C, /* Num Lock; on the keypad: / * - + Enter */
    0x4F, 0x50, 0x51, 0x4B, 0x4C, 0x4D, 0x47, 0x48, 0x49, 0x52, 0x53, /* its 1-9, 0 and . */
    0x56, 0x5D,                         /* the extra key next to Shift, the menu key */
};

/* The modifiers' scancodes, by their bit in a report: Ctrl, Shift, Alt and
 * Windows, left and then right. */
static const uint8_t modifier_scancodes[] = {
    0x1D, 0x2A, 0x38, 0x5B, 0x1D, 0x36, 0x38, 0x5C,
};
// clang-format on

/* What one keyboard last reported, the key it is repeating, and the
 * request that waits for its next report. */
typedef struct {
    uint8_t      modifiers;
    uint8_t      held[6];
    uint8_t      repeat_usage; /* 0: none */
    uint64_t     repeat_at;    /* tick of the next repeat */
    io_request_t request;
    uint8_t      report[REPORT_MAX];
} keyboard_t;

/* What a configuration descriptor says about a boot keyboard in it. */
typedef struct {
    uint8_t        config;    /* bConfigurationValue */
    uint8_t        interface; /* bInterfaceNumber */
    usb_endpoint_t endpoint;  /* its interrupt IN endpoint */
} boot_keyboard_t;

static const kxt_api_t *api;
static keyboard_t       keyboards[MAX_KEYBOARDS];
static size_t           keyboard_count;
static bool             caps_lock; /* shared by all keyboards, as by the PS/2 one */

/**
 * The key for a usage ID outside the character map: the function keys, the
 * cursor block and the keypad (HID usage tables, 10).
 *
 * @param usage  the usage ID
 * @return       an ASCII character or KEY_* code, or KEY_NONE
 */
static int special_key(uint8_t usage) {
    /* Usages 0x4A-0x52, in order. */
    static const int  cursor_block[] = { KEY_HOME,  KEY_PAGE_UP, KEY_DELETE, KEY_END, KEY_PAGE_DOWN,
                                         KEY_RIGHT, KEY_LEFT,    KEY_DOWN,   KEY_UP };
    static const char keypad[]       = "/*-+\r1234567890."; /* usages 0x54-0x63 */

    /* F1-F12 are usages 0x3A-0x45, INSERT 0x49. */
    if (usage >= 0x3A && usage <= 0x45) {
        return KEY_F1 + (usage - 0x3A);
    }
    if (usage == 0x49) {
        return KEY_INSERT;
    }
    if (usage >= 0x4A && usage <= 0x52) {
        return cursor_block[usage - 0x4A];
    }
    if (usage >= 0x54 && usage <= 0x63) {
        return (unsigned char)keypad[usage - 0x54];
    }
    return KEY_NONE;
}

/**
 * The character a usage ID of the character map gives, as SHIFT, Caps Lock
 * and CTRL make it.
 *
 * @param usage      the usage ID
 * @param modifiers  byte 0 of the report
 * @return           an ASCII character, KEY_CTRL code, KEY_CLEAR or KEY_STOP;
 *                   KEY_NONE for a usage outside the map
 */
static int character_key(uint8_t usage, uint8_t modifiers) {
    if (usage < USAGE_FIRST || usage - USAGE_FIRST >= (int)sizeof keymap_normal - 1) {
        return KEY_NONE;
    }

    /* CTRL with a letter is a KEY_CTRL code; Caps Lock turns SHIFT around,
     * for letters only. */
    uint8_t i      = (uint8_t)(usage - USAGE_FIRST);
    bool    shift  = (modifiers & MOD_SHIFT) != 0;
    bool    letter = keymap_normal[i] >= 'a' && keymap_normal[i] <= 'z';
    if (letter && (modifiers & MOD_CTRL)) {
        return KEY_CTRL(keymap_normal[i]);
    }
    if (letter && caps_lock) {
        shift = !shift;
    }
    char c = shift ? keymap_shift[i] : keymap_normal[i];
    if (c == 0x1B) {
        return modifiers & MOD_CTRL ? KEY_STOP : KEY_CLEAR;
    }
    return (unsigned char)c;
}

/**
 * The key a usage ID stands for, with the modifiers held (keys_modified).
 *
 * @param usage      the usage ID
 * @param modifiers  byte 0 of the report
 * @return           an ASCII character or KEY_* code, or KEY_NONE
 */
static int translate(uint8_t usage, uint8_t modifiers) {
    bool shift = (modifiers & MOD_SHIFT) != 0;
    bool alt   = (modifiers & MOD_ALT) && !(modifiers & MOD_CTRL);
    int  key   = character_key(usage, modifiers);
    if (key == KEY_NONE) {
        key = special_key(usage);
    }
    return key == KEY_NONE ? KEY_NONE : keys_modified(key, shift, alt);
}

/**
 * Whether a key is among the keys of a report.
 *
 * @param keys   the six key slots
 * @param usage  the usage ID
 * @return       true if it is there
 */
static bool holds(const uint8_t keys[6], uint8_t usage) {
    for (int i = 0; i < 6; i++) {
        if (keys[i] == usage) {
            return true;
        }
    }
    return false;
}

/**
 * Handles a key that has just gone down: Caps Lock toggles; any other key
 * goes into the key buffer and becomes the key that repeats, but for one
 * that chooses a screen.
 *
 * @param k      the keyboard
 * @param usage  the key's usage ID
 */
static void press(keyboard_t *k, uint8_t usage) {
    if (usage == USAGE_CAPS) {
        caps_lock = !caps_lock;
        return;
    }

    int key = translate(usage, k->modifiers);
    if (key != KEY_NONE) {
        api->keyboard_push(key);
        k->repeat_usage = KEY_IS_SCREEN(key) ? 0 : usage;
        k->repeat_at    = api->ticks() + REPEAT_DELAY;
    }
}

/**
 * Tells the KERNAL that a key went down or up.
 *
 * @param usage  the key's usage ID; one without a scancode is ignored
 * @param down   true if it went down
 */
static void hold(uint8_t usage, bool down) {
    if (usage >= USAGE_FIRST && usage - USAGE_FIRST < (int)sizeof scancodes
        && scancodes[usage - USAGE_FIRST]) {
        api->keyboard_hold(scancodes[usage - USAGE_FIRST], down);
    }
}

/**
 * Tells the KERNAL which keys went down or up since the last report.
 *
 * @param k     the keyboard, with what it reported last
 * @param data  the new report
 */
static void hold_changes(const keyboard_t *k, const uint8_t *data) {
    for (int i = 0; i < 8; i++) {
        if ((k->modifiers ^ data[0]) >> i & 1) {
            api->keyboard_hold(modifier_scancodes[i], data[0] >> i & 1);
        }
    }

    for (int i = 0; i < 6; i++) {
        if (!holds(data + 2, k->held[i])) {
            hold(k->held[i], false);
        }
        if (!holds(k->held, data[2 + i])) {
            hold(data[2 + i], true);
        }
    }
}

/**
 * Takes in a boot report: byte 0 the modifiers, byte 1 reserved, bytes 2-7
 * the keys held. Keys that were not held before have just been pressed.
 *
 * @param k       the keyboard
 * @param data    the report
 * @param length  its length; shorter than 8 is ignored
 */
static void keyboard_report(keyboard_t *k, const uint8_t *data, uint64_t length) {
    if (length < 8 || data[2] == ROLLOVER) {
        return; /* too many keys at once: keep the last state */
    }

    hold_changes(k, data);
    k->modifiers = data[0];
    for (int i = 2; i < 8; i++) {
        if (data[i] >= USAGE_FIRST && !holds(k->held, data[i])) {
            press(k, data[i]);
        }
    }

    /* The repeating key let go: no more repeats. */
    if (k->repeat_usage && !holds(data + 2, k->repeat_usage)) {
        k->repeat_usage = 0;
    }
    memcpy(k->held, data + 2, sizeof k->held);
}

/**
 * The reply to a keyboard's waiting request: a report came in. Takes it
 * in and sends the request again, to wait for the next. After a failure
 * the host controller has closed the endpoint, and the keyboard is quiet:
 * its keys are let go.
 *
 * @param request  the request (its user is the keyboard)
 */
static KXT_CALL void report_came(io_request_t *request) {
    static const uint8_t nothing[8];
    keyboard_t          *k = request->user;
    if (request->error != IO_OK) {
        keyboard_report(k, nothing, sizeof nothing);
        return;
    }
    keyboard_report(k, k->report, request->actual);
    api->begin_io(request);
}

/**
 * Repeats held keys whose time has come. Runs on every timer tick.
 */
static KXT_CALL void tick(void) {
    uint64_t now = api->ticks();

    for (size_t i = 0; i < keyboard_count; i++) {
        keyboard_t *k = &keyboards[i];
        if (k->repeat_usage && now >= k->repeat_at) {
            api->keyboard_push(translate(k->repeat_usage, k->modifiers));
            k->repeat_at = now + REPEAT_EVERY;
        }
    }
}

/**
 * Finds a boot keyboard interface and its interrupt IN endpoint in a
 * configuration: the endpoint descriptors follow their interface's.
 *
 * @param buf    the configuration descriptor and what follows it
 * @param total  its length
 * @param out    receives what was found
 * @return       false if there is no boot keyboard in it
 */
static bool find_boot_keyboard(const uint8_t *buf, uint16_t total, boot_keyboard_t *out) {
    bool in_keyboard = false;

    out->config = buf[5];
    for (uint16_t off = 0; off + 2 <= total && buf[off] >= 2; off += buf[off]) {
        const uint8_t *d = buf + off;
        if (d[1] == USB_DESC_INTERFACE && d[0] >= 9 && off + 9 <= total) {
            in_keyboard = d[5] == CLASS_HID && d[6] == SUBCLASS_BOOT && d[7] == PROTOCOL_KEYBOARD;
            out->interface = d[2];
        } else if (in_keyboard && d[1] == USB_DESC_ENDPOINT && d[0] >= 7 && off + 7 <= total
                   && (d[2] & ENDPOINT_IN) && (d[3] & 3) == ENDPOINT_INTERRUPT) {
            out->endpoint.address    = d[2];
            out->endpoint.max_packet = (uint16_t)((d[4] | d[5] << 8) & 0x7FF);
            out->endpoint.interval   = d[6];
            return true;
        }
    }
    return false;
}

/**
 * Opens the keyboard's interrupt endpoint on the host controller and sends
 * the request that waits for its reports.
 *
 * @param device    the keyboard's USB device
 * @param k         the keyboard
 * @param endpoint  its interrupt IN endpoint
 * @return          false if the controller refused
 */
static bool listen(device_t *device, keyboard_t *k, usb_endpoint_t *endpoint) {
    io_request_t open = { .device = device, .command = CMD_USB_INTERRUPT_OPEN, .data = endpoint };
    if (api->do_io(&open) != IO_OK) {
        return false;
    }

    k->request = (io_request_t){ .device  = device,
                                 .command = CMD_USB_INTERRUPT_IN,
                                 .data    = k->report,
                                 .length  = sizeof k->report,
                                 .reply   = report_came,
                                 .user    = k };
    api->begin_io(&k->request);
    return true;
}

/**
 * Takes a device if it is (or has) a boot keyboard (the tag's start):
 * selects its configuration, switches it to the boot protocol, asks for
 * reports only when something changes, and listens to its interrupt
 * endpoint. The first keyboard starts the key repeat on the timer tick.
 *
 * @param kernal  the extension API
 * @param device  the USB device
 * @return        true if it is now a keyboard in use
 */
static KXT_CALL bool start(const kxt_api_t *kernal, device_t *device) {
    static uint8_t  buf[USB_CONFIG_MAX];
    uint16_t        total;
    boot_keyboard_t found;
    api = kernal;
    if (keyboard_count == MAX_KEYBOARDS || !api->usb_read_config(device, buf, &total)
        || !find_boot_keyboard(buf, total, &found)) {
        return false;
    }

    /* SET_IDLE may be refused: then the keyboard just reports more often. */
    if (!api->usb_request(device, TYPE_STANDARD_DEVICE, REQUEST_SET_CONFIG, found.config, 0)
        || !api->usb_request(device, TYPE_CLASS_INTERFACE, REQUEST_SET_PROTOCOL, BOOT_PROTOCOL,
                             found.interface)) {
        return false;
    }
    api->usb_request(device, TYPE_CLASS_INTERFACE, REQUEST_SET_IDLE, 0, found.interface);

    keyboard_t *k = &keyboards[keyboard_count];
    if (!listen(device, k, &found.endpoint)) {
        return false;
    }
    if (keyboard_count++ == 0) {
        api->add_tick_hook(tick);
    }
    device->extension_data = k;
    api->keyboard_add();
    return true;
}

/* What it is for: a HID interface that is a boot keyboard. */
static const kxt_match_t matches[] = {
    { .bus        = DEVICE_USB,
     .class_code = CLASS_HID,
     .subclass   = SUBCLASS_BOOT,
     .prog_if    = PROTOCOL_KEYBOARD },
    { 0 },
};

/* The tag: the file's ELF entry point points here (build.ps1 links with -e kxt_tag). */
const kxt_tag_t kxt_tag = {
    .magic    = KXT_MAGIC,
    .api      = KXT_API_VERSION,
    .name     = "USBKBD",
    .version  = 1,
    .revision = 0,
    .matches  = matches,
    .start    = start,
};
