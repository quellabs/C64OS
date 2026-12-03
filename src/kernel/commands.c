#include "kernel/commands.h"
#include "kernel/console.h"
#include "kernel/heap.h"
#include "drivers/drives.h"
#include "drivers/pci.h"
#include "lib/lib.h"
#include <stdbool.h>
#include <stddef.h>

/*
 * A command is either a single keyword (CLS) or a family: a keyword whose
 * members are picked by a second word (DEVICES PCI, later DEVICES USB).
 */
typedef struct command command_t;

struct command {
    const char      *name;
    const char      *help;          /* one line for HELP; NULL for a family */
    void           (*run)(void);    /* NULL for a family */
    const command_t *members;       /* a family's commands, else NULL */
    size_t           member_count;
};

#define COUNT(array) (sizeof (array) / sizeof (array)[0])
#define HELP_WIDTH   17             /* column where HELP's explanations start */

static void cmd_cls(void);
static void cmd_devices_drives(void);
static void cmd_devices_pci(void);
static void cmd_help(void);

/* Tables in alphabetical order, as HELP lists them. */
static const command_t devices_members[] = {
    { "DRIVES", "LIST THE DRIVES (DISKS)", cmd_devices_drives, NULL, 0 },
    { "PCI",    "LIST THE PCI DEVICES",    cmd_devices_pci,    NULL, 0 },
};

static const command_t commands[] = {
    { "CLS",     "CLEAR THE SCREEN",  cmd_cls,  NULL, 0 },
    { "DEVICES", NULL,                NULL,     devices_members, COUNT(devices_members) },
    { "HELP",    "LIST THE COMMANDS", cmd_help, NULL, 0 },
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
 * family ("DEVICES PCI  LIST THE PCI DEVICES").
 *
 * @param command  the command or family
 */
static void put_help(const command_t *command) {
    if (!command->members) {
        console_puts(" ");
        put_padded(command->name, HELP_WIDTH - 1);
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
 */
static void cmd_cls(void) {
    console_clear();
}

/**
 * HELP: lists every command, and every member of each family, with a line
 * of explanation each.
 */
static void cmd_help(void) {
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
    unsigned *count = context;
    const char *vendor = pci_vendor_name(d->vendor);
    const char *type   = pci_class_name(d);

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
 * DEVICES PCI: lists the PCI devices with their address, vendor, device ID
 * and type.
 */
static void cmd_devices_pci(void) {
    unsigned count = 0;
    console_puts(" ADDRESS  VENDOR          DEVICE  TYPE\n");
    pci_enumerate(print_pci_device, &count);
    console_puts(" ");
    console_put_uint(count);
    console_puts(count == 1 ? " DEVICE\n" : " DEVICES\n");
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
    while (value >= 10000 && unit + 1 < COUNT(units)) {
        value /= 1000;
        unit++;
    }
    uint_to_text(value, out);
    size_t len = 0;
    while (out[len]) {
        len++;
    }
    memcpy(out + len, units[unit], 4);
}

/**
 * Which partition table a drive has, judged from its first two sectors: a
 * GPT (behind a protective MBR), an old-style MBR, or none.
 *
 * @param drive  the drive
 * @return       "GPT", "MBR", "NONE" or "ERROR" (a read failed)
 */
static const char *partition_table(const drive_t *drive) {
    uint8_t *sector = kmalloc(drive->sector_size);
    if (!sector) {
        return "ERROR";
    }
    const char *kind = "NONE";
    if (!drive_read(drive, 0, 1, sector)) {
        kind = "ERROR";
    } else if (sector[510] == 0x55 && sector[511] == 0xAA) {
        kind = "MBR";
        if (sector[446 + 4] == 0xEE) {      /* first partition type: GPT protective */
            if (!drive_read(drive, 1, 1, sector)) {
                kind = "ERROR";
            } else if (memcmp(sector, "EFI PART", 8) == 0) {
                kind = "GPT";
            }
        }
    }
    kfree(sector);
    return kind;
}

/**
 * DEVICES DRIVES: lists the drives with their number, controller type, size,
 * partition table and model.
 */
static void cmd_devices_drives(void) {
    size_t count = drives_count();
    if (count == 0) {
        console_puts(" NO DRIVES FOUND\n");
        return;
    }
    console_puts(" DRIVE  TYPE  SIZE      TABLE  MODEL\n");
    for (size_t i = 0; i < count; i++) {
        const drive_t *drive = drives_get(i);
        char text[32];
        console_puts(" ");
        uint_to_text(i, text);
        put_padded(text, 7);
        put_padded(drive->type, 6);
        size_to_text(drive->sector_count * drive->sector_size, text);
        put_padded(text, 10);
        put_padded(partition_table(drive), 7);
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
    const char *p = *cursor;
    while (*p == ' ') {
        p++;
    }
    if (*p == '\0') {
        return NULL;
    }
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
static const command_t *find_command(const command_t *table, size_t count,
                                     const char *word, size_t len) {
    for (size_t i = 0; i < count; i++) {
        const char *name = table[i].name;
        size_t j = 0;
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
    size_t len;
    const char *word = next_word(&line, &len);
    if (!word) {
        return;
    }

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

    if (!command || next_word(&line, &len)) {
        console_puts("?SYNTAX ERROR\n");
    } else {
        command->run();
    }
    console_puts("READY.\n");
}
