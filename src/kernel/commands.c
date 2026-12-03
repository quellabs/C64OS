#include "kernel/commands.h"
#include "kernel/console.h"
#include "drivers/pci.h"
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    const char *name;
    const char *help;
    void (*run)(void);
} command_t;

static void cmd_cls(void);
static void cmd_help(void);
static void cmd_pci(void);

/* In alphabetical order, as HELP lists them. */
static const command_t commands[] = {
    { "CLS",  "CLEAR THE SCREEN",     cmd_cls },
    { "HELP", "LIST THE COMMANDS",    cmd_help },
    { "PCI",  "LIST THE PCI DEVICES", cmd_pci },
};

#define COMMAND_COUNT (sizeof commands / sizeof commands[0])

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
 */
static void put_padded(const char *s, size_t width) {
    size_t n = 0;
    for (; s[n]; n++) {
        console_putc(s[n]);
    }
    for (; n < width; n++) {
        console_putc(' ');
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
 * HELP: lists the commands with a line of explanation each.
 */
static void cmd_help(void) {
    console_puts("COMMANDS:\n");
    for (size_t i = 0; i < COMMAND_COUNT; i++) {
        console_puts(" ");
        put_padded(commands[i].name, 6);
        console_puts(commands[i].help);
        console_puts("\n");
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
 * PCI: lists the PCI devices with their address, vendor, device ID and type.
 */
static void cmd_pci(void) {
    unsigned count = 0;
    console_puts(" ADDRESS  VENDOR          DEVICE  TYPE\n");
    pci_enumerate(print_pci_device, &count);
    console_puts(" ");
    console_put_uint(count);
    console_puts(count == 1 ? " DEVICE\n" : " DEVICES\n");
}

/* ---- Interpreter ----------------------------------------------------------- */

/**
 * Compares a word from the command line with a command name, ignoring case.
 *
 * @param word  start of the word (not NUL-terminated)
 * @param len   length of the word
 * @param name  the command name, in upper case
 * @return      true if they match
 */
static bool word_is(const char *word, size_t len, const char *name) {
    size_t i = 0;
    for (; i < len && name[i]; i++) {
        if (to_upper(word[i]) != name[i]) {
            return false;
        }
    }
    return i == len && name[i] == '\0';
}

/**
 * Runs one line entered at the READY. prompt: the first word picks the
 * command. Prints ?SYNTAX ERROR for an unknown command or unexpected
 * arguments, then READY. An empty line does nothing.
 *
 * @param line  the line, NUL-terminated
 */
void command_execute(const char *line) {
    while (*line == ' ') {
        line++;
    }
    if (*line == '\0') {
        return;
    }
    size_t len = 0;
    while (line[len] && line[len] != ' ') {
        len++;
    }

    const command_t *command = NULL;
    for (size_t i = 0; i < COMMAND_COUNT && !command; i++) {
        if (word_is(line, len, commands[i].name)) {
            command = &commands[i];
        }
    }

    const char *rest = line + len;
    while (*rest == ' ') {
        rest++;
    }
    if (!command || *rest) {            /* unknown word, or arguments it doesn't take */
        console_puts("?SYNTAX ERROR\n");
    } else {
        command->run();
    }
    console_puts("READY.\n");
}
