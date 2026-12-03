#ifndef C64OS_LIB_H
#define C64OS_LIB_H

#include <stddef.h>

/* Freestanding replacements for the C library functions GCC may call implicitly. */
void *memset(void *dst, int value, size_t n);
void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
int   memcmp(const void *a, const void *b, size_t n);

#endif
