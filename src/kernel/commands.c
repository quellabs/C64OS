#include "kernel/commands.h"
#include "kernel/console.h"
#include "kernel/disk_commands.h"
#include "kernel/memory_commands.h"
#include "drivers/drives.h"
#include "drivers/pci.h"
#include "drivers/usb/usb.h"
#include "fs/partitions.h"
#include "fs/volumes.h"
#include "lib/lib.h"
#include <stdbool.h>
#include <stddef.h>

/*
 * A command is either a single keyword (CLS) or a family: a keyword whose
 * members are picked by a second word (SHOW PCI, later SHOW USB).
 * A command with a syntax text takes arguments: the rest of the line is
 * passed to it as is. Others get an empty string, and ?SYNTAX ERROR if the
 * line has more words.
 */
typedef struct command command_t;

struct command {
    const char      *name;
    const char      *syntax;                   /* arguments for HELP ("[LETTER]"), or NULL: none */
    const char      *help;                     /* one line for HELP; NULL for a family */
    void             (*run)(const char *args); /* NULL for a family */
    const command_t *members;                  /* a family's commands, else NULL */
    size_t           member_count;
};

#define COUNT(array) (sizeof(array) / sizeof(array)[0])
#define HELP_WIDTH   18 /* column where HELP's explanations start */

static void cmd_cls(const char *args);
static void cmd_show_drives(const char *args);
static void cmd_show_pci(const char *args);
static void cmd_show_usb(const char *args);
static void cmd_help(const char *args);

/* Tables in alphabetical order, as HELP lists them. */
static const command_t show_members[] = {
    { "DRIVES", NULL, "LIST THE DRIVES (DISKS)", cmd_show_drives, NULL, 0 },
    { "PCI",    NULL, "LIST THE PCI DEVICES",    cmd_show_pci,    NULL, 0 },
    { "USB",    NULL, "LIST THE USB DEVICES",    cmd_show_usb,    NULL, 0 },
};

static const command_t commands[] = {
    { "CD",     "[PATH]",      "SHOW OR CHANGE THE DIRECTORY", cmd_cd,     NULL,         0                   },
    { "CLS",    NULL,          "CLEAR THE SCREEN",             cmd_cls,    NULL,         0                   },
    { "DIR",    "[PATTERN]",   "LIST THE FILES ON THE DRIVE",  cmd_dir,    NULL,         0                   },
    { "DRIVE",  "[LETTER]",    "SHOW OR SELECT THE DRIVE",     cmd_drive,  NULL,         0                   },
    { "HELP",   NULL,          "LIST THE COMMANDS",            cmd_help,   NULL,         0                   },
    { "PEEK",   "ADDR",        "SHOW A BYTE OF MEMORY",        cmd_peek,   NULL,         0                   },
    { "PEEK32", "ADDR",        "SHOW 32 BITS OF MEMORY",       cmd_peek32, NULL,         0                   },
    { "POKE",   "ADDR,VALUE",  "CHANGE A BYTE OF MEMORY",      cmd_poke,   NULL,         0                   },
    { "POKE32", "ADDR,VALUE",  "CHANGE 32 BITS OF MEMORY",     cmd_poke32, NULL,         0                   },
    { "RUN",    "NAME [ARGS]", "RUN A PROGRAM (.PRG)",         cmd_run,    NULL,         0                   },
    { "SHOW",   NULL,          NULL,                           NULL,       show_members, COUNT(show_members) },
    { "TYPE",   "NAME",        "SHOW A TEXT FILE",             cmd_type,   NULL,         0                   },
};

/**
 * Upper-case version of an ASCII letter.
 *
 * @param c  any character
 * @return   c in upper case, or c itself if it is not a lower-case letter
 */
