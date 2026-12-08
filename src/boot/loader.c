/*
 * SIXTYFOUR OS loader (BOOTX64.EFI): the only code that talks to the firmware.
 *
 *  1. Finds the GOP framebuffer and the ACPI RSDP.
 *  2. Loads \KERNAL (a PE32+ image) from the volume it was started
 *     from, into fresh pages, \BASIC (BASIC's "ROM") as it is, for the
 *     kernel to map, and the KERNAL extensions in \EXTENSIONS (*.KXT) as they
 *     are, for the kernel to load: no disk extension is needed to read the
 *     disk extensions.
 *  3. Builds page tables: physical memory identity-mapped and again at
 *     PHYS_WINDOW_BASE, plus the kernel at its link address.
 *  4. Calls ExitBootServices, switches to the new page tables and jumps to
 *     the kernel with a boot_info_t (see shared/boot_info.h).
 */
#include "boot/efi.h"
#include "boot/paging.h"
#include "lib/image.h"
#include "lib/lib.h"
#include "shared/abi.h"
#include "shared/boot_info.h"

#define KERNEL_PATH   u"\\KERNAL"
#define BASIC_PATH    u"\\BASIC"
#define EXTENSION_DIR u"\\EXTENSIONS"
#define INFO_SIZE     512 /* room for a directory entry and its name */
#define PAGE_SIZE     4096ULL
#define MAP_SLACK     32 /* extra descriptors: allocations grow the map */

/* kernel_entry, in entry.asm. */
typedef ASM_CALL __attribute__((noreturn)) void (*kernel_entry_t)(uint64_t boot_info);

/* The UEFI memory map, in a buffer that is kept for the kernel. */
typedef struct {
    uint8_t *buffer;
    uint64_t capacity; /* bytes allocated */
    uint64_t size;     /* bytes used */
    uint64_t key;      /* for ExitBootServices */
    uint64_t desc_size;
    uint32_t desc_version;
} memory_map_t;

static EFI_SYSTEM_TABLE  *st;
static EFI_BOOT_SERVICES *bs;

/**
 * Prints an ASCII message on the firmware console.
 *
 * @param s  the message; '\n' becomes a line break, at most 126 characters
 */
static void print(const char *s) {
    CHAR16 buf[128];
    size_t i = 0;

    /* The firmware console wants UTF-16 and CR LF line ends. */
    while (*s && i < 126) {
        if (*s == '\n') {
            buf[i++] = u'\r';
        }
        buf[i++] = (CHAR16)(unsigned char)*s++;
    }
    buf[i] = 0;
    st->ConOut->OutputString(st->ConOut, buf);
}

/**
 * Shows an error on the firmware console, waits 5 seconds so it can be read,
 * and gives the status to return to the firmware.
 *
 * @param what    what failed
 * @param detail  why, or NULL
 * @return        EFI_LOAD_ERROR
 */
static EFI_STATUS fail(const char *what, const char *detail) {
    print("SIXTYFOUR OS loader: ");
    print(what);
    if (detail) {
        print(": ");
        print(detail);
    }
    print("\n");

    bs->Stall(5 * 1000 * 1000);
    return EFI_LOAD_ERROR;
}

/**
 * Compares two UEFI GUIDs.
 *
 * @param a  first GUID
 * @param b  second GUID
 * @return   true if they are the same
 */
static bool guid_equal(const EFI_GUID *a, const EFI_GUID *b) {
    return memcmp(a, b, sizeof *a) == 0;
}

/**
 * Finds the graphics framebuffer through the firmware's Graphics Output
 * Protocol, in its current mode.
 *
 * @param out  receives the framebuffer's address, size, resolution and pixel format
 * @return     false if there is no GOP or its pixel format is not 32-bit RGB/BGR
 */
static bool find_framebuffer(framebuffer_t *out) {
    EFI_GUID                      gop_guid = EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;
    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop      = NULL;
    if (EFI_ERROR(bs->LocateProtocol(&gop_guid, NULL, (void **)&gop)) || !gop) {
        return false;
    }

    /* Bit-mask and Blt-only modes are not supported (yet). */
    const EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *mi = gop->Mode->Info;
    if (mi->PixelFormat == PixelRedGreenBlueReserved8BitPerColor) {
        out->format = PIXEL_RGBX;
    } else if (mi->PixelFormat == PixelBlueGreenRedReserved8BitPerColor) {
        out->format = PIXEL_BGRX;
    } else {
        return false;
    }

    out->base   = gop->Mode->FrameBufferBase;
    out->size   = gop->Mode->FrameBufferSize;
    out->width  = mi->HorizontalResolution;
    out->height = mi->VerticalResolution;
    out->pitch  = mi->PixelsPerScanLine;
    return true;
}

