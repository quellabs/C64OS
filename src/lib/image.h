/* Executable images, whatever their file format: the boot loader loads the
 * KERNAL with these functions, the kernel BASIC, programs (.PRG) and
 * KERNAL extensions (.KXT), which it also relocates. image.c tells the
 * format by the file's first bytes and hands the work to that format's
 * loader: elf.c for ELF, which ld.lld writes for all of them, and pe.c for
 * PE32+, the format of the boot loader (BOOTX64.EFI) and of images built
 * with MinGW. Another format is a new loader with the same five functions
 * and a case in each switch of image.c; the callers stay as they are. */
#ifndef SIXTYFOUR_IMAGE_H
#define SIXTYFOUR_IMAGE_H

#include <stdbool.h>
#include <stdint.h>

/* File formats (image_t.format). */
enum {
    IMAGE_FORMAT_PE  = 1, /* PE32+, x86-64 (lib/pe.c) */
    IMAGE_FORMAT_ELF = 2, /* ELF64, x86-64 (lib/elf.c) */
};

typedef struct {
    uint32_t format;            /* IMAGE_FORMAT_* */
    uint32_t section_alignment; /* sections start at multiples of this in memory */
    uint64_t image_base;        /* link address (virtual) */
    uint64_t image_size;        /* in memory, rounded up to whole pages */
    uint64_t entry_rva;         /* entry point, relative to image_base */

    /* Where the format's relocation and import tables lie, relative to
     * image_base; their meaning is the format's own. 0: there is none. */
    uint32_t reloc_rva;
    uint32_t reloc_size;
    uint32_t import_rva;
    uint32_t import_size;

    /* What a program asks for as it starts (shared/kernal.h's memory note,
     * ELF only): its stack's size and the heap set aside; 0 if it does not. */
    uint64_t stack_size;
    uint64_t heap_size;
} image_t;

/* What the memory at an address of an image may be used for
 * (image_section_flags); neither: read-only data or headers. */
#define IMAGE_EXECUTE 0x1u
#define IMAGE_WRITE   0x2u

const char *image_inspect(const uint8_t *file, uint64_t file_size, image_t *out);

void image_load(const uint8_t *file, const image_t *image, uint8_t *dest);

const char *image_relocate(uint8_t *dest, const image_t *image, uint64_t base);

uint32_t image_section_flags(const uint8_t *file, const image_t *image, uint64_t rva);

bool image_imports(const uint8_t *dest, const image_t *image);

#endif
