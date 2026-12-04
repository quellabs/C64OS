#include "lib/pe.h"
#include "lib/lib.h"

#define IMAGE_FILE_MACHINE_AMD64   0x8664
#define PE32PLUS_MAGIC             0x020B
#define PAGE_SIZE                  4096

typedef struct __attribute__((packed)) {
    uint16_t e_magic;               /* "MZ" */
    uint8_t  unused[58];
    uint32_t e_lfanew;              /* offset of the PE signature */
} dos_header_t;

typedef struct __attribute__((packed)) {
    uint32_t signature;             /* "PE\0\0" */
    uint16_t machine;
    uint16_t number_of_sections;
    uint32_t time_date_stamp;
    uint32_t pointer_to_symbol_table;
    uint32_t number_of_symbols;
    uint16_t size_of_optional_header;
    uint16_t characteristics;
} pe_header_t;

typedef struct __attribute__((packed)) {
    uint16_t magic;
    uint8_t  major_linker_version, minor_linker_version;
    uint32_t size_of_code;
    uint32_t size_of_initialized_data;
    uint32_t size_of_uninitialized_data;
    uint32_t address_of_entry_point;
    uint32_t base_of_code;
    uint64_t image_base;
    uint32_t section_alignment;
    uint32_t file_alignment;
    uint16_t versions[6];
    uint32_t win32_version_value;
    uint32_t size_of_image;
    uint32_t size_of_headers;
    /* checksum, subsystem, stack/heap sizes, data directories: not needed */
} optional_header_t;

typedef struct __attribute__((packed)) {
    char     name[8];
    uint32_t virtual_size;
    uint32_t virtual_address;
    uint32_t size_of_raw_data;
    uint32_t pointer_to_raw_data;
    uint32_t pointer_to_relocations;
    uint32_t pointer_to_linenumbers;
    uint16_t number_of_relocations;
    uint16_t number_of_linenumbers;
    uint32_t characteristics;
} section_header_t;

/**
 * Locates the PE header, optional header and section table in a PE32+ file,
 * checking that they lie within it.
 *
 * @param file       the file's contents
 * @param file_size  its size in bytes
 * @param pe         receives the PE header
 * @param opt        receives the optional header
 * @param sections   receives the section table
 * @return           NULL on success, or an error message
 */
static const char *headers(const uint8_t *file, uint64_t file_size,
                           const pe_header_t **pe, const optional_header_t **opt,
                           const section_header_t **sections) {
    /* The DOS header ("MZ") says where the PE header is. */
    const dos_header_t *dos = (const dos_header_t *)file;
    if (file_size < sizeof *dos || dos->e_magic != 0x5A4D) {
        return "not an MZ/PE file";
    }
    if ((uint64_t)dos->e_lfanew + sizeof(pe_header_t) + sizeof(optional_header_t) > file_size) {
        return "truncated PE header";
    }

    /* "PE\0\0", for x86-64, followed by a PE32+ optional header. */
    *pe = (const pe_header_t *)(file + dos->e_lfanew);
    if ((*pe)->signature != 0x00004550) {
        return "missing PE signature";
    }
    if ((*pe)->machine != IMAGE_FILE_MACHINE_AMD64) {
        return "not an x86-64 image";
    }

    *opt = (const optional_header_t *)(file + dos->e_lfanew + sizeof(pe_header_t));
    if ((*opt)->magic != PE32PLUS_MAGIC) {
        return "not a PE32+ image";
    }

    /* The section table follows the optional header, whatever its size. */
    uint64_t table = dos->e_lfanew + sizeof(pe_header_t) + (*pe)->size_of_optional_header;
    if (table + (uint64_t)(*pe)->number_of_sections * sizeof(section_header_t) > file_size) {
        return "truncated section table";
    }
    *sections = (const section_header_t *)(file + table);
    return NULL;
}

/**
 * Checks that every section's data lies within the file and its place in
 * memory within the image.
 *
 * @param sec         the section table
 * @param count       number of sections
 * @param file_size   the file's size in bytes
 * @param image_size  the image's size in memory
 * @return            NULL if they do, or an error message
 */
static const char *check_sections(const section_header_t *sec, int count, uint64_t file_size,
                                  uint64_t image_size) {
    for (int i = 0; i < count; i++) {
        uint64_t raw_end = (uint64_t)sec[i].pointer_to_raw_data + sec[i].size_of_raw_data;
        uint64_t mem_end = (uint64_t)sec[i].virtual_address + sec[i].virtual_size;
        if (sec[i].size_of_raw_data && raw_end > file_size) {
            return "section data beyond end of file";
        }
        if (mem_end > image_size) {
            return "section beyond SizeOfImage";
        }
    }
    return NULL;
}

/**
 * Validates a PE32+ x86-64 image in memory and describes it.
 *
 * @param file       the file's contents
 * @param file_size  its size in bytes
 * @param out        receives the image base, size and entry point
 * @return           NULL on success, or a short error message
 */
const char *pe_inspect(const uint8_t *file, uint64_t file_size, pe_image_t *out) {
    const pe_header_t       *pe;
    const optional_header_t *opt;
    const section_header_t  *sec;
    const char              *error = headers(file, file_size, &pe, &opt, &sec);
    if (error) {
        return error;
    }

    /* The image is loaded in whole pages, at a page-aligned base. */
    uint64_t image_size = ((uint64_t)opt->size_of_image + PAGE_SIZE - 1)
                        & ~(uint64_t)(PAGE_SIZE - 1);
    if (opt->image_base & (PAGE_SIZE - 1)) {
        return "image base not page-aligned";
    }
    if (opt->size_of_headers > image_size || opt->size_of_headers > file_size) {
        return "bad SizeOfHeaders";
    }
    if (opt->address_of_entry_point >= image_size) {
        return "entry point outside the image";
    }
    if ((error = check_sections(sec, pe->number_of_sections, file_size, image_size)) != NULL) {
        return error;
    }

    out->image_base = opt->image_base;
    out->image_size = image_size;
    out->entry_rva  = opt->address_of_entry_point;
    return NULL;
}

/**
 * Lays out a validated image in memory: copies the headers and sections to
 * dest and zeroes everything else, including .bss.
 *
 * @param file   the file's contents, already checked by pe_inspect
 * @param image  what pe_inspect returned for it
 * @param dest   image_size bytes to load the image into
 */
void pe_load(const uint8_t *file, const pe_image_t *image, uint8_t *dest) {
    const pe_header_t       *pe;
    const optional_header_t *opt;
    const section_header_t  *sec;
    headers(file, (uint64_t)-1, &pe, &opt, &sec); /* already validated */

    /* Zero everything, then copy the headers and each section's data. Raw
     * data is padded to FileAlignment; copy only what the section uses.
     * The rest of VirtualSize (e.g. .bss) stays zero. */
    memset(dest, 0, image->image_size);
    memcpy(dest, file, opt->size_of_headers);
    for (int i = 0; i < pe->number_of_sections; i++) {
        uint32_t n = sec[i].size_of_raw_data;
        if (sec[i].virtual_size && sec[i].virtual_size < n) {
            n = sec[i].virtual_size;
        }
        if (n) {
            memcpy(dest + sec[i].virtual_address, file + sec[i].pointer_to_raw_data, n);
        }
    }
}