/**
 * Finds the ACPI root table in the firmware's configuration table. Prefers
 * the ACPI 2.0+ XSDP over the ACPI 1.0 RSDP.
 *
 * @param bi  receives acpi_rsdp and acpi_revision (left 0 if there is none)
 */
static void find_acpi(boot_info_t *bi) {
    EFI_GUID acpi20 = EFI_ACPI_20_TABLE_GUID;
    EFI_GUID acpi10 = EFI_ACPI_10_TABLE_GUID;

    for (uint64_t i = 0; i < st->NumberOfTableEntries; i++) {
        const EFI_CONFIGURATION_TABLE *t = &st->ConfigurationTable[i];
        if (guid_equal(&t->VendorGuid, &acpi20)) {
            bi->acpi_rsdp     = (uint64_t)(uintptr_t)t->VendorTable;
            bi->acpi_revision = 2;
            return;
        }
        if (guid_equal(&t->VendorGuid, &acpi10) && !bi->acpi_rsdp) {
            bi->acpi_rsdp     = (uint64_t)(uintptr_t)t->VendorTable;
            bi->acpi_revision = 1;
        }
    }
}

/**
 * Opens the root directory of the volume this loader was started from.
 *
 * @param image  the loader's image handle, which leads to the boot volume
 * @param root   receives the root directory
 * @return       NULL on success, or an error message
 */
static const char *open_boot_volume(EFI_HANDLE image, EFI_FILE_PROTOCOL **root) {
    EFI_GUID                         loaded_image_guid = EFI_LOADED_IMAGE_PROTOCOL_GUID;
    EFI_GUID                         fs_guid           = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
    EFI_LOADED_IMAGE_PROTOCOL       *loaded_image;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs;

    /* Image handle -> the device it was loaded from -> its file system. */
    if (EFI_ERROR(bs->HandleProtocol(image, &loaded_image_guid, (void **)&loaded_image))) {
        return "no loaded-image protocol";
    }
    if (EFI_ERROR(bs->HandleProtocol(loaded_image->DeviceHandle, &fs_guid, (void **)&fs))) {
        return "boot device has no file system";
    }
    if (EFI_ERROR(fs->OpenVolume(fs, root))) {
        return "cannot open boot volume";
    }
    return NULL;
}

/**
 * Reads the whole of an open file into pool memory.
 *
 * @param file  the file
 * @param data  receives the file's contents (EfiLoaderData pool memory)
 * @param size  receives the file's size in bytes
 * @return      NULL on success, or an error message
 */
static const char *read_whole(EFI_FILE_PROTOCOL *file, uint8_t **data, uint64_t *size) {
    /* Seeking to the end (position all-ones) gives the file size. */
    if (EFI_ERROR(file->SetPosition(file, ~0ULL)) || EFI_ERROR(file->GetPosition(file, size))
        || EFI_ERROR(file->SetPosition(file, 0))) {
        return "cannot determine file size";
    }
    if (*size == 0) {
        return "file is empty";
    }
    if (EFI_ERROR(bs->AllocatePool(EfiLoaderData, *size, (void **)data))) {
        return "out of memory";
    }

    /* Read may return less than asked for: keep going until all is there. */
    for (uint64_t done = 0; done < *size;) {
        uint64_t chunk = *size - done;
        if (EFI_ERROR(file->Read(file, &chunk, *data + done)) || chunk == 0) {
            return "read error";
        }
        done += chunk;
    }
    return NULL;
}

/**
 * Reads a whole file from the volume this loader was started from into pool
 * memory.
 *
 * @param image  the loader's image handle, which leads to the boot volume
 * @param path   the file's path on that volume
 * @param data   receives the file's contents (EfiLoaderData pool memory)
 * @param size   receives the file's size in bytes
 * @return       NULL on success, or an error message
 */
static const char *read_file(EFI_HANDLE image, const CHAR16 *path, uint8_t **data, uint64_t *size) {
    EFI_FILE_PROTOCOL *root, *file;
    const char        *error = open_boot_volume(image, &root);
    if (error) {
        return error;
    }

    if (EFI_ERROR(root->Open(root, &file, path, EFI_FILE_MODE_READ, 0))) {
        error = "file not found";
    } else {
        error = read_whole(file, data, size);
        file->Close(file);
    }
    root->Close(root);
    return error;
}

