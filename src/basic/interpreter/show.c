/*
 * SHOW DRIVES, SHOW PCI, SHOW USB and SHOW DISPLAYS (docs/basic.md): tables
 * of the hardware, and SHOW DISPLAY "id": one display and its modes. The KERNAL describes each device as data (k_device); the
 * layout is BASIC's (docs/kernel-boundary.md). Each row is built in a
 * buffer, with fields padded to the columns of the header, then printed.
 */
#include "basic/interpreter/runtime.h"
#include "lib/wildcard.h"

#define ROW_MAX      160 /* longest row: the fields' widths and a 47-character name */
#define MODES_WRAP   64  /* SHOW DISPLAY starts a new row of modes past this column */
#define VALUE_COLUMN 12  /* where SHOW DISPLAY's values start, after their labels */

/* The words SHOW takes, in the order of show_kind_t. */
static const char *const words[] = { "DRIVES", "PCI", "USB", "DISPLAYS", "DISPLAY" };

typedef enum {
    SHOW_DRIVES,
    SHOW_PCI,
    SHOW_USB,
    SHOW_DISPLAYS,
    SHOW_DISPLAY,
    SHOW_NONE, /* none of the words */
} show_kind_t;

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
 * SHOW DRIVES: the disks with their number, controller type, size,
 * partition table, the device numbers of their partitions, and model.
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
    put_line(in, " DISK   TYPE  SIZE      TABLE  DEVICES  MODEL");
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
        add(&r, info.devices[0] ? info.devices : "-");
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
 * Adds a memory size in binary units, as a computer's memory is stated:
 * 64 MB is 64 times 1024 * 1024 bytes.
 *
 * @param r      the row
 * @param bytes  the size in bytes
 */
static void add_memory(row_t *r, uint64_t bytes) {
    static const char *const units[] = { " KB", " MB", " GB" };

    /* The largest unit that still leaves four digits or fewer. */
    uint64_t value = bytes / 1024;
    uint32_t unit  = 0;
    while (value >= 10000 && unit < 2) {
        value /= 1024;
        unit++;
    }
    add_uint(r, value);
    add(r, units[unit]);
}

/**
 * Adds a size as WIDTHXHEIGHT, and with the depth as WIDTHXHEIGHTXDEPTH.
 *
 * @param r       the row
 * @param width   pixels across
 * @param height  pixels down
 * @param depth   bits per pixel; 0 to leave it out
 */
static void add_mode(row_t *r, uint32_t width, uint32_t height, uint32_t depth) {
    add_uint(r, width);
    add(r, "X");
    add_uint(r, height);
    if (depth) {
        add(r, "X");
        add_uint(r, depth);
    }
}

/**
 * SHOW DISPLAYS: the displays with their device ID and its alias,
 * extension, memory, the mode each shows now and its model.
 *
 * @param in    the interpreter
 * @param line  the program line, for errors
 */
static void show_displays(interp_t *in, uint32_t line) {
    kernal_device_info_t info;
    uint64_t             count = device(in, KERNAL_DEVICE_DISPLAY, 0, &info, line);

    put_line(in, " ID            ALIAS  EXTENSION  MEMORY   SHOWING       MODEL");
    for (uint64_t i = 0; i < count; i++) {
        row_t r = { .length = 0 };
        device(in, KERNAL_DEVICE_DISPLAY, i, &info, line);
        add(&r, " ");
        add(&r, info.id);
        pad(&r, 15);
        add(&r, info.alias);
        pad(&r, 22);
        add(&r, info.type[0] ? info.type : "-");
        pad(&r, 33);
        add_memory(&r, info.size);
        pad(&r, 42);
        if (info.width) {
            add_mode(&r, info.width, info.height, info.depth);
        } else {
            add(&r, "-");
        }
        pad(&r, 56);
        add_upper(&r, info.name[0] ? info.name : "-");
        put_row(in, &r);
    }
}

/**
 * Whether text is a word, letters compared in capitals.
 *
 * @param text    the text
 * @param length  its length
 * @param word    the word, in capitals
 * @return        true if they are the same
 */
static bool same_word(const char *text, uint64_t length, const char *word) {
    uint64_t i = 0;
    while (i < length && word[i] && wildcard_upper(text[i]) == word[i]) {
        i++;
    }
    return i == length && word[i] == '\0';
}

