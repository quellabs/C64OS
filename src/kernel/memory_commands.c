#include "kernel/memory_commands.h"
#include "kernel/console.h"
#include "kernel/memmap.h"
#include "kernel/pages.h"
#include "arch/x86_64/paging.h"
#include <stdbool.h>
#include <stddef.h>

#define SCREEN_WINDOW 0x01000000ULL /* room each screen memory area has in the map */

/* The parts of the public map PEEK and POKE may reach. Only what is mapped
 * inside them counts: text memory and the bitmap are smaller than their room. */
typedef struct {
    uint64_t base, size;
} window_t;

static const window_t windows[] = {
    { MEMMAP_BASIC_BASE,  MEMMAP_BASIC_SIZE },
    { MEMMAP_SCREEN_REGS, PAGE_SIZE         },
    { MEMMAP_SCREEN_TEXT, SCREEN_WINDOW     },
    { MEMMAP_SCREEN_BMP,  SCREEN_WINDOW     },
};

/**
 * Whether PEEK or POKE may use a range of memory: inside one window, and
 * mapped for programs.
 *
 * @param address  start of the range
 * @param size     length in bytes
 * @param write    whether it will be written
 * @return         true if the whole range may be used
 */
static bool usable(uint64_t address, uint64_t size, bool write) {
    for (size_t i = 0; i < sizeof windows / sizeof windows[0]; i++) {
        const window_t *w = &windows[i];
        if (address >= w->base && address - w->base <= w->size - size) {
            return paging_user_accessible(address, size, write);
        }
    }
    return false;
}

/**
 * The value of a digit.
 *
 * @param c     the character
 * @param base  10 or 16
 * @return      its value, or -1 if it is not a digit in that base
 */
static int digit_value(char c, unsigned base) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (base == 16 && c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    if (base == 16 && c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    return -1;
}

/**
 * Reads a number: decimal, or hex after $ or &H. Spaces before it are
 * skipped.
 *
 * @param cursor  position in the text; moved past the number
 * @param out     receives the number
 * @return        false if there is no number, or it does not fit 64 bits
 */
static bool parse_number(const char **cursor, uint64_t *out) {
    const char *p = *cursor;
    while (*p == ' ') {
        p++;
    }

    /* The base, from the prefix. */
    unsigned base = 10;
    if (*p == '$') {
        base = 16;
        p++;
    } else if (*p == '&' && (p[1] == 'H' || p[1] == 'h')) {
        base = 16;
        p += 2;
    }

    /* The digits, refusing any that would overflow. */
    uint64_t value = 0;
    int      count = 0;
    for (int d; (d = digit_value(*p, base)) >= 0; p++, count++) {
        if (value > (UINT64_MAX - (uint64_t)d) / base) {
            return false;
        }
        value = value * base + (uint64_t)d;
    }
    *out    = value;
    *cursor = p;
    return count > 0;
}

/**
 * Whether only spaces are left.
 *
 * @param p  position in the text
 * @return   true at the end, after any spaces
 */
static bool at_end(const char *p) {
    while (*p == ' ') {
        p++;
    }
    return *p == '\0';
}

/**
 * PEEK and PEEK32: prints the value at an address, in decimal and hex.
 *
 * @param args  the address
 * @param size  1 or 4 bytes
 */
static void peek(const char *args, uint32_t size) {
    uint64_t address;
    if (!parse_number(&args, &address) || !at_end(args)) {
        console_puts("?SYNTAX ERROR\n");
        return;
    }
    if (!usable(address, size, false)) {
        console_puts("?ILLEGAL QUANTITY ERROR\n");
        return;
    }

    uint32_t value = size == 1 ? *(volatile uint8_t *)(uintptr_t)address
                               : *(volatile uint32_t *)(uintptr_t)address;
    console_put_uint(value);
    console_puts(" $");
    console_put_hex(value, (int)size * 2);
    console_puts("\n");
}

/**
 * POKE and POKE32: stores a value at an address.
 *
 * @param args  the address, a comma and the value
 * @param size  1 or 4 bytes
 */
static void poke(const char *args, uint32_t size) {
    uint64_t address, value;
    bool     ok = parse_number(&args, &address);
    while (ok && *args == ' ') {
        args++;
    }
    ok = ok && *args++ == ',' && parse_number(&args, &value) && at_end(args);
    if (!ok) {
        console_puts("?SYNTAX ERROR\n");
        return;
    }

    /* The value must fit, and the memory must be usable. */
    uint64_t max = size == 1 ? 0xFF : 0xFFFFFFFF;
    if (value > max || !usable(address, size, true)) {
        console_puts("?ILLEGAL QUANTITY ERROR\n");
        return;
    }
    if (size == 1) {
        *(volatile uint8_t *)(uintptr_t)address = (uint8_t)value;
    } else {
        *(volatile uint32_t *)(uintptr_t)address = (uint32_t)value;
    }
}

/**
 * PEEK ADDR: shows the byte at an address.
 *
 * @param args  the address
 */
void cmd_peek(const char *args) {
    peek(args, 1);
}

/**
 * PEEK32 ADDR: shows the 32-bit value at an address.
 *
 * @param args  the address
 */
void cmd_peek32(const char *args) {
    peek(args, 4);
}

/**
 * POKE ADDR,VALUE: stores a byte (0-255) at an address.
 *
 * @param args  the address, a comma and the value
 */
void cmd_poke(const char *args) {
    poke(args, 1);
}

/**
 * POKE32 ADDR,VALUE: stores a 32-bit value at an address.
 *
 * @param args  the address, a comma and the value
 */
void cmd_poke32(const char *args) {
    poke(args, 4);
}
