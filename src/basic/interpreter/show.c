/*
 * SHOW DRIVES, SHOW PCI and SHOW USB (docs/basic.md): tables of the
 * hardware. The KERNAL describes each device as data (k_device); the
 * layout is BASIC's (docs/kernel-boundary.md). Each row is built in a
 * buffer, with fields padded to the columns of the header, then printed.
 */
#include "basic/interpreter/runtime.h"
#include "lib/wildcard.h"

#define ROW_MAX 160 /* longest row: the fields' widths and a 47-character name */

/* A row being built. */
typedef struct {
    char     text[ROW_MAX + 1];
    uint32_t length;
} row_t;

/**
 * Adds text to a row, as much as fits.
 *
 * @param r     the row
 * @param text  the text, NUL-terminated
 */
static void add(row_t *r, const char *text) {
    for (; *text && r->length < ROW_MAX; text++) {
        r->text[r->length++] = *text;
    }
}

/**
 * Adds text in capitals.
 *
 * @param r     the row
 * @param text  the text, NUL-terminated
 */
static void add_upper(row_t *r, const char *text) {
    for (; *text && r->length < ROW_MAX; text++) {
        r->text[r->length++] = wildcard_upper(*text);
    }
}

/**
 * Pads a row with spaces up to a column; a row already past it is left.
 *
 * @param r       the row
 * @param column  where the next field starts
 */
static void pad(row_t *r, uint32_t column) {
    while (r->length < column && r->length < ROW_MAX) {
        r->text[r->length++] = ' ';
    }
}

/**
 * Adds a number in hexadecimal, with a fixed number of digits.
 *
 * @param r       the row
 * @param value   the number
 * @param digits  how many digits, the high ones first
 */
static void add_hex(row_t *r, uint64_t value, int digits) {
    char text[17];
    text[digits] = '\0';
    for (int i = digits - 1; i >= 0; i--, value >>= 4) {
        text[i] = "0123456789ABCDEF"[value & 0xF];
    }
    add(r, text);
}

/**
 * Adds a whole number in decimal.
 *
 * @param r      the row
 * @param value  the number
 */
