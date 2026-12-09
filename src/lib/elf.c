#include "lib/elf.h"
#include "lib/analyzer.h"
#include "lib/lib.h"
#include "shared/kernal.h"

/* Values from the ELF-64 Object File Format and the System V x86-64 psABI. */
#define PAGE_SIZE          4096
#define ELF_CLASS64        2 /* e_ident[EI_CLASS]: 64-bit */
#define ELF_DATA_LSB       1 /* e_ident[EI_DATA]: little-endian */
#define ELF_TYPE_EXEC      2 /* e_type: linked at a fixed address */
#define ELF_TYPE_DYN       3 /* e_type: position-independent */
#define ELF_MACHINE_X86_64 62
#define PT_LOAD            1 /* a segment to lay out in memory */
#define PT_DYNAMIC         2 /* the dynamic section: relocations, needed libraries */
#define PT_NOTE            4 /* notes: a name, a type and data each */
#define PF_X               1 /* segment flags */
#define PF_W               2
#define DT_NULL            0 /* dynamic section tags */
#define DT_NEEDED          1
#define DT_RELA            7
#define DT_RELASZ          8
#define DT_RELAENT         9
#define DT_REL             17
#define DT_JMPREL          23
#define DT_RELR            36
#define R_X86_64_NONE      0
#define R_X86_64_RELATIVE  8             /* the load base plus the addend */
#define IMAGE_MAX          0xFFFFFFFFull /* image_t's offsets are 32-bit */

typedef struct __attribute__((packed)) {
    uint8_t  ident[16]; /* "\x7F" "ELF", class, data, version, ... */
    uint16_t type;
    uint16_t machine;
    uint32_t version;
    uint64_t entry;
    uint64_t phoff; /* where the program headers are in the file */
    uint64_t shoff;
    uint32_t flags;
    uint16_t ehsize;
    uint16_t phentsize;
    uint16_t phnum;
    uint16_t shentsize;
    uint16_t shnum;
    uint16_t shstrndx;
} elf_header_t;

typedef struct __attribute__((packed)) {
    uint32_t type; /* PT_* */
    uint32_t flags;
    uint64_t offset; /* in the file */
    uint64_t vaddr;  /* in memory */
    uint64_t paddr;
    uint64_t filesz; /* bytes in the file; the rest of memsz is zeroed */
    uint64_t memsz;
    uint64_t align;
} segment_t;

typedef struct __attribute__((packed)) {
    int64_t  tag; /* DT_* */
    uint64_t value;
} dynamic_t;

typedef struct __attribute__((packed)) {
    uint64_t offset; /* the address to change */
    uint64_t info;   /* the type in the low 32 bits, the symbol above */
    int64_t  addend;
} rela_t;

/**
 * Locates the ELF header and the program headers in an ELF file, checking
 * that it is an x86-64 executable and that they lie within it.
 *
 * @param file       the file's contents
 * @param file_size  its size in bytes
 * @param eh         receives the ELF header
 * @param ph         receives the program headers
 * @return           NULL on success, or an error message
 */
static const char *headers(const uint8_t *file, uint64_t file_size, const elf_header_t **eh,
                           const segment_t **ph) {
    /* A 64-bit little-endian file, for x86-64, that can be run. */
    *eh = (const elf_header_t *)file;
    if (file_size < sizeof **eh || !elf_recognize(file, file_size)) {
        return "not an ELF file";
    }
    if ((*eh)->ident[4] != ELF_CLASS64 || (*eh)->ident[5] != ELF_DATA_LSB) {
        return "not a 64-bit little-endian ELF file";
    }
    if ((*eh)->machine != ELF_MACHINE_X86_64) {
        return "not an x86-64 image";
    }
    if ((*eh)->type != ELF_TYPE_EXEC && (*eh)->type != ELF_TYPE_DYN) {
        return "not an executable image";
    }

    /* The program headers say what goes where in memory. */
    if ((*eh)->phentsize != sizeof(segment_t) || (*eh)->phnum == 0) {
        return "no program headers";
    }
    if ((*eh)->phoff > file_size
        || (uint64_t)(*eh)->phnum * sizeof(segment_t) > file_size - (*eh)->phoff) {
        return "truncated program headers";
    }
    *ph = (const segment_t *)(file + (*eh)->phoff);
    return NULL;
}

