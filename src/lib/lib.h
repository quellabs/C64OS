/* Freestanding replacements for the C library functions the compiler may call implicitly. */
#ifndef SIXTYFOUR_LIB_H
#define SIXTYFOUR_LIB_H

#include <stddef.h>

void  *memset(void *dst, int value, size_t n);
void  *memcpy(void *dst, const void *src, size_t n);
void  *memmove(void *dst, const void *src, size_t n);
int    memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int    strcmp(const char *a, const char *b);

#endif
