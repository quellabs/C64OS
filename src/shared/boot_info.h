/*
 * Boot protocol: what the loader (BOOTX64.EFI) hands to the kernel.
 * Shared by both; must not depend on any other header in the project.
 *
 * Calling convention: the loader calls the kernel's entry point
 *     void kernel_entry(uint64_t boot_info)
 * with the Microsoft x64 ABI (the physical address of the boot_info_t in
 * RCX), interrupts disabled, and the loader's page tables active:
 *   - all physical memory (and the framebuffer) mapped twice: identity-mapped,
 *     which the loader needs while it switches page tables, and at
 *     PHYS_WINDOW_BASE + physical address, which the kernel uses,
 *   - the kernel image mapped at its link address (KERNEL_VIRT_BASE).
 * The kernel removes the identity map, freeing the lower half of the address
 * space for the public memory map (docs/memory-map.md).
 * Every address below is physical unless its name says otherwise.
 */
#ifndef SIXTYFOUR_BOOT_INFO_H
#define SIXTYFOUR_BOOT_INFO_H

#include <stdint.h>

#define BOOT_INFO_MAGIC   0x4F464E4953363443ULL /* "C64SINFO" */
#define BOOT_INFO_VERSION 4

/* Where the kernel is linked and mapped (top 2 GiB of the address space). */
#define KERNEL_VIRT_BASE 0xFFFFFFFF80000000ULL

/* Where all physical memory is mapped for the kernel (start of the upper
 * half; must be 512 GiB aligned). */
#define PHYS_WINDOW_BASE 0xFFFF800000000000ULL

/* ---- Memory map ------------------------------------------------------------
 * The UEFI memory map, passed through unchanged. Walk it with desc_size as
 * the stride, never sizeof(boot_memory_descriptor_t). Type values are the
 * UEFI ones. */

enum {
    BOOT_MEM_RESERVED           = 0,
    BOOT_MEM_LOADER_CODE        = 1, /* the loader itself */
    BOOT_MEM_LOADER_DATA        = 2, /* kernel image, boot info, page tables, ... */
    BOOT_MEM_BOOT_SERVICES_CODE = 3, /* free after ExitBootServices */
    BOOT_MEM_BOOT_SERVICES_DATA = 4, /* free after ExitBootServices */
    BOOT_MEM_RUNTIME_CODE       = 5,
    BOOT_MEM_RUNTIME_DATA       = 6,
    BOOT_MEM_CONVENTIONAL       = 7, /* free */
    BOOT_MEM_UNUSABLE           = 8,
    BOOT_MEM_ACPI_RECLAIM       = 9,
    BOOT_MEM_ACPI_NVS           = 10,
    BOOT_MEM_MMIO               = 11,
    BOOT_MEM_MMIO_PORT_SPACE    = 12,
    BOOT_MEM_PAL_CODE           = 13,
    BOOT_MEM_PERSISTENT         = 14,
};

typedef struct {
    uint32_t type;
    uint32_t pad;
    uint64_t physical_start;
    uint64_t virtual_start;
    uint64_t page_count; /* 4 KiB pages */
    uint64_t attributes;
} boot_memory_descriptor_t;

/* ---- Framebuffer ---------------------------------------------------------- */

/* Byte order of a 32-bit pixel in memory. */
typedef enum {
    PIXEL_RGBX, /* byte 0 = red */
    PIXEL_BGRX, /* byte 0 = blue */
} pixel_format_t;

typedef struct {
    uint64_t       base;          /* physical address */
    uint64_t       size;          /* bytes */
    uint32_t       width, height; /* visible pixels */
    uint32_t       pitch;         /* pixels per scan line (>= width) */
    pixel_format_t format;
} framebuffer_t;

/* ---- KERNAL extensions --------------------------------------------------------- */

#define BOOT_MAX_EXTENSIONS 32 /* files read from \EXTENSIONS */
#define BOOT_EXTENSION_NAME 16 /* longest file name kept, such as "USBHUB.KXT" */

/* A extension file (\EXTENSIONS\*.KXT) as read from the disk, in LOADER_DATA
 * pages of its own, for the kernel to load. */
typedef struct {
    uint64_t phys;                      /* where the file's bytes are */
    uint64_t size;                      /* bytes */
    char     name[BOOT_EXTENSION_NAME]; /* NUL-terminated */
} boot_extension_t;

/* ---- Boot information ------------------------------------------------------ */

typedef struct {
    uint64_t magic;   /* BOOT_INFO_MAGIC */
    uint32_t version; /* BOOT_INFO_VERSION */
    uint32_t size;    /* sizeof(boot_info_t) */

    uint64_t memory_map;      /* address of the first descriptor */
    uint64_t memory_map_size; /* bytes */
    uint64_t memory_map_desc_size;
    uint32_t memory_map_desc_version;
    uint32_t reserved0;

    framebuffer_t framebuffer;

    uint64_t acpi_rsdp;     /* 0 if the firmware has no ACPI table */
    uint32_t acpi_revision; /* 1 = ACPI 1.0 RSDP, 2 = ACPI 2.0+ XSDP */
    uint32_t reserved1;

    uint64_t kernel_phys_base; /* where the kernel image is in RAM */
    uint64_t kernel_virt_base; /* where it is mapped (KERNEL_VIRT_BASE) */
    uint64_t kernel_size;      /* bytes, page-aligned */

    uint64_t page_tables; /* PML4 the loader built; page-table pages are LOADER_DATA */

    uint64_t basic_phys; /* \BASIC as read from the disk (LOADER_DATA pages) */
    uint64_t basic_size; /* its size in bytes; 0 if there is none */

    uint64_t extensions;      /* a page of boot_extension_t (LOADER_DATA); 0 if there are none */
    uint64_t extension_count; /* how many */
} boot_info_t;

#endif
