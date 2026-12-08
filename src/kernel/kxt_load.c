#include "kernel/extensions.h"
#include "drivers/kxt.h"
#include "kernel/console.h"
#include "kernel/pages.h"
#include "arch/x86_64/paging.h"
#include "lib/pe.h"

static uint64_t next_base = KXT_BASE; /* where the next extension goes */

/**
 * Checks what an extension file's PE header says, beyond what pe_inspect
 * checks: whole-page sections (each mapped with its own rights), a tag
 * inside the image, and room in the extension area.
 *
 * @param pe  what pe_inspect returned
 * @return    NULL if it can be loaded, or why not
 */
static const char *check_image(const pe_image_t *pe) {
    if (pe->section_alignment != PAGE_SIZE) {
        return "SECTIONS NOT PAGE-ALIGNED";
    }
    if (pe->entry_rva + sizeof(kxt_tag_t) > pe->image_size) {
        return "NO TAG";
    }
    if (pe->image_size > KXT_END - next_base) {
        return "NO ROOM FOR IT";
    }
    return NULL;
}

/**
 * Maps a loaded image's pages at its address, each with the rights of its
 * section: code read-only and executable, data writable and not
 * executable, read-only data and the headers neither.
 *
 * @param file  the file, for its section table
 * @param pe    what pe_inspect returned for it
 * @param phys  where the loaded image is
 * @param base  where it runs
 * @return      false if a page could not be mapped
 */
static bool map_image(const uint8_t *file, const pe_image_t *pe, uint64_t phys, uint64_t base) {
    for (uint64_t off = 0; off < pe->image_size; off += PAGE_SIZE) {
        uint32_t section = pe_section_flags(file, off);
        uint64_t flags   = (section & PE_SECTION_WRITE ? PAGE_WRITABLE : 0)
                           | (section & PE_SECTION_EXECUTE ? 0 : PAGE_NOEXEC);
        if (!paging_map_kernel(base + off, phys + off, flags)) {
            return false;
        }
    }
    return true;
}

/**
 * Loads one extension file into the extension area: lays the image out in fresh
 * pages, relocates it to its address there, maps it and takes in its tag.
 *
 * @param file  the file, as the loader read it
 * @return      NULL on success, or why it was refused
 */
static const char *load_file(const boot_extension_t *file) {
    const uint8_t *data = phys_to_virt(file->phys);
    pe_image_t     pe;
    const char    *error = pe_inspect(data, file->size, &pe);
    if (error || (error = check_image(&pe)) != NULL) {
        return error;
    }

    /* Laid out and relocated through the physical memory window, before
     * the code is mapped read-only. */
    uint64_t pages = pe.image_size / PAGE_SIZE;
    uint64_t phys  = page_alloc(pages);
    if (!phys) {
        return "OUT OF MEMORY";
    }
    /* No imports: an extension reaches the KERNAL through the extension API. */
    uint64_t base = next_base;
    pe_load(data, &pe, phys_to_virt(phys));
    if (pe_imports(phys_to_virt(phys), &pe)) {
        error = "IT IMPORTS FUNCTIONS";
    } else {
        error = pe_relocate(phys_to_virt(phys), &pe, base);
    }
    if (error) {
        page_free(phys, pages);
        return error;
    }

    next_base += pe.image_size;
    if (!map_image(data, &pe, phys, base)) {
        return "CANNOT MAP IT";
    }
    return kxt_register((const kxt_tag_t *)(uintptr_t)(base + pe.entry_rva), base, pe.image_size);
}

/**
 * Prints why an extension file was refused, in capitals: "?CANNOT LOAD
 * NVME.KXT: NO TAG".
 *
 * @param name   the file's name
 * @param error  why
 */
static void put_refused(const char *name, const char *error) {
    char   text[64];
    size_t n = 0;
    for (; error[n] && n + 1 < sizeof text; n++) {
        text[n] = error[n] >= 'a' && error[n] <= 'z' ? (char)(error[n] - 32) : error[n];
    }
    text[n] = '\0';

    console_puts("?CANNOT LOAD ");
    console_puts(name);
    console_puts(": ");
    console_puts(text);
    console_puts("\n");
}

/**
 * Loads the KERNAL extensions the loader read from \EXTENSIONS, and gives their
 * pages back: each image was copied. A file that cannot be loaded is
 * named on the screen; without any the machine still starts, without
 * drives or USB, and says so.
 *
 * @param info  the boot info, with the list of files
 */
void kxt_load_files(const boot_info_t *info) {
    if (!info->extensions || info->extension_count == 0) {
        console_puts("?NO EXTENSIONS IN \\EXTENSIONS\n");
        return;
    }

    const boot_extension_t *files = phys_to_virt(info->extensions);
    for (uint64_t i = 0; i < info->extension_count && i < BOOT_MAX_EXTENSIONS; i++) {
        const char *error = load_file(&files[i]);
        if (error) {
            put_refused(files[i].name, error);
        }
        page_free(files[i].phys, (files[i].size + PAGE_SIZE - 1) / PAGE_SIZE);
    }
    page_free(info->extensions, 1);
}
