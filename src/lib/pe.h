/* Minimal PE32+ image loader (x86-64, no imports): the boot loader uses it
 * for the kernel, the kernel for programs (.PRG). */
#ifndef C64OS_PE_H
#define C64OS_PE_H

#include <stdint.h>

typedef struct {
    uint64_t image_base;    /* link address (virtual) */
    uint64_t image_size;    /* SizeOfImage, rounded up to whole pages */
    uint64_t entry_rva;     /* entry point, relative to image_base */
} pe_image_t;

const char *pe_inspect(const uint8_t *file, uint64_t file_size, pe_image_t *out);

void pe_load(const uint8_t *file, const pe_image_t *image, uint8_t *dest);

#endif