/**
 * Finds a display by its device ID or that ID's alias, compared in
 * capitals: "pci 00:02.0" and "ruhs" are "PCI 00:02.0".
 *
 * @param in    the interpreter
 * @param id    the ID's expression
 * @param info  receives the display's description
 * @return      its index; an unknown ID is ILLEGAL FUNCTION CALL
 */
static uint64_t find_display(interp_t *in, const ast_node_t *id, kernal_device_info_t *info) {
    basic_string_t *s     = eval_string(in, id);
    uint64_t        count = device(in, KERNAL_DEVICE_DISPLAY, 0, info, id->line);
    uint64_t        found = count;
    for (uint64_t i = 0; i < count && found == count; i++) {
        device(in, KERNAL_DEVICE_DISPLAY, i, info, id->line);
        bool by_id = same_word(string_text(s), string_length(s), info->id);
        bool alias = same_word(string_text(s), string_length(s), info->alias);
        found      = by_id || alias ? i : count;
    }
    string_release(in->heap, s);
    if (found == count) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, id->line);
    }
    return found;
}

/**
 * Prints one line of SHOW DISPLAY: a label in a column of its own, then
 * the value, and empties the value for the next.
 *
 * @param in     the interpreter
 * @param label  the label, such as "MODEL"
 * @param value  the value, in capitals; empty shows as "-"
 */
static void put_field(interp_t *in, const char *label, row_t *value) {
    row_t r = { .length = 0 };
    add(&r, " ");
    add(&r, label);
    pad(&r, VALUE_COLUMN);
    value->text[value->length] = '\0';
    add(&r, value->length ? value->text : "-");
    put_row(in, &r);
    value->length = 0;
}

/**
 * Adds the depths a set of KERNAL_DEPTH_* bits stands for: "8 16 32".
 *
 * @param r       the row
 * @param depths  the bits
 */
static void add_depths(row_t *r, uint32_t depths) {
    static const uint32_t bits[] = { 8, 16, 32 };
    bool                  first  = true;
    for (uint32_t i = 0; i < 3; i++) {
        if (depths & (1u << i)) {
            add(r, first ? "" : " ");
            add_uint(r, bits[i]);
            first = false;
        }
    }
}

/**
 * Adds the largest modes, one for each depth, those of the same size
 * together, each with its depths after it unless it is the only one:
 * "4096X4096 (8 16)  4096X3840 (32)"; "-" for none.
 *
 * @param r     the row
 * @param info  the display's modes
 */
static void add_largest(row_t *r, const kernal_display_info_t *info) {
    kernal_display_mode_t sizes[3];
    uint32_t              count = 0;
    for (uint32_t i = 0; i < 3; i++) {
        const kernal_display_mode_t *m    = &info->largest[i];
        uint32_t                     same = 0;
        while (same < count && (sizes[same].width != m->width || sizes[same].height != m->height)) {
            same++;
        }
        if (!m->width) {
            continue;
        }
        sizes[same].depths = same < count ? sizes[same].depths | m->depths : m->depths;
        sizes[same].width  = m->width;
        sizes[same].height = m->height;
        count += same == count ? 1 : 0;
    }

    /* The depths only where the sizes differ. */
    for (uint32_t i = 0; i < count; i++) {
        add(r, i ? "  " : "");
        add_mode(r, sizes[i].width, sizes[i].height, 0);
        if (count > 1) {
            add(r, " (");
            add_depths(r, sizes[i].depths);
            add(r, ")");
        }
    }
}

/**
 * Prints SHOW DISPLAY's modes, as many to a row as fit, a mode that is
 * real in only some of the display's depths with those after it:
 * "2560X1600 (8 16)". Then what other widths the display shows.
 *
 * @param in    the interpreter
 * @param info  the display's modes
 */
