#include "lib/pe.h"
#include "lib/analyzer.h"
#include "lib/lib.h"

#define IMAGE_FILE_MACHINE_AMD64 0x8664
#define PE32PLUS_MAGIC           0x020B
#define PAGE_SIZE                4096
#define MZ_MAGIC                 0x5A4D      /* "MZ" */
#define PE_SECTION_EXECUTE       0x20000000u /* section flags (PE format, "Section Flags") */
#define PE_SECTION_WRITE         0x80000000u

typedef struct __attribute__((packed)) {
    uint16_t e_magic; /* "MZ" */
    uint8_t  unused[58];
    uint32_t e_lfanew; /* offset of the PE signature */
} dos_header_t;

typedef struct __attribute__((packed)) {
    uint32_t signature; /* "PE\0\0" */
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
    uint32_t checksum;
    uint16_t subsystem, dll_characteristics;
    uint64_t stack_reserve, stack_commit, heap_reserve, heap_commit;
    uint32_t loader_flags;
    uint32_t number_of_rva_and_sizes; /* data directories that follow */

    struct {
        uint32_t rva, size;
    } directories[16];
} optional_header_t;

#define DIRECTORY_IMPORT       1
#define DIRECTORY_RELOC        5
#define RELOC_ABSOLUTE         0  /* padding: nothing to do */
#define RELOC_DIR64            10 /* a 64-bit address */
#define IMPORT_DESCRIPTOR_SIZE 20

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
static const char *headers(const uint8_t *file, uint64_t file_size, const pe_header_t **pe,
                           const optional_header_t **opt, const section_header_t **sections) {
    /* The DOS header ("MZ") says where the PE header is. */
    const dos_header_t *dos = (const dos_header_t *)file;
    if (file_size < sizeof *dos || dos->e_magic != MZ_MAGIC) {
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
 * Whether a file is in the PE format: it starts with an MS-DOS header
 * ("MZ"). pe_inspect checks the rest.
 *
 * @param file       the file's contents
 * @param file_size  its size in bytes
 * @return           true if it starts with "MZ"
 */
bool pe_recognize(const uint8_t *file, uint64_t file_size) {
    return file_size >= 2 && file[0] == 'M' && file[1] == 'Z';
}

/**
 * Validates a PE32+ x86-64 image in memory and describes it.
 *
 * @param file       the file's contents
 * @param file_size  its size in bytes
 * @param out        receives the image base, size and entry point
 * @return           NULL on success, or a short error message
 */
const char *pe_inspect(const uint8_t *file, uint64_t file_size, image_t *out) {
    const pe_header_t       *pe;
    const optional_header_t *opt;
    const section_header_t  *sec;
    const char              *error = headers(file, file_size, &pe, &opt, &sec);
    if (error) {
        return error;
    }

    /* The image is loaded in whole pages, at a page-aligned base. */
    uint64_t image_size =
        ((uint64_t)opt->size_of_image + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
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

    out->image_base        = opt->image_base;
    out->image_size        = image_size;
    out->entry_rva         = opt->address_of_entry_point;
    out->section_alignment = opt->section_alignment;
    out->reloc_rva = out->reloc_size = out->import_rva = out->import_size = 0;
    if (opt->number_of_rva_and_sizes > DIRECTORY_RELOC) {
        out->import_rva  = opt->directories[DIRECTORY_IMPORT].rva;
        out->import_size = opt->directories[DIRECTORY_IMPORT].size;
        out->reloc_rva   = opt->directories[DIRECTORY_RELOC].rva;
        out->reloc_size  = opt->directories[DIRECTORY_RELOC].size;
    }
    if ((uint64_t)out->reloc_rva + out->reloc_size > image_size
        || (uint64_t)out->import_rva + out->import_size > image_size) {
        return "relocations or imports outside the image";
    }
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
void pe_load(const uint8_t *file, const image_t *image, uint8_t *dest) {
    const pe_header_t       *pe;
    const optional_header_t *opt;
    const section_header_t  *sec;
    const char              *error = headers(file, (uint64_t)-1, &pe, &opt, &sec);
    ANALYZER_ASSUME(!error); /* the inspect function checked it */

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

/**
 * Applies one block of base relocations: the fixups of one 4 KiB page.
 * Only 64-bit addresses are expected in an x86-64 image.
 *
 * @param dest   the loaded image
 * @param image  what pe_inspect returned for it
 * @param block  the block: page RVA, block size, then 16-bit entries
 * @param delta  what to add to each address
 * @return       NULL on success, or an error message
 */
static const char *relocate_block(uint8_t *dest, const image_t *image, const uint8_t *block,
                                  uint64_t delta) {
    uint32_t page, size;
    memcpy(&page, block, 4);
    memcpy(&size, block + 4, 4);

    /* Each entry: the type in the top 4 bits, the offset in the page below. */
    for (uint32_t off = 8; off + 2 <= size; off += 2) {
        uint16_t entry;
        memcpy(&entry, block + off, 2);
        uint64_t at = (uint64_t)page + (entry & 0xFFF);
        if (entry >> 12 == RELOC_ABSOLUTE) {
            continue;
        }
        if (entry >> 12 != RELOC_DIR64 || at + 8 > image->image_size) {
            return "unsupported relocation";
        }
        uint64_t value;
        memcpy(&value, dest + at, 8);
        value += delta;
        memcpy(dest + at, &value, 8);
    }
    return NULL;
}

/**
 * Moves a loaded image to another address: adds the difference to every
 * address its base relocation table lists.
 *
 * @param dest   the image, as pe_load laid it out
 * @param image  what pe_inspect returned for it
 * @param base   the address it will run at
 * @return       NULL on success, or an error message
 */
const char *pe_relocate(uint8_t *dest, const image_t *image, uint64_t base) {
    uint64_t delta = base - image->image_base;
    if (image->reloc_size == 0) {
        return delta ? "no relocations" : NULL;
    }

    /* Blocks follow each other; each gives its own size. */
    const uint8_t *table = dest + image->reloc_rva;
    for (uint32_t off = 0; off + 8 <= image->reloc_size;) {
        uint32_t size;
        memcpy(&size, table + off + 4, 4);
        if (size < 8 || off + size > image->reloc_size) {
            return "bad relocation table";
        }
        const char *error = relocate_block(dest, image, table + off, delta);
        if (error) {
            return error;
        }
        off += size;
    }
    return NULL;
}

/**
 * What the section that holds an address of the image may be used for, as
 * its characteristics say, for mapping its pages.
 *
 * @param file  the file's contents, already checked by pe_inspect
 * @param rva   an address in the image, relative to its base
 * @return      IMAGE_EXECUTE and IMAGE_WRITE as they apply; 0 for read-only
 *              data, the headers and gaps
 */
uint32_t pe_section_flags(const uint8_t *file, uint64_t rva) {
    const pe_header_t       *pe;
    const optional_header_t *opt;
    const section_header_t  *sec;
    const char              *error = headers(file, (uint64_t)-1, &pe, &opt, &sec);
    ANALYZER_ASSUME(!error); /* the inspect function checked it */

    for (int i = 0; i < pe->number_of_sections; i++) {
        uint64_t start = sec[i].virtual_address;
        if (rva >= start && rva < start + sec[i].virtual_size) {
            uint32_t c = sec[i].characteristics;
            return (c & PE_SECTION_EXECUTE ? IMAGE_EXECUTE : 0)
                   | (c & PE_SECTION_WRITE ? IMAGE_WRITE : 0);
        }
    }
    return 0;
}

/**
 * Whether a loaded image imports functions from another image. The
 * linker leaves an import table even when nothing is imported: then its
 * first descriptor, which would name the first DLL, is empty.
 *
 * @param dest   the image, as pe_load laid it out
 * @param image  what pe_inspect returned for it
 * @return       true if it imports anything
 */
bool pe_imports(const uint8_t *dest, const image_t *image) {
    if (image->import_size == 0) {
        return false;
    }
    if (image->import_size < IMPORT_DESCRIPTOR_SIZE) {
        return true; /* not a table that can be read: take it as imports */
    }

    /* The descriptor's Name field (offset 12) is the DLL's name. */
    uint32_t name;
    memcpy(&name, dest + image->import_rva + 12, 4);
    return name != 0;
}
