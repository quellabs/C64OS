#include "lib/lib.h"
#include <stdint.h>

/*
 * memset, memcpy and memmove use the string instructions (rep stosb, rep
 * movsb). On current x86-64 processors these are the fast way to fill and
 * copy memory of any size: with "enhanced REP MOVSB/STOSB" (CPUID leaf 7,
 * EBX bit 9) the processor moves whole cache lines at a time. They are
 * written in assembly so that the compiler cannot turn them back into calls to
 * themselves. The direction flag is clear on entry, as the ABI requires (the
 * interrupt and system call entries clear it too).
 */

/**
 * Fills memory with a byte value. A freestanding replacement for the C
 * library function, which the compiler may also call on its own.
 *
 * @param dst    start of the memory to fill
 * @param value  the byte to store (only the low 8 bits are used)
 * @param n      number of bytes
 * @return       dst
 */
void *memset(void *dst, int value, size_t n) {
    /* cppcheck-suppress constVariablePointer ; the asm writes through it */
    void *d = dst;
    __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(value) : "memory");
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
    /* cppcheck-suppress constVariablePointer ; the asm writes through it */
    void       *d = dst;
    const void *s = src;
    __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
    return dst;
}

/**
 * Copies bytes between memory areas that may overlap. A freestanding
 * replacement for the C library function.
 *
 * @param dst  where to copy to
 * @param src  where to copy from
 * @param n    number of bytes
 * @return     dst
 */
void *memmove(void *dst, const void *src, size_t n) {
    uintptr_t d = (uintptr_t)dst, s = (uintptr_t)src;

    /* Copying forwards is safe unless dst starts inside src. */
    if (d <= s || d >= s + n) {
        return memcpy(dst, src, n);
    }

    /* Otherwise copy backwards, from the last byte down (direction flag set,
     * and cleared again after). */
    /* cppcheck-suppress constVariablePointer ; the asm writes through it */
    void       *dl = (uint8_t *)dst + n - 1;
    const void *sl = (const uint8_t *)src + n - 1;
    __asm__ volatile("std\n\trep movsb\n\tcld" : "+D"(dl), "+S"(sl), "+c"(n) : : "memory", "cc");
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

    /* Eight bytes at a time while they are equal: the refresh compares
     * whole bitmaps. */
    typedef uint64_t __attribute__((may_alias, aligned(1))) eight_t;
    while (n >= 8 && *(const eight_t *)x == *(const eight_t *)y) {
        x += 8;
        y += 8;
        n -= 8;
    }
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
