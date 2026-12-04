/*
 * Writing a whole number with a comma between every three digits, as DIR
 * shows sizes: "1,234,567". The kernel's console and BASIC's DIR share it.
 */
#ifndef SIXTYFOUR_LIB_GROUPED_H
#define SIXTYFOUR_LIB_GROUPED_H

#include <stdint.h>

#define GROUPED_MAX 32 /* room for any 64-bit number, its commas and padding */

/**
 * Writes a number grouped by commas, right-aligned in a width, at the end
 * of a buffer.
 *
 * @param value  the number
 * @param width  the least number of characters (0: no padding; at most
 *               GROUPED_MAX - 1)
 * @param buf    GROUPED_MAX bytes
 * @return       where the text starts in buf, NUL-terminated
 */
static inline const char *format_grouped(uint64_t value, int width, char *buf) {
    int i = GROUPED_MAX - 1;
    int n = 0;

    /* The digits from the right, with a comma before every third. */
    buf[i] = '\0';
    do {
        if (n > 0 && n % 3 == 0) {
            buf[--i] = ',';
        }
        buf[--i] = (char)('0' + value % 10);
        value /= 10;
        n++;
    } while (value);

    /* Spaces in front, up to the width. */
    while (i > 0 && GROUPED_MAX - 1 - i < width) {
        buf[--i] = ' ';
    }
    return &buf[i];
}

#endif
