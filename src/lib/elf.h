/* The ELF loader (ELF64, x86-64, no imports) behind image.c: the KERNAL,
 * BASIC and programs are executables (ET_EXEC) linked at their address,
 * KERNAL extensions position-independent (ET_DYN) with only
 * R_X86_64_RELATIVE relocations, as ld.lld writes them. Only image.c calls
 * these; everything else goes through lib/image.h. */
#ifndef SIXTYFOUR_ELF_H
#define SIXTYFOUR_ELF_H

#include "lib/image.h"

bool elf_recognize(const uint8_t *file, uint64_t file_size);

const char *elf_inspect(const uint8_t *file, uint64_t file_size, image_t *out);

void elf_load(const uint8_t *file, const image_t *image, uint8_t *dest);

const char *elf_relocate(uint8_t *dest, const image_t *image, uint64_t base);

uint32_t elf_section_flags(const uint8_t *file, const image_t *image, uint64_t rva);

bool elf_imports(const uint8_t *dest, const image_t *image);

#endif