/**
 * The highest physical address the identity map must cover: the end of the
 * last memory map region, or of the framebuffer if that is higher.
 *
 * @param map  the UEFI memory map
 * @param fb   the framebuffer
 * @return     the first address that needs no mapping
 */
static uint64_t physical_limit(const memory_map_t *map, const framebuffer_t *fb) {
    uint64_t limit = fb->base + fb->size;
    for (uint64_t off = 0; off + map->desc_size <= map->size; off += map->desc_size) {
        const EFI_MEMORY_DESCRIPTOR *d   = (const EFI_MEMORY_DESCRIPTOR *)(map->buffer + off);
        uint64_t                     end = d->PhysicalStart + d->NumberOfPages * PAGE_SIZE;
        if (end > limit) {
            limit = end;
        }
    }
    return limit;
}

/**
 * Allocates the page that holds the boot information, which the kernel
 * keeps, and fills in its header.
 *
 * @return  the boot information, or NULL if memory ran out
 */
static boot_info_t *new_boot_info(void) {
    uint64_t address;
    if (EFI_ERROR(bs->AllocatePages(AllocateAnyPages, EfiLoaderData, 1, &address))) {
        return NULL;
    }

    boot_info_t *bi = (boot_info_t *)(uintptr_t)address;
    memset(bi, 0, PAGE_SIZE);
    bi->magic   = BOOT_INFO_MAGIC;
    bi->version = BOOT_INFO_VERSION;
    bi->size    = sizeof *bi;
    return bi;
}

/**
 * Loads the kernel image into fresh pages and records where it is.
 *
 * @param image         the loader's image handle
 * @param bi            the boot information; receives the kernel's addresses
 * @param kernel_image  receives what the kernel's image header says
 * @return              EFI_SUCCESS, or the status fail gave after reporting
 */
static EFI_STATUS load_kernel(EFI_HANDLE image, boot_info_t *bi, image_t *kernel_image) {
    uint8_t    *file;
    uint64_t    file_size;
    const char *error = read_file(image, KERNEL_PATH, &file, &file_size);
    if (error) {
        return fail("cannot load \\KERNAL", error);
    }

    /* It must be an image linked at the kernel's address. */
    if ((error = image_inspect(file, file_size, kernel_image)) != NULL) {
        return fail("bad kernel image", error);
    }
    if (kernel_image->image_base != KERNEL_VIRT_BASE) {
        return fail("bad kernel image", "not linked at KERNEL_VIRT_BASE");
    }

    /* Copy its sections into pages of their own; the file is done with. */
    uint64_t phys;
    if (EFI_ERROR(bs->AllocatePages(AllocateAnyPages, EfiLoaderData,
                                    kernel_image->image_size / PAGE_SIZE, &phys))) {
        return fail("out of memory for the kernel", NULL);
    }
    image_load(file, kernel_image, (uint8_t *)(uintptr_t)phys);
    bs->FreePool(file);

    bi->kernel_phys_base = phys;
    bi->kernel_virt_base = kernel_image->image_base;
    bi->kernel_size      = kernel_image->image_size;
    return EFI_SUCCESS;
}

/**
 * Copies a file in pool memory into pages of its own, which the kernel
 * keeps (LOADER_DATA), and frees the pool memory.
 *
 * @param data  the file's contents
 * @param size  its size in bytes
 * @param phys  receives the pages' physical address
 * @return      false if memory ran out
 */
static bool keep_in_pages(uint8_t *data, uint64_t size, uint64_t *phys) {
    uint64_t pages = (size + PAGE_SIZE - 1) / PAGE_SIZE;
    if (EFI_ERROR(bs->AllocatePages(AllocateAnyPages, EfiLoaderData, pages, phys))) {
        return false;
    }
    memcpy((void *)(uintptr_t)*phys, data, size);
    bs->FreePool(data);
    return true;
}

/**
 * Reads BASIC's "ROM" into fresh pages, which the kernel keeps: it maps
 * the image itself (and again whenever BASIC starts afresh). Without the
 * file the kernel keeps its own prompt, so it is not an error.
 *
 * @param image  the loader's image handle
 * @param bi     the boot information; receives where the file is
 * @return       EFI_SUCCESS, or the status fail gave after reporting
 */
static EFI_STATUS load_basic(EFI_HANDLE image, boot_info_t *bi) {
    uint8_t *file;
    uint64_t file_size;
    if (read_file(image, BASIC_PATH, &file, &file_size) != NULL) {
        return EFI_SUCCESS;
    }

    uint64_t phys;
    if (!keep_in_pages(file, file_size, &phys)) {
        return fail("out of memory for BASIC", NULL);
    }
    bi->basic_phys = phys;
    bi->basic_size = file_size;
    return EFI_SUCCESS;
}