/**
 * Checks every loadable segment against the file and finds the pages they
 * cover together, and the alignment they all share.
 *
 * @param eh         the ELF header
 * @param ph         the program headers
 * @param file_size  the file's size in bytes
 * @param out        receives the image base, size and section alignment
 * @return           NULL if the segments are fine, or an error message
 */
static const char *check_segments(const elf_header_t *eh, const segment_t *ph, uint64_t file_size,
                                  image_t *out) {
    uint64_t low = UINT64_MAX, high = 0;
    uint32_t align = PAGE_SIZE;
    for (int i = 0; i < eh->phnum; i++) {
        const segment_t *s = &ph[i];
        if (s->type != PT_LOAD || s->memsz == 0) {
            continue;
        }
        if (s->filesz > s->memsz || s->offset > file_size || s->filesz > file_size - s->offset) {
            return "segment data beyond end of file";
        }
        if (s->memsz > UINT64_MAX - s->vaddr) {
            return "segment beyond the address space";
        }
        low  = s->vaddr < low ? s->vaddr : low;
        high = s->vaddr + s->memsz > high ? s->vaddr + s->memsz : high;
        while (s->vaddr & (align - 1)) {
            align >>= 1;
        }
    }

    /* The image is loaded in whole pages, from the page of the lowest one. */
    if (low == UINT64_MAX) {
        return "nothing to load";
    }
    out->image_base = low & ~(uint64_t)(PAGE_SIZE - 1);
    if (high - out->image_base > IMAGE_MAX) {
        return "image too large";
    }
    out->image_size        = (high - out->image_base + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
    out->section_alignment = align;
    return NULL;
}

/**
 * Finds the relocation table in the dynamic section's entries. Only a
 * table with addends (DT_RELA) is understood: one without (DT_REL), the
 * compressed kind (DT_RELR) and the PLT's (DT_JMPREL) are refused.
 *
 * @param dyn     the entries, in the file
 * @param count   how many there are at most (a DT_NULL one ends them)
 * @param rela    receives the table's address, 0 if there is none
 * @param relasz  receives its size in bytes
 * @return        NULL on success, or an error message
 */
static const char *find_rela(const dynamic_t *dyn, uint64_t count, uint64_t *rela,
                             uint64_t *relasz) {
    *rela = *relasz = 0;
    for (uint64_t i = 0; i < count && dyn[i].tag != DT_NULL; i++) {
        switch (dyn[i].tag) {
        case DT_RELA:
            *rela = dyn[i].value;
            break;
        case DT_RELASZ:
            *relasz = dyn[i].value;
            break;
        case DT_RELAENT:
            if (dyn[i].value != sizeof(rela_t)) {
                return "bad relocation table";
            }
            break;
        case DT_REL:
        case DT_RELR:
        case DT_JMPREL:
            return "unsupported relocation table";
        default:
            break;
        }
    }
    return NULL;
}

/**
 * Finds the dynamic section, if there is one, and the relocation table it
 * names, and records where both lie in the image.
 *
 * @param file       the file's contents
 * @param file_size  its size in bytes
 * @param eh         the ELF header
 * @param ph         the program headers
 * @param out        has the image base and size; receives the tables' places
 * @return           NULL on success, or an error message
 */
static const char *read_dynamic(const uint8_t *file, uint64_t file_size, const elf_header_t *eh,
                                const segment_t *ph, image_t *out) {
    out->reloc_rva = out->reloc_size = out->import_rva = out->import_size = 0;
    const segment_t *dyn                                                  = NULL;
    for (int i = 0; i < eh->phnum && !dyn; i++) {
        dyn = ph[i].type == PT_DYNAMIC ? &ph[i] : NULL;
    }
    if (!dyn) {
        return NULL; /* linked statically: nothing to relocate or import */
    }

    /* The dynamic section lies in a loaded segment: image_imports reads it there. */
    uint64_t at = dyn->vaddr - out->image_base;
    if (dyn->offset > file_size || dyn->filesz > file_size - dyn->offset
        || dyn->vaddr < out->image_base || at > out->image_size
        || dyn->filesz > out->image_size - at) {
        return "dynamic section outside the image";
    }
    out->import_rva  = (uint32_t)at;
    out->import_size = (uint32_t)dyn->filesz;

    /* So does the relocation table, which image_relocate reads there. */
    uint64_t    rela, relasz;
    const char *error = find_rela((const dynamic_t *)(file + dyn->offset),
                                  dyn->filesz / sizeof(dynamic_t), &rela, &relasz);
    if (error || rela == 0) {
        return error;
    }
    at = rela - out->image_base;
    if (rela < out->image_base || at > out->image_size || relasz > out->image_size - at) {
        return "relocations outside the image";
    }
    out->reloc_rva  = (uint32_t)at;
    out->reloc_size = (uint32_t)relasz;
    return NULL;
}

/**
 * Whether a file is in the ELF format: it starts with "\x7F" "ELF".
 * elf_inspect checks the rest.
 *
 * @param file       the file's contents
 * @param file_size  its size in bytes
 * @return           true if it starts with the ELF magic number
 */
bool elf_recognize(const uint8_t *file, uint64_t file_size) {
    return file_size >= 4 && file[0] == 0x7F && file[1] == 'E' && file[2] == 'L' && file[3] == 'F';
}

/**
 * Takes a program's memory note (shared/kernal.h) from one note entry, if
 * it is that note.
 *
 * @param entry  the entry: name and data sizes, type, then name and data
 * @param name   where its name starts
 * @param desc   where its data starts
 * @param out    receives the stack and heap sizes
 */
static void take_note(const uint8_t *entry, const uint8_t *name, const uint8_t *desc,
                      image_t *out) {
    uint32_t name_size, desc_size, type;
    memcpy(&name_size, entry, 4);
    memcpy(&desc_size, entry + 4, 4);
    memcpy(&type, entry + 8, 4);
    if (type != KERNAL_NOTE_MEMORY || name_size != sizeof KERNAL_NOTE_NAME || desc_size != 16
        || memcmp(name, KERNAL_NOTE_NAME, sizeof KERNAL_NOTE_NAME) != 0) {
        return;
    }
    memcpy(&out->stack_size, desc, 8);
    memcpy(&out->heap_size, desc + 8, 8);
}

/**
 * Reads the notes of one PT_NOTE segment: each a 12-byte head (name size,
 * data size, type), the name and the data, each padded to the segment's
 * alignment (4, or 8).
 *
 * @param notes  the segment's bytes in the file
 * @param size   how many
 * @param align  the segment's alignment
 * @param out    receives what take_note finds
 */
static void read_notes(const uint8_t *notes, uint64_t size, uint64_t align, image_t *out) {
    uint64_t pad = align == 8 ? 7 : 3;
    uint64_t at  = 0;
    while (at + 12 <= size) {
        uint32_t name_size, desc_size;
        memcpy(&name_size, notes + at, 4);
        memcpy(&desc_size, notes + at + 4, 4);
        uint64_t name = at + 12;
        uint64_t desc = (name + name_size + pad) & ~pad;
        uint64_t next = (desc + desc_size + pad) & ~pad;
        if (desc + desc_size > size) {
            return;
        }
        take_note(notes + at, notes + name, notes + desc, out);
        at = next;
    }
}

/**
 * Finds what a program asks for as it starts, in its notes (PT_NOTE
 * segments): the memory note SIXTYFOUR_MEMORY writes.
 *
 * @param file       the file's contents
 * @param file_size  its size in bytes
 * @param eh         its ELF header
 * @param ph         its program headers
 * @param out        receives the stack and heap sizes; 0 without the note
 */
static void read_memory_note(const uint8_t *file, uint64_t file_size, const elf_header_t *eh,
                             const segment_t *ph, image_t *out) {
    out->stack_size = out->heap_size = 0;
    for (int i = 0; i < eh->phnum; i++) {
        bool inside = ph[i].offset <= file_size && ph[i].filesz <= file_size - ph[i].offset;
        if (ph[i].type == PT_NOTE && inside) {
            read_notes(file + ph[i].offset, ph[i].filesz, ph[i].align, out);
        }
    }
}

/**
 * Validates an ELF64 x86-64 image in memory and describes it.
 *
 * @param file       the file's contents
 * @param file_size  its size in bytes
 * @param out        receives the image base, size and entry point, and what
 *                   a program asks for as it starts
 * @return           NULL on success, or a short error message
 */
const char *elf_inspect(const uint8_t *file, uint64_t file_size, image_t *out) {
    const elf_header_t *eh;
    const segment_t    *ph;
    const char         *error = headers(file, file_size, &eh, &ph);
    if (error || (error = check_segments(eh, ph, file_size, out)) != NULL) {
        return error;
    }
    read_memory_note(file, file_size, eh, ph, out);

    if (eh->entry < out->image_base || eh->entry - out->image_base >= out->image_size) {
        return "entry point outside the image";
    }
    out->entry_rva = eh->entry - out->image_base;
    return read_dynamic(file, file_size, eh, ph, out);
}

/**
 * Lays out a validated image in memory: copies each loadable segment's
 * data to its place in dest and zeroes everything else, including .bss.
 *
 * @param file   the file's contents, already checked by elf_inspect
 * @param image  what elf_inspect returned for it
 * @param dest   image_size bytes to load the image into
 */
void elf_load(const uint8_t *file, const image_t *image, uint8_t *dest) {
    const elf_header_t *eh;
    const segment_t    *ph;
    const char         *error = headers(file, (uint64_t)-1, &eh, &ph);
    ANALYZER_ASSUME(!error); /* the inspect function checked it */

    /* The first segment holds the ELF header itself, as ld.lld lays it out. */
    memset(dest, 0, image->image_size);
    for (int i = 0; i < eh->phnum; i++) {
        if (ph[i].type == PT_LOAD && ph[i].filesz) {
            memcpy(dest + (ph[i].vaddr - image->image_base), file + ph[i].offset, ph[i].filesz);
        }
    }
}

/**
 * Moves a loaded image to another address: writes every address its
 * relocation table lists. ld.lld leaves those places empty and keeps the
 * value in the table (the addend), so this is needed even when the image
 * stays where it was linked.
 *
 * @param dest   the image, as elf_load laid it out
 * @param image  what elf_inspect returned for it
 * @param base   the address it will run at
 * @return       NULL on success, or an error message
 */
const char *elf_relocate(uint8_t *dest, const image_t *image, uint64_t base) {
    uint64_t delta = base - image->image_base;
    if (image->reloc_size == 0) {
        return delta ? "no relocations" : NULL;
    }

    /* Only link-time addresses to move by delta: no symbols to look up. */
    for (uint32_t off = 0; off + sizeof(rela_t) <= image->reloc_size; off += sizeof(rela_t)) {
        rela_t r;
        memcpy(&r, dest + image->reloc_rva + off, sizeof r);
        uint32_t type = (uint32_t)r.info;
        uint64_t at   = r.offset - image->image_base;
        if (type == R_X86_64_NONE) {
            continue;
        }
        if (type != R_X86_64_RELATIVE || r.offset < image->image_base
            || at > image->image_size - 8) {
            return "unsupported relocation";
        }
        uint64_t value = (uint64_t)r.addend + delta;
        memcpy(dest + at, &value, 8);
    }
    return NULL;
}

/**
 * What the segment that holds an address of the image may be used for, as
 * its flags say, for mapping its pages.
 *
 * @param file   the file's contents, already checked by elf_inspect
 * @param image  what elf_inspect returned for it
 * @param rva    an address in the image, relative to its base
 * @return       IMAGE_EXECUTE and IMAGE_WRITE as they apply; 0 for read-only
 *               data, the headers and gaps
 */
uint32_t elf_section_flags(const uint8_t *file, const image_t *image, uint64_t rva) {
    const elf_header_t *eh;
    const segment_t    *ph;
    const char         *error = headers(file, (uint64_t)-1, &eh, &ph);
    ANALYZER_ASSUME(!error); /* the inspect function checked it */

    uint64_t address = image->image_base + rva;
    for (int i = 0; i < eh->phnum; i++) {
        if (ph[i].type == PT_LOAD && address >= ph[i].vaddr
            && address - ph[i].vaddr < ph[i].memsz) {
            return (ph[i].flags & PF_X ? IMAGE_EXECUTE : 0)
                   | (ph[i].flags & PF_W ? IMAGE_WRITE : 0);
        }
    }
    return 0;
}

/**
 * Whether a loaded image needs a shared library: its dynamic section
 * names one (DT_NEEDED).
 *
 * @param dest   the image, as elf_load laid it out
 * @param image  what elf_inspect returned for it
 * @return       true if it imports anything
 */
bool elf_imports(const uint8_t *dest, const image_t *image) {
    for (uint32_t off = 0; off + sizeof(dynamic_t) <= image->import_size;
         off += sizeof(dynamic_t)) {
        dynamic_t d;
        memcpy(&d, dest + image->import_rva + off, sizeof d);
        if (d.tag == DT_NULL) {
            break;
        }
        if (d.tag == DT_NEEDED) {
            return true;
        }
    }
    return false;
}