static void put_modes(interp_t *in, const kernal_display_info_t *info) {
    row_t r = { .length = 0 };
    add(&r, " MODES");
    pad(&r, VALUE_COLUMN);
    for (uint32_t i = 0; i < info->mode_count && i < KERNAL_DISPLAY_MODES_MAX; i++) {
        const kernal_display_mode_t *m = &info->modes[i];
        if (r.length > MODES_WRAP) {
            put_row(in, &r);
            pad(&r, VALUE_COLUMN);
        }
        add(&r, r.length > VALUE_COLUMN ? " " : "");
        add_mode(&r, m->width, m->height, 0);
        if (m->depths != info->depths) {
            add(&r, " (");
            add_depths(&r, m->depths);
            add(&r, ")");
        }
    }

    /* Any width in steps: the listed ones are only the usual sizes. */
    if (info->mode_count == 0) {
        add(&r, info->width_step ? "ANY WIDTH IN STEPS OF " : "-");
    } else if (info->width_step) {
        put_row(in, &r);
        pad(&r, VALUE_COLUMN);
        add(&r, "OR ANY WIDTH IN STEPS OF ");
    }
    if (info->width_step) {
        add_uint(&r, info->width_step);
    }
    put_row(in, &r);
}

/**
 * SHOW DISPLAY "id": one display: what SHOW DISPLAYS lists of it, its
 * largest modes, its depths and its modes.
 *
 * @param in  the interpreter
 * @param id  the display's device ID's expression
 */
static void show_display(interp_t *in, const ast_node_t *id) {
    kernal_device_info_t  info;
    kernal_display_info_t modes;
    uint64_t              index = find_display(in, id, &info);
    int64_t               count = in->io->display(in->io, index, &modes);
    if (count < 0) {
        kernal_error(in, count, id->line);
    }

    /* The description, one line each, then the modes. */
    row_t v = { .length = 0 };
    add(&v, info.id);
    put_field(in, "ID", &v);
    add(&v, info.alias);
    put_field(in, "ALIAS", &v);
    add_upper(&v, info.name);
    put_field(in, "MODEL", &v);
    add(&v, info.type);
    put_field(in, "EXTENSION", &v);
    add_memory(&v, info.size);
    put_field(in, "MEMORY", &v);
    if (info.width) {
        add_mode(&v, info.width, info.height, info.depth);
    }
    put_field(in, "SHOWING", &v);
    add_largest(&v, &modes);
    put_field(in, "LARGEST", &v);
    add_depths(&v, modes.depths);
    put_field(in, "DEPTHS", &v);
    put_modes(in, &modes);
}

/**
 * The word SixtyFour.Show is given, as the program runs: DRIVES, PCI, USB,
 * DISPLAYS or DISPLAY, in either case; any other is ILLEGAL FUNCTION CALL.
 *
 * @param in    the interpreter
 * @param word  the word's expression
 * @return      which it is
 */
static show_kind_t show_word(interp_t *in, const ast_node_t *word) {
    basic_string_t *s    = eval_string(in, word);
    show_kind_t     kind = SHOW_DRIVES;
    while (kind < SHOW_NONE && !same_word(string_text(s), string_length(s), words[kind])) {
        kind++;
    }
    string_release(in->heap, s);
    if (kind == SHOW_NONE) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, word->line);
    }
    return kind;
}

/**
 * SHOW DRIVES, PCI, USB, DISPLAYS or DISPLAY "id"; SixtyFour.Show "DRIVES"
 * and the like. SHOW DISPLAY needs the ID, the others take none (ILLEGAL
 * FUNCTION CALL, for SixtyFour.Show's).
 *
 * @param in    the interpreter
 * @param node  the SHOW: text the word, or a its expression; b the ID
 */
void exec_show(interp_t *in, const ast_node_t *node) {
    show_kind_t kind = SHOW_DRIVES;
    if (node->a) {
        kind = show_word(in, node->a);
    } else {
        while (kind < SHOW_DISPLAY && !same_word(node->text, node->length, words[kind])) {
            kind++;
        }
    }
    if ((kind == SHOW_DISPLAY) != (node->b != NULL)) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }

    switch (kind) {
    case SHOW_DRIVES:
        show_drives(in, node->line);
        break;
    case SHOW_PCI:
        show_pci(in, node->line);
        break;
    case SHOW_USB:
        show_usb(in, node->line);
        break;
    case SHOW_DISPLAYS:
        show_displays(in, node->line);
        break;
    default:
        show_display(in, node->b);
        break;
    }
}