/**
 * Whether a directory entry is an extension file: a file whose name ends in
 * .KXT, in any case, and is short enough to keep.
 *
 * @param info  the entry
 * @return      true if it is one
 */
static bool is_extension_file(const EFI_FILE_INFO *info) {
    size_t n = 0;
    while (info->FileName[n]) {
        n++;
    }
    if ((info->Attribute & EFI_FILE_DIRECTORY) || n < 5 || n >= BOOT_EXTENSION_NAME) {
        return false;
    }

    /* The last four characters, upper-cased, must be ".KXT". */
    const CHAR16 *end = info->FileName + n - 4;
    for (size_t i = 0; i < 4; i++) {
        CHAR16 c = end[i] >= u'a' && end[i] <= u'z' ? (CHAR16)(end[i] - 32) : end[i];
        if (c != (CHAR16) ".KXT"[i]) {
            return false;
        }
    }
    return true;
}

/**
 * Reads one extension file into pages of its own and records it.
 *
 * @param dir    the extensions folder
 * @param info   the file's directory entry
 * @param entry  receives where it is, its size and its name
 * @return       false if it could not be read
 */
static bool keep_extension(EFI_FILE_PROTOCOL *dir, const EFI_FILE_INFO *info,
                           boot_extension_t *entry) {
    EFI_FILE_PROTOCOL *file;
    uint8_t           *data;
    if (EFI_ERROR(dir->Open(dir, &file, info->FileName, EFI_FILE_MODE_READ, 0))) {
        return false;
    }
    const char *error = read_whole(file, &data, &entry->size);
    file->Close(file);
    if (error || !keep_in_pages(data, entry->size, &entry->phys)) {
        return false;
    }

    /* The name in ASCII; is_extension_file made sure it fits. */
    size_t i = 0;
    for (; info->FileName[i]; i++) {
        entry->name[i] = (char)info->FileName[i];
    }
    entry->name[i] = '\0';
    return true;
}

/**
 * Reads the KERNAL extensions (\EXTENSIONS\*.KXT) into pages the kernel keeps, and
 * lists them in the boot information. Without the folder there are none:
 * the kernel starts without extensions and says so. A file that cannot be
 * read is left out.
 *
 * @param image  the loader's image handle
 * @param bi     the boot information; receives the list
 * @return       EFI_SUCCESS, or the status fail gave after reporting
 */
static EFI_STATUS load_extensions(EFI_HANDLE image, boot_info_t *bi) {
    EFI_FILE_PROTOCOL *root, *dir;
    uint64_t           table;
    if (open_boot_volume(image, &root) != NULL) {
        return EFI_SUCCESS;
    }
    bool have_dir = !EFI_ERROR(root->Open(root, &dir, EXTENSION_DIR, EFI_FILE_MODE_READ, 0));
    root->Close(root);
    if (!have_dir) {
        return EFI_SUCCESS;
    }
    if (EFI_ERROR(bs->AllocatePages(AllocateAnyPages, EfiLoaderData, 1, &table))) {
        return fail("out of memory for the extensions", NULL);
    }

    /* Each Read of a directory gives the next entry; size 0 at the end. */
    boot_extension_t *list = (boot_extension_t *)(uintptr_t)table;
    uint64_t          info[INFO_SIZE / 8];
    uint64_t          size = sizeof info;
    while (bi->extension_count < BOOT_MAX_EXTENSIONS && !EFI_ERROR(dir->Read(dir, &size, info))
           && size > 0) {
        const EFI_FILE_INFO *entry = (const EFI_FILE_INFO *)info;
        if (is_extension_file(entry) && keep_extension(dir, entry, &list[bi->extension_count])) {
            bi->extension_count++;
        }
        size = sizeof info;
    }
    dir->Close(dir);
    bi->extensions = table;
    return EFI_SUCCESS;
}

/**
 * Fetches the current memory map into its buffer.
 *
 * @param map  the map; size, key and descriptor details are updated
 * @return     false if the firmware could not give it
 */
static bool fetch_memory_map(memory_map_t *map) {
    map->size = map->capacity;
    return !EFI_ERROR(bs->GetMemoryMap(&map->size, (EFI_MEMORY_DESCRIPTOR *)map->buffer, &map->key,
                                       &map->desc_size, &map->desc_version));
}

/**
 * Allocates a buffer for the memory map and fetches it. The buffer has
 * room to spare, because allocating it (and the page tables) adds
 * descriptors.
 *
 * @param map  filled in
 * @return     false if memory ran out or the map could not be read
 */
