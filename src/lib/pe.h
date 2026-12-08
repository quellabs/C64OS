/* Minimal PE32+ image loader (x86-64, no imports): the boot loader uses it
 * for the kernel, the kernel for programs (.PRG) and for KERNAL extensions
 * (.KXT), which it also relocates. */
#ifndef SIXTYFOUR_PE_H
#define SIXTYFOUR_PE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint64_t image_base;        /* link address (virtual) */
    uint64_t image_size;        /* SizeOfImage, rounded up to whole pages */
    uint64_t entry_rva;         /* entry point, relative to image_base */
    uint32_t section_alignment; /* SectionAlignment */
    uint32_t reloc_rva;         /* base relocation table; 0 if there is none */
    uint32_t reloc_size;
    uint32_t import_rva; /* import table; 0 if there is none */
    uint32_t import_size;
} pe_image_t;

/* Section characteristics (PE format, "Section Flags"). */
#define PE_SECTION_EXECUTE 0x20000000u
#define PE_SECTION_WRITE   0x80000000u

const char *pe_inspect(const uint8_t *file, uint64_t file_size, pe_image_t *out);

void pe_load(const uint8_t *file, const pe_image_t *image, uint8_t *dest);

const char *pe_relocate(uint8_t *dest, const pe_image_t *image, uint64_t base);

uint32_t pe_section_flags(const uint8_t *file, uint64_t rva);

bool pe_imports(const uint8_t *dest, const pe_image_t *image);

#endif
