/*
 * Small text helpers: numbers in decimal, and appending with a limit.
 */
#include "edit.h"
#include "lib/lib.h"

/**
 * Writes a number in decimal.
 *
 * @param out    receives the digits, NUL-terminated (21 bytes are enough)
 * @param value  the number
 * @return       the number of digits
 */
size_t format_number(char *out, uint64_t value) {
    char   digits[21];
    size_t n = 0;
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);

    for (size_t i = 0; i < n; i++) {
        out[i] = digits[n - 1 - i];
    }
    out[n] = 0;
    return n;
}

/**
 * Appends a string to another, cut short so the result fits.
 *
 * @param dst   the string to append to, NUL-terminated
 * @param size  size of dst in bytes
 * @param src   the string to append
 */
void text_append(char *dst, size_t size, const char *src) {
    size_t len = strlen(dst);
    while (*src && len + 1 < size) {
        dst[len++] = *src++;
    }
    dst[len] = 0;
}