static bool read_memory_map(memory_map_t *map) {
    /* Asking with no buffer gives the size needed. */
    map->size = 0;
    bs->GetMemoryMap(&map->size, NULL, &map->key, &map->desc_size, &map->desc_version);
    map->capacity = map->size + MAP_SLACK * map->desc_size;
    if (EFI_ERROR(bs->AllocatePool(EfiLoaderData, map->capacity, (void **)&map->buffer))) {
        return false;
    }
    return fetch_memory_map(map);
}

/**
 * Leaves the firmware's boot services behind. ExitBootServices needs the
 * key of the *current* map: if it changed in between, fetch it again and
 * retry. After a failed attempt only GetMemoryMap may be called, so no
 * messages until the outcome is known.
 *
 * @param image  the loader's image handle
 * @param map    the memory map; ends up as the final one
 * @return       true once boot services are gone
 */
static bool exit_boot_services(EFI_HANDLE image, memory_map_t *map) {
    for (int attempt = 0; attempt < 8; attempt++) {
        if (!fetch_memory_map(map)) {
            return false;
        }
        if (!EFI_ERROR(bs->ExitBootServices(image, map->key))) {
            return true;
        }
    }
    return false;
}

/**
 * Gathers everything the kernel needs while the firmware can still help:
 * the framebuffer, ACPI, the kernel image, BASIC, the KERNAL extensions, the
 * memory map and page tables.
 *
 * @param image         the loader's image handle
 * @param bi            the boot information, filled in
 * @param kernel_image  receives what the kernel's image header says
 * @param map           receives the memory map
 * @return              EFI_SUCCESS, or the status fail gave after reporting
 */
static EFI_STATUS prepare(EFI_HANDLE image, boot_info_t *bi, image_t *kernel_image,
                          memory_map_t *map) {
    if (!find_framebuffer(&bi->framebuffer)) {
        return fail("no usable graphics framebuffer (GOP)", NULL);
    }
    find_acpi(bi);

    EFI_STATUS status = load_kernel(image, bi, kernel_image);
    if (status == EFI_SUCCESS) {
        status = load_basic(image, bi);
    }
    if (status == EFI_SUCCESS) {
        status = load_extensions(image, bi);
    }
    if (status != EFI_SUCCESS) {
        return status;
    }

    /* The page tables cover all memory the map lists, and the framebuffer. */
    if (!read_memory_map(map)) {
        return fail("cannot read the memory map", NULL);
    }
    bi->page_tables =
        paging_build(bs, physical_limit(map, &bi->framebuffer), PHYS_WINDOW_BASE,
                     kernel_image->image_base, bi->kernel_phys_base, kernel_image->image_size);
    if (!bi->page_tables) {
        return fail("out of memory for page tables", NULL);
    }
    return EFI_SUCCESS;
}

/**
 * The loader: finds the framebuffer and ACPI, loads the kernel, builds page
 * tables, leaves the firmware behind and jumps to the kernel. Called from
 * efi_main in boot.asm.
 *
 * @param image         the loader's image handle
 * @param system_table  the UEFI system table
 * @return              an error status if something fails; on success it
 *                      never returns
 */
ASM_CALL EFI_STATUS loader_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *system_table) {
    image_t      kernel_image;
    memory_map_t map;

    /* Without this the firmware resets the machine after 5 minutes. */
    st = system_table;
    bs = st->BootServices;
    bs->SetWatchdogTimer(0, 0, 0, NULL);

    boot_info_t *bi = new_boot_info();
    if (!bi) {
        return fail("out of memory", NULL);
    }
    EFI_STATUS status = prepare(image, bi, &kernel_image, &map);
    if (status != EFI_SUCCESS) {
        return status;
    }

    /* From here on there are no firmware services. */
    if (!exit_boot_services(image, &map)) {
        return fail("ExitBootServices failed", NULL);
    }
    bi->memory_map              = (uint64_t)(uintptr_t)map.buffer;
    bi->memory_map_size         = map.size;
    bi->memory_map_desc_size    = map.desc_size;
    bi->memory_map_desc_version = map.desc_version;

    /* Switch to the new page tables and jump to the kernel, passing the
     * boot information's physical address (see shared/boot_info.h). */
    __asm__ volatile("cli");
    paging_activate(bi->page_tables);
    kernel_entry_t entry =
        (kernel_entry_t)(uintptr_t)(kernel_image.image_base + kernel_image.entry_rva);
    entry((uint64_t)(uintptr_t)bi);
}
