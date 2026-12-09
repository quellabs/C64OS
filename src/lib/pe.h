/* The PE32+ loader (x86-64, no imports) behind image.c, for images as
 * MinGW's linker writes them: SIXTYFOUR's own are ELF (elf.c), and the
 * boot loader, its one PE32+ file, the firmware loads. Only image.c calls these;
 * everything else goes through lib/image.h. */
#ifndef SIXTYFOUR_PE_H
#define SIXTYFOUR_PE_H

#include "lib/image.h"

bool pe_recognize(const uint8_t *file, uint64_t file_size);

const char *pe_inspect(const uint8_t *file, uint64_t file_size, image_t *out);

void pe_load(const uint8_t *file, const image_t *image, uint8_t *dest);

const char *pe_relocate(uint8_t *dest, const image_t *image, uint64_t base);

uint32_t pe_section_flags(const uint8_t *file, uint64_t rva);

bool pe_imports(const uint8_t *dest, const image_t *image);

#endif
