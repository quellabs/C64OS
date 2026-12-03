/*
 * C64OS loader (BOOTX64.EFI): the only code that talks to the firmware.
 *
 *  1. Finds the GOP framebuffer and the ACPI RSDP.
 *  2. Loads \C64OS\KERNAL (a PE32+ image) from the volume it was started
 *     from, into fresh pages.
 *  3. Builds page tables: physical memory identity-mapped and again at
 *     PHYS_WINDOW_BASE, plus the kernel at its link address.
 *  4. Calls ExitBootServices, switches to the new page tables and jumps to
 *     the kernel with a boot_info_t (see shared/boot_info.h).
 */
#include "boot/efi.h"
#include "boot/paging.h"
#include "boot/pe.h"
#include "lib/lib.h"
#include "shared/boot_info.h"

#define KERNEL_PATH   u"\\C64OS\\KERNAL"
#define PAGE_SIZE     4096ULL
#define MAP_SLACK     32        /* extra descriptors: allocations grow the map */

typedef __attribute__((ms_abi, noreturn)) void (*kernel_entry_t)(uint64_t boot_info);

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
    print("C64OS loader: ");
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
    EFI_GUID gop_guid = EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;
    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = NULL;

    if (EFI_ERROR(bs->LocateProtocol(&gop_guid, NULL, (void **)&gop)) || !gop) {
        return false;
    }

    const EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *mi = gop->Mode->Info;
    if (mi->PixelFormat == PixelRedGreenBlueReserved8BitPerColor) {
        out->format = PIXEL_RGBX;
    } else if (mi->PixelFormat == PixelBlueGreenRedReserved8BitPerColor) {
        out->format = PIXEL_BGRX;
    } else {
        return false;   /* bit-mask and Blt-only modes are not supported (yet) */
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
 * Reads a whole file from the volume this loader was started from into pool
 * memory.
 *
 * @param image  the loader's image handle, which leads to the boot volume
 * @param path   the file's path on that volume
 * @param data   receives the file's contents (EfiLoaderData pool memory)
 * @param size   receives the file's size in bytes
 * @return       NULL on success, or an error message
 */
static const char *read_file(EFI_HANDLE image, const CHAR16 *path,
                             uint8_t **data, uint64_t *size) {
    EFI_GUID loaded_image_guid = EFI_LOADED_IMAGE_PROTOCOL_GUID;
    EFI_GUID fs_guid           = EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID;
    EFI_LOADED_IMAGE_PROTOCOL       *loaded_image;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs;
    EFI_FILE_PROTOCOL               *root, *file;

    if (EFI_ERROR(bs->HandleProtocol(image, &loaded_image_guid, (void **)&loaded_image))) {
        return "no loaded-image protocol";
    }
    if (EFI_ERROR(bs->HandleProtocol(loaded_image->DeviceHandle, &fs_guid, (void **)&fs))) {
        return "boot device has no file system";
    }
    if (EFI_ERROR(fs->OpenVolume(fs, &root))) {
        return "cannot open boot volume";
    }
    if (EFI_ERROR(root->Open(root, &file, path, EFI_FILE_MODE_READ, 0))) {
        root->Close(root);
        return "file not found";
    }

    /* Seeking to the end (position all-ones) gives the file size. */
    const char *error = NULL;
    if (EFI_ERROR(file->SetPosition(file, ~0ULL)) || EFI_ERROR(file->GetPosition(file, size))
        || EFI_ERROR(file->SetPosition(file, 0))) {
        error = "cannot determine file size";
    } else if (*size == 0) {
        error = "file is empty";
    } else if (EFI_ERROR(bs->AllocatePool(EfiLoaderData, *size, (void **)data))) {
        error = "out of memory";
    } else {
        uint64_t done = 0;
        while (done < *size && !error) {
            uint64_t chunk = *size - done;
            if (EFI_ERROR(file->Read(file, &chunk, *data + done)) || chunk == 0) {
                error = "read error";
            }
            done += chunk;
        }
    }
    file->Close(file);
    root->Close(root);
    return error;
}

/**
 * The highest physical address the identity map must cover: the end of the
 * last memory map region, or of the framebuffer if that is higher.
 *
 * @param map        the UEFI memory map
 * @param map_size   its size in bytes
 * @param desc_size  the size of one descriptor (the stride)
 * @param fb         the framebuffer
 * @return           the first address that needs no mapping
 */
static uint64_t physical_limit(const uint8_t *map, uint64_t map_size, uint64_t desc_size,
                               const framebuffer_t *fb) {
    uint64_t limit = fb->base + fb->size;
    for (uint64_t off = 0; off + desc_size <= map_size; off += desc_size) {
        const EFI_MEMORY_DESCRIPTOR *d = (const EFI_MEMORY_DESCRIPTOR *)(map + off);
        uint64_t end = d->PhysicalStart + d->NumberOfPages * PAGE_SIZE;
        if (end > limit) {
            limit = end;
        }
    }
    return limit;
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
EFI_STATUS loader_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *system_table) {
    st = system_table;
    bs = st->BootServices;
    bs->SetWatchdogTimer(0, 0, 0, NULL);    /* or the firmware resets us after 5 minutes */

    /* Boot information lives in its own page, which the kernel keeps. */
    uint64_t bi_addr;
    if (EFI_ERROR(bs->AllocatePages(AllocateAnyPages, EfiLoaderData, 1, &bi_addr))) {
        return fail("out of memory", NULL);
    }
    boot_info_t *bi = (boot_info_t *)(uintptr_t)bi_addr;
    memset(bi, 0, PAGE_SIZE);
    bi->magic   = BOOT_INFO_MAGIC;
    bi->version = BOOT_INFO_VERSION;
    bi->size    = sizeof *bi;

    if (!find_framebuffer(&bi->framebuffer)) {
        return fail("no usable graphics framebuffer (GOP)", NULL);
    }
    find_acpi(bi);

    /* Load the kernel image into fresh pages. */
    uint8_t   *file;
    uint64_t   file_size;
    pe_image_t pe;
    const char *error = read_file(image, KERNEL_PATH, &file, &file_size);
    if (error) {
        return fail("cannot load \\C64OS\\KERNAL", error);
    }
    if ((error = pe_inspect(file, file_size, &pe)) != NULL) {
        return fail("bad kernel image", error);
    }
    if (pe.image_base != KERNEL_VIRT_BASE) {
        return fail("bad kernel image", "not linked at KERNEL_VIRT_BASE");
    }

    uint64_t kernel_phys;
    if (EFI_ERROR(bs->AllocatePages(AllocateAnyPages, EfiLoaderData,
                                    pe.image_size / PAGE_SIZE, &kernel_phys))) {
        return fail("out of memory for the kernel", NULL);
    }
    pe_load(file, &pe, (uint8_t *)(uintptr_t)kernel_phys);
    bs->FreePool(file);

    bi->kernel_phys_base = kernel_phys;
    bi->kernel_virt_base = pe.image_base;
    bi->kernel_size      = pe.image_size;

    /* A buffer for the memory map, kept for the kernel. Sized with slack,
     * because allocating it (and the page tables) adds descriptors. */
    uint64_t map_size = 0, map_key, desc_size;
    uint32_t desc_version;
    bs->GetMemoryMap(&map_size, NULL, &map_key, &desc_size, &desc_version);
    uint64_t map_capacity = map_size + MAP_SLACK * desc_size;
    uint8_t *map;
    if (EFI_ERROR(bs->AllocatePool(EfiLoaderData, map_capacity, (void **)&map))) {
        return fail("out of memory for the memory map", NULL);
    }

    map_size = map_capacity;
    if (EFI_ERROR(bs->GetMemoryMap(&map_size, (EFI_MEMORY_DESCRIPTOR *)map, &map_key,
                                   &desc_size, &desc_version))) {
        return fail("cannot read the memory map", NULL);
    }

    bi->page_tables = paging_build(bs, physical_limit(map, map_size, desc_size, &bi->framebuffer),
                                   PHYS_WINDOW_BASE, pe.image_base, kernel_phys, pe.image_size);
    if (!bi->page_tables) {
        return fail("out of memory for page tables", NULL);
    }

    /* ExitBootServices needs the key of the *current* map. If it changed in
     * between, fetch it again and retry; after a failed attempt only
     * GetMemoryMap may be called, so no messages until we know the outcome. */
    bool exited = false;
    for (int attempt = 0; attempt < 8 && !exited; attempt++) {
        map_size = map_capacity;
        if (EFI_ERROR(bs->GetMemoryMap(&map_size, (EFI_MEMORY_DESCRIPTOR *)map, &map_key,
                                       &desc_size, &desc_version))) {
            break;
        }
        exited = !EFI_ERROR(bs->ExitBootServices(image, map_key));
    }
    if (!exited) {
        return fail("ExitBootServices failed", NULL);
    }

    /* No firmware services from here on. */
    bi->memory_map              = (uint64_t)(uintptr_t)map;
    bi->memory_map_size         = map_size;
    bi->memory_map_desc_size    = desc_size;
    bi->memory_map_desc_version = desc_version;

    __asm__ volatile("cli");
    paging_activate(bi->page_tables);
    kernel_entry_t entry = (kernel_entry_t)(uintptr_t)(pe.image_base + pe.entry_rva);
    entry((uint64_t)(uintptr_t)bi);   /* physical address: see shared/boot_info.h */
}