static void add_uint(row_t *r, uint64_t value) {
    char text[21];
    int  n = 20;

    /* The digits come out last first, so they are written from the end. */
    text[n] = '\0';
    do {
        text[--n] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    add(r, text + n);
}

/**
 * Prints a row and a new line, and empties it.
 *
 * @param in  the interpreter
 * @param r   the row
 */
static void put_row(interp_t *in, row_t *r) {
    r->text[r->length++] = '\n';
    in->io->write(in->io, r->text, r->length);
    r->length = 0;
}

/**
 * Prints a line of text.
 *
 * @param in    the interpreter
 * @param text  the text, without the new line
 */
static void put_line(interp_t *in, const char *text) {
    row_t r = { .length = 0 };
    add(&r, text);
    put_row(in, &r);
}

/**
 * Asks the KERNAL about one device.
 *
 * @param in     the interpreter
 * @param kind   KERNAL_DEVICE_*
 * @param index  which device
 * @param info   receives the description
 * @param line   the program line, for errors
 * @return       the number of devices of that kind
 */
static uint64_t device(interp_t *in, int kind, uint64_t index, kernal_device_info_t *info,
                       uint32_t line) {
    int64_t count = in->io->device(in->io, kind, index, info);
    if (count < 0) {
        kernal_error(in, count, line);
    }
    return (uint64_t)count;
}

/**
 * Adds a size the way drive makers state it: in decimal units, so a
 * "500 GB" drive shows as 500 GB.
 *
 * @param r      the row
 * @param bytes  the size in bytes
 */
static void add_size(row_t *r, uint64_t bytes) {
    static const char *const units[] = { " KB", " MB", " GB", " TB" };

    /* The largest unit that still leaves four digits or fewer. */
    uint64_t value = bytes / 1000;
    uint32_t unit  = 0;
    while (value >= 10000 && unit < 3) {
        value /= 1000;
        unit++;
    }
    add_uint(r, value);
    add(r, units[unit]);
}

/**
 * SHOW DRIVES: the drives with their number, controller type, size,
 * partition table, drive letters and model.
 *
 * @param in    the interpreter
 * @param line  the program line, for errors
 */
static void show_drives(interp_t *in, uint32_t line) {
    kernal_device_info_t info;
    uint64_t             count = device(in, KERNAL_DEVICE_DISK, 0, &info, line);
    if (count == 0) {
        put_line(in, " NO DRIVES FOUND");
        return;
    }

    /* One row per drive, in the columns of the header. */
    put_line(in, " DRIVE  TYPE  SIZE      TABLE  LETTERS  MODEL");
    for (uint64_t i = 0; i < count; i++) {
        row_t r = { .length = 0 };
        device(in, KERNAL_DEVICE_DISK, i, &info, line);
        add(&r, " ");
        add_uint(&r, i);
        pad(&r, 8);
        add(&r, info.type);
        pad(&r, 14);
        add_size(&r, info.size);
        pad(&r, 24);
        add(&r, info.table);
        pad(&r, 31);
        add(&r, info.letters[0] ? info.letters : "-");
        pad(&r, 40);
        add_upper(&r, info.name);
        put_row(in, &r);
    }
}

/**
 * Adds a device's type by name, or its raw class code if it has none.
 *
 * @param r     the row
 * @param info  the device
 * @param full  with the subclass and programming interface (PCI)
 */
static void add_type(row_t *r, const kernal_device_info_t *info, bool full) {
    if (info->type[0]) {
        add(r, info->type);
        return;
    }
    add(r, "CLASS ");
    add_hex(r, info->class_code, 2);
    if (full) {
        add(r, ".");
        add_hex(r, info->subclass, 2);
        add(r, ".");
        add_hex(r, info->prog_if, 2);
    }
}

/**
 * Adds how many devices were listed: " 3 DEVICES".
 *
 * @param r      the row
 * @param count  the number
 */
static void add_count(row_t *r, uint64_t count) {
    add(r, " ");
    add_uint(r, count);
    add(r, count == 1 ? " DEVICE" : " DEVICES");
}

/**
 * SHOW PCI: the PCI devices with their address, vendor, device ID and type.
 *
 * @param in    the interpreter
 * @param line  the program line, for errors
 */
static void show_pci(interp_t *in, uint32_t line) {
    kernal_device_info_t info;
    uint64_t             count = device(in, KERNAL_DEVICE_PCI, 0, &info, line);

    put_line(in, " ADDRESS  VENDOR          DEVICE  TYPE");
    for (uint64_t i = 0; i < count; i++) {
        row_t r = { .length = 0 };
        device(in, KERNAL_DEVICE_PCI, i, &info, line);
        add(&r, " ");
        add_hex(&r, info.bus, 2);
        add(&r, ":");
        add_hex(&r, info.dev, 2);
        add(&r, ".");
        add_hex(&r, info.fn, 1);
        pad(&r, 10);
        add_hex(&r, info.vendor, 4);
        add(&r, " ");
        add(&r, info.vendor_name);
        pad(&r, 26);
        add_hex(&r, info.product, 4);
        pad(&r, 34);
        add_type(&r, &info, true);
        put_row(in, &r);
    }

    row_t total = { .length = 0 };
    add_count(&total, count);
    put_row(in, &total);
}

/**
 * Prints one row of SHOW USB: where the device is (controller-port), speed,
 * vendor and product ID, type and name.
 *
 * @param in    the interpreter
 * @param info  the device
 */
static void put_usb_device(interp_t *in, const kernal_device_info_t *info) {
    row_t r = { .length = 0 };
    add(&r, " ");
    add(&r, info->place);
    pad(&r, 10);
    add(&r, info->speed);
    pad(&r, 17);
    add_hex(&r, info->vendor, 4);
    add(&r, ":");
    add_hex(&r, info->product, 4);
    pad(&r, 28);
    add_type(&r, info, false);
    pad(&r, 44);
    add(&r, info->name);
    put_row(in, &r);
}

/**
 * SHOW USB: the USB devices with their place (controller, root port and the
 * hub ports on the way), speed, IDs, type and name.
 *
 * @param in    the interpreter
 * @param line  the program line, for errors
 */
static void show_usb(interp_t *in, uint32_t line) {
    kernal_device_info_t info;
    uint64_t             controllers = device(in, KERNAL_DEVICE_USB_HOST, 0, &info, line);
    uint64_t             count       = device(in, KERNAL_DEVICE_USB, 0, &info, line);
    if (controllers == 0) {
        put_line(in, " NO USB CONTROLLERS FOUND");
        return;
    }

    /* One row per device, then the totals. */
    if (count > 0) {
        put_line(in, " PORT     SPEED  ID         TYPE            NAME");
    }
    for (uint64_t i = 0; i < count; i++) {
        device(in, KERNAL_DEVICE_USB, i, &info, line);
        put_usb_device(in, &info);
    }
    row_t total = { .length = 0 };
    add_count(&total, count);
    add(&total, " ON ");
    add_uint(&total, controllers);
    add(&total, controllers == 1 ? " CONTROLLER" : " CONTROLLERS");
    put_row(in, &total);
}

/**
 * The word SixtyFour.Show is given, as the program runs: DRIVES, PCI or
 * USB, in either case; any other is ILLEGAL FUNCTION CALL.
 *
 * @param in    the interpreter
 * @param word  the word's expression
 * @return      its first letter, in capitals
 */
static char show_word(interp_t *in, const ast_node_t *word) {
    static const char *const words[] = { "DRIVES", "PCI", "USB" };
    basic_string_t          *s       = eval_string(in, word);
    const char              *text    = string_text(s);
    uint64_t                 length  = string_length(s);
    char                     found   = 0;
    for (uint32_t w = 0; w < 3 && !found; w++) {
        uint64_t i = 0;
        while (i < length && words[w][i] && wildcard_upper(text[i]) == words[w][i]) {
            i++;
        }
        found = (i == length && words[w][i] == '\0') ? words[w][0] : 0;
    }
    string_release(in->heap, s);
    if (!found) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, word->line);
    }
    return found;
}

/**
 * SHOW DRIVES, SHOW PCI or SHOW USB; SixtyFour.Show "DRIVES" and the like.
 *
 * @param in    the interpreter
 * @param node  the SHOW: text the word, or a its expression
 */
void exec_show(interp_t *in, const ast_node_t *node) {
    char first = node->a ? show_word(in, node->a) : wildcard_upper(node->text[0]);
    if (first == 'D') {
        show_drives(in, node->line);
    } else if (first == 'P') {
        show_pci(in, node->line);
    } else {
        show_usb(in, node->line);
    }
}
