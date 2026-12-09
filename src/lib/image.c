#include "lib/image.h"
#include "lib/elf.h"
#include "lib/pe.h"

/*
 * Each function hands the work to the image's format: a switch with one
 * case per format, the format's loader in lib/.
 */

/**
 * Checks an executable file in memory and describes it: tells its format
 * by its first bytes, then lets that format's loader check the rest.
 *
 * @param file       the file's contents
 * @param file_size  its size in bytes
 * @param out        receives the format, base, size and entry point
 * @return           NULL on success, or a short error message
 */
const char *image_inspect(const uint8_t *file, uint64_t file_size, image_t *out) {
    out->stack_size = out->heap_size = 0; /* only an ELF program's note gives them */
    if (pe_recognize(file, file_size)) {
        out->format = IMAGE_FORMAT_PE;
        return pe_inspect(file, file_size, out);
    }
    if (elf_recognize(file, file_size)) {
        out->format = IMAGE_FORMAT_ELF;
        return elf_inspect(file, file_size, out);
    }
    return "not an executable image";
}

/**
 * Lays out a checked image in memory: copies what the file holds to its
 * place and zeroes the rest, including .bss.
 *
 * @param file   the file's contents, already checked by image_inspect
 * @param image  what image_inspect returned for it
 * @param dest   image_size bytes to load the image into
 */
void image_load(const uint8_t *file, const image_t *image, uint8_t *dest) {
    switch (image->format) {
    case IMAGE_FORMAT_PE:
        pe_load(file, image, dest);
        break;
    case IMAGE_FORMAT_ELF:
        elf_load(file, image, dest);
        break;
    default:
        break;
    }
}

/**
 * Moves a loaded image to another address, through its relocations.
 *
 * @param dest   the image, as image_load laid it out
 * @param image  what image_inspect returned for it
 * @param base   the address it will run at
 * @return       NULL on success, or an error message
 */
const char *image_relocate(uint8_t *dest, const image_t *image, uint64_t base) {
    switch (image->format) {
    case IMAGE_FORMAT_PE:
        return pe_relocate(dest, image, base);
    case IMAGE_FORMAT_ELF:
        return elf_relocate(dest, image, base);
    default:
        return "unknown image format";
    }
}

/**
 * What the memory at an address of the image may be used for, for mapping
 * its pages.
 *
 * @param file   the file's contents, already checked by image_inspect
 * @param image  what image_inspect returned for it
 * @param rva    an address in the image, relative to its base
 * @return       IMAGE_EXECUTE and IMAGE_WRITE as they apply; 0 for read-only
 *               data, the headers and gaps
 */
uint32_t image_section_flags(const uint8_t *file, const image_t *image, uint64_t rva) {
    switch (image->format) {
    case IMAGE_FORMAT_PE:
        return pe_section_flags(file, rva);
    case IMAGE_FORMAT_ELF:
        return elf_section_flags(file, image, rva);
    default:
        return 0;
    }
}

/**
 * Whether a loaded image needs functions from another image, which
 * SIXTYFOUR does not supply: its images reach the KERNAL through system
 * calls or the extension API.
 *
 * @param dest   the image, as image_load laid it out
 * @param image  what image_inspect returned for it
 * @return       true if it imports anything
 */
bool image_imports(const uint8_t *dest, const image_t *image) {
    switch (image->format) {
    case IMAGE_FORMAT_PE:
        return pe_imports(dest, image);
    case IMAGE_FORMAT_ELF:
        return elf_imports(dest, image);
    default:
        return true;
    }
}
