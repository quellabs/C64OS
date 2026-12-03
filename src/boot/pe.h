/* Minimal PE32+ image loader for the kernel (x86-64, no imports). */
#ifndef C64OS_PE_H
#define C64OS_PE_H

#include <stdint.h>

typedef struct {
    uint64_t image_base;    /* link address (virtual) */
    uint64_t image_size;    /* SizeOfImage, rounded up to whole pages */
    uint64_t entry_rva;     /* entry point, relative to image_base */
} pe_image_t;

/* Validates a PE32+ x86-64 image in memory and fills *out.
 * Returns NULL on success, or a short error message. */
const char *pe_inspect(const uint8_t *file, uint64_t file_size, pe_image_t *out);

/* Copies headers and sections to dest (image_size bytes, as laid out in
 * memory) and zeroes everything else, including .bss. */
void pe_load(const uint8_t *file, const pe_image_t *image, uint8_t *dest);

#endif
