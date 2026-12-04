#include "lib/lib.h"
#include <stdint.h>

/**
 * Fills memory with a byte value. A freestanding replacement for the C
 * library function, which GCC may also call on its own.
 *
 * @param dst    start of the memory to fill
 * @param value  the byte to store (only the low 8 bits are used)
 * @param n      number of bytes
 * @return       dst
 */
void *memset(void *dst, int value, size_t n) {
    uint8_t *d = dst;
    while (n--) {
        *d++ = (uint8_t)value;
    }
    return dst;
}

/**
 * Copies bytes between memory areas that must not overlap (use memmove if
 * they can). A freestanding replacement for the C library function.
 *
 * @param dst  where to copy to
 * @param src  where to copy from
 * @param n    number of bytes
 * @return     dst
 */
void *memcpy(void *dst, const void *src, size_t n) {
    uint8_t       *d = dst;
    const uint8_t *s = src;
    while (n--) {
        *d++ = *s++;
    }
    return dst;
}

/**
 * Copies bytes between memory areas that may overlap: copies forwards or
 * backwards as needed. A freestanding replacement for the C library function.
 *
 * @param dst  where to copy to
 * @param src  where to copy from
 * @param n    number of bytes
 * @return     dst
 */
void *memmove(void *dst, const void *src, size_t n) {
    uint8_t       *d = dst;
    const uint8_t *s = src;
    if (d < s) {
        while (n--) {
            *d++ = *s++;
        }
    } else if (d > s) {
        d += n;
        s += n;
        while (n--) {
            *--d = *--s;
        }
    }
    return dst;
}

/**
 * Compares two memory areas byte by byte. A freestanding replacement for the
 * C library function.
 *
 * @param a  first area
 * @param b  second area
 * @param n  number of bytes to compare
 * @return   0 if equal; otherwise the difference between the first differing
 *           bytes (negative if a's is smaller)
 */
int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *x = a, *y = b;
    for (; n; n--, x++, y++) {
        if (*x != *y) {
            return *x - *y;
        }
    }
    return 0;
}

/**
 * Length of a string.
 *
 * @param s  NUL-terminated string
 * @return   number of characters before the NUL
 */
size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

/**
 * Compares two strings byte by byte.
 *
 * @param a  first string
 * @param b  second string
 * @return   0 if equal, else negative or positive as for memcmp
 */
int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}