static char to_upper(char c) {
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

/**
 * Prints a string followed by spaces up to a width.
 *
 * @param s      NUL-terminated string
 * @param width  minimum number of characters to print
 * @return       number of characters printed
 */
static size_t put_padded(const char *s, size_t width) {
    size_t n = 0;
    for (; s[n]; n++) {
        console_putc(s[n]);
    }
    for (; n < width; n++) {
        console_putc(' ');
    }
    return n;
}

/**
 * Prints the HELP lines for a command: one line, or one per member for a
 * family ("SHOW PCI     LIST THE PCI DEVICES").
 *
 * @param command  the command or family
 */
static void put_help(const command_t *command) {
    if (!command->members) {
        console_puts(" ");
        size_t n = put_padded(command->name, 0);
        if (command->syntax) {
            console_puts(" ");
            n += 1 + put_padded(command->syntax, 0);
        }
        put_padded("", HELP_WIDTH - 1 - n);
        console_puts(command->help);
        console_puts("\n");
        return;
    }
    for (size_t i = 0; i < command->member_count; i++) {
        const command_t *member = &command->members[i];
        console_puts(" ");
        size_t n = put_padded(command->name, 0);
        console_puts(" ");
        put_padded(member->name, HELP_WIDTH - 2 - n);
        console_puts(member->help);
        console_puts("\n");
    }
}

/* ---- Commands ------------------------------------------------------------ */

/**
 * CLS: clears the screen.
 *
 * @param args  unused (always empty)
 */
static void cmd_cls(const char *args) {
    (void)args;
    console_clear();
}

/**
 * HELP: lists every command, and every member of each family, with a line
 * of explanation each.
 *
 * @param args  unused (always empty)
 */
static void cmd_help(const char *args) {
    (void)args;
    console_puts("COMMANDS:\n");
    for (size_t i = 0; i < COUNT(commands); i++) {
        put_help(&commands[i]);
    }
}

/**
 * Prints one row of the PCI list (callback for pci_enumerate).
 *
 * @param d        the device
 * @param context  the row counter (unsigned *), incremented
 */
static void print_pci_device(const pci_device_t *d, void *context) {
    unsigned   *count  = context;
    const char *vendor = pci_vendor_name(d->vendor);
    const char *type   = pci_class_name(d);

    /* Address (bus:device.function), vendor and device ID. */
    console_puts(" ");
    console_put_hex(d->bus, 2);
    console_puts(":");
    console_put_hex(d->dev, 2);
    console_puts(".");
    console_put_hex(d->fn, 1);
    console_puts("  ");
    console_put_hex(d->vendor, 4);
    console_puts(" ");
    put_padded(vendor ? vendor : "", 11);
    console_put_hex(d->device, 4);
    console_puts("    ");

    /* The type by name if it is known, else the raw class code. */
    if (type) {
        console_puts(type);
    } else {
        console_puts("CLASS ");
        console_put_hex(d->class_code, 2);
        console_puts(".");
        console_put_hex(d->subclass, 2);
        console_puts(".");
        console_put_hex(d->prog_if, 2);
    }
    console_puts("\n");

    (*count)++;
}

/**
 * SHOW PCI: lists the PCI devices with their address, vendor, device ID
 * and type.
 *
 * @param args  unused (always empty)
 */
static void cmd_show_pci(const char *args) {
    (void)args;
    unsigned count = 0;

    console_puts(" ADDRESS  VENDOR          DEVICE  TYPE\n");
    pci_enumerate(print_pci_device, &count);

    console_puts(" ");
    console_put_uint(count);
    console_puts(count == 1 ? " DEVICE\n" : " DEVICES\n");
}

/**
 * Prints one USB device as a row of SHOW USB: where it is (controller-port),
 * speed, vendor and product ID, type and name.
 *
 * @param d  the device
 */
static void print_usb_device(const usb_device_t *d) {
    const char *type = usb_class_name(d);
    char        port[USB_PORT_NAME + 1];

    usb_port_name(d, port);
    console_puts(" ");
    put_padded(port, 9);
    put_padded(usb_speed_name(d->speed), 7);
    console_put_hex(d->vendor, 4);
    console_puts(":");
    console_put_hex(d->product, 4);
    console_puts("  ");

    /* The type by name if it is known, else the raw class code. */
    if (type) {
        put_padded(type, 16);
    } else {
        console_puts("CLASS ");
        console_put_hex(d->class_code, 2);
        console_puts("        ");
    }
    console_puts(d->name[0] ? d->name : d->manufacturer);
    console_puts("\n");
}

/**
 * SHOW USB: lists the USB devices with their place (controller, root port
 * and the hub ports on the way), speed, IDs, type and name.
 *
 * @param args  unused (always empty)
 */
static void cmd_show_usb(const char *args) {
    (void)args;
    size_t controllers = usb_controller_count(), count = usb_device_count();
    if (controllers == 0) {
        console_puts(" NO USB CONTROLLERS FOUND\n");
        return;
    }

    /* One row per device, then the totals. */
    if (count > 0) {
        console_puts(" PORT     SPEED  ID         TYPE            NAME\n");
    }
    for (size_t i = 0; i < count; i++) {
        print_usb_device(usb_device_get(i));
    }
    console_puts(" ");
    console_put_uint(count);
    console_puts(count == 1 ? " DEVICE ON " : " DEVICES ON ");
    console_put_uint(controllers);
    console_puts(controllers == 1 ? " CONTROLLER\n" : " CONTROLLERS\n");
}

/**
 * Writes a number in decimal.
 *
 * @param value  the number
 * @param out    receives the digits, NUL-terminated (at least 21 bytes)
 */
static void uint_to_text(uint64_t value, char *out) {
    char digits[20];
    int  n = 0;

    /* The digits come out last first; turn them round. */
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (n > 0) {
        *out++ = digits[--n];
    }
    *out = '\0';
}

/**
 * Writes a drive size the way drive makers state it: in decimal units, so a
 * "500 GB" drive shows as 500 GB.
 *
 * @param bytes  the size in bytes
 * @param out    receives the text, NUL-terminated (at least 25 bytes)
 */
static void size_to_text(uint64_t bytes, char *out) {
    static const char *const units[] = { " KB", " MB", " GB", " TB" };

    uint64_t value = bytes / 1000;
    size_t   unit  = 0;

    /* The largest unit that still leaves four digits or fewer. */
    while (value >= 10000 && unit + 1 < COUNT(units)) {
        value /= 1000;
        unit++;
    }
    uint_to_text(value, out);
    memcpy(out + strlen(out), units[unit], 4);
}

/**
 * Writes the letters of the volumes on a drive, such as "A B".
 *
 * @param drive  the drive's number
 * @param out    receives the text, NUL-terminated (at least 53 bytes)
 */
static void drive_letters(size_t drive, char *out) {
    size_t n = 0;
    for (size_t i = 0; i < volumes_count(); i++) {
        const volume_t *v = volumes_get(i);
        if (v->drive == drive) {
            if (n > 0) {
                out[n++] = ' ';
            }
            out[n++] = v->letter;
        }
    }
    out[n] = '\0';
}

/**
 * Lists hardware as SHOW does, for KERNAL_SHOW.
 *
 * @param what  KERNAL_SHOW_DRIVES, KERNAL_SHOW_PCI or KERNAL_SHOW_USB
 * @return      0, or -1 for anything else
 */
int command_show(int what) {
    if (what < 0 || what >= (int)COUNT(show_members)) {
        return -1;
    }
    show_members[what].run("");
    return 0;
}

/**
 * SHOW DRIVES: lists the drives with their number, controller type, size,
 * partition table, drive letters and model.
 *
 * @param args  unused (always empty)
 */
static void cmd_show_drives(const char *args) {
    (void)args;
    size_t count = drives_count();
    if (count == 0) {
        console_puts(" NO DRIVES FOUND\n");
        return;
    }

    /* One row per drive, in the columns of the header. */
    console_puts(" DRIVE  TYPE  SIZE      TABLE  LETTERS  MODEL\n");
    for (size_t i = 0; i < count; i++) {
        const drive_t *drive = drives_get(i);
        char           text[64];
        console_puts(" ");
        uint_to_text(i, text);
        put_padded(text, 7);
        put_padded(drive->type, 6);
        size_to_text(drive->sector_count * drive->sector_size, text);
        put_padded(text, 10);
        put_padded(partitions_table_name(partitions_scan(drive, NULL, NULL)), 7);
        drive_letters(i, text);
        put_padded(text[0] ? text : "-", 9);
        for (const char *m = drive->model; *m; m++) {
            console_putc(to_upper(*m));
        }
        console_puts("\n");
    }
}

/* ---- Interpreter ----------------------------------------------------------- */

/**
 * Finds the next word on the command line and moves past it.
 *
 * @param cursor  position in the line; advanced to just after the word
 * @param len     receives the word's length
 * @return        start of the word, or NULL if only spaces are left
 */
static const char *next_word(const char **cursor, size_t *len) {
    /* Skip the spaces before it. */
    const char *p = *cursor;
    while (*p == ' ') {
        p++;
    }
    if (*p == '\0') {
        return NULL;
    }

    /* The word runs up to the next space or the end. */
    const char *word = p;
    while (*p && *p != ' ') {
        p++;
    }
    *len    = (size_t)(p - word);
    *cursor = p;
    return word;
}

/**
 * Looks a word up in a command table, ignoring case.
 *
 * @param table  the commands to search
 * @param count  number of entries in table
 * @param word   the word (not NUL-terminated)
 * @param len    length of the word
 * @return       the matching command, or NULL
 */
static const command_t *find_command(const command_t *table, size_t count, const char *word,
                                     size_t len) {
    for (size_t i = 0; i < count; i++) {
        const char *name = table[i].name;
        size_t      j    = 0;
        while (j < len && name[j] && to_upper(word[j]) == name[j]) {
            j++;
        }
        if (j == len && name[j] == '\0') {
            return &table[i];
        }
    }
    return NULL;
}

/**
 * Runs one line entered at the READY. prompt. The first word picks the
 * command; for a family, the second word picks the member, and the family's
 * name alone lists its members. Prints ?SYNTAX ERROR for an unknown command
 * or unexpected words, then READY. An empty line does nothing.
 *
 * @param line  the line, NUL-terminated
 */
void command_execute(const char *line) {
    size_t      len;
    const char *word = next_word(&line, &len);
    if (!word) {
        return;
    }

    /* The first word picks the command; for a family, the second word
     * picks the member, and without one the family's members are listed. */
    const command_t *command = find_command(commands, COUNT(commands), word, len);
    if (command && command->members) {
        const command_t *family = command;

        word = next_word(&line, &len);
        if (!word) {
            put_help(family);
            console_puts("READY.\n");
            return;
        }
        command = find_command(family->members, family->member_count, word, len);
    }

    /* A command without a syntax text takes no more words. */
    const char *rest = line;
    if (!command || (!command->syntax && next_word(&line, &len))) {
        console_puts("?SYNTAX ERROR\n");
    } else {
        command->run(command->syntax ? rest : "");
    }

    /* A command that cleared the screen leaves it clear: no READY. on it. */
    if (!console_at_home()) {
        console_puts("READY.\n");
    }
}
