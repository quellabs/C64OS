#include "kernel/banner.h"
#include "kernel/console.h"
#include "kernel/kernel.h"
#include "kernel/memmap.h"
#include "arch/x86_64/cpuinfo.h"
#include "arch/x86_64/paging.h"
#include "drivers/keyboard.h"
#include "drivers/video/video.h"

#define MIB (1024ULL * 1024)
#define GIB (1024 * MIB)

/**
 * Estimates the installed RAM from the memory map: every region that is RAM,
 * whoever uses it. The firmware keeps some RAM out of the map (and the
 * graphics chip may take some), so the sum is rounded up: to whole GiB from
 * 1 GiB, else to 64 MiB.
 *
 * @return  installed RAM in bytes
 */
static uint64_t installed_ram(void) {
    /* Everything that is RAM counts, whoever uses it. */
    uint64_t bytes = 0;
    for (uint64_t off = 0; off + boot_info->memory_map_desc_size <= boot_info->memory_map_size;
         off += boot_info->memory_map_desc_size) {
        const boot_memory_descriptor_t *d = phys_to_virt(boot_info->memory_map + off);
        switch (d->type) {
        case BOOT_MEM_LOADER_CODE:
        case BOOT_MEM_LOADER_DATA:
        case BOOT_MEM_BOOT_SERVICES_CODE:
        case BOOT_MEM_BOOT_SERVICES_DATA:
        case BOOT_MEM_RUNTIME_CODE:
        case BOOT_MEM_RUNTIME_DATA:
        case BOOT_MEM_CONVENTIONAL:
        case BOOT_MEM_ACPI_RECLAIM:
        case BOOT_MEM_ACPI_NVS:
        case BOOT_MEM_PERSISTENT:
            bytes += d->page_count * 4096;
            break;
        default:
            break;
        }
    }

    uint64_t unit = bytes >= GIB ? GIB : 64 * MIB;
    return (bytes + unit - 1) / unit * unit;
}

/**
 * Prints a string in upper case.
 *
 * @param s  NUL-terminated string
 */
static void put_upper(const char *s) {
    for (; *s; s++) {
        console_putc(*s >= 'a' && *s <= 'z' ? (char)(*s - 'a' + 'A') : *s);
    }
}

/**
 * Prints a size in whole GB, or in MB below 1 GiB.
 *
 * @param bytes  the size in bytes
 */
static void put_size(uint64_t bytes) {
    if (bytes >= GIB) {
        console_put_uint(bytes / GIB);
        console_puts(" GB");
    } else {
        console_put_uint(bytes / MIB);
        console_puts(" MB");
    }
}

/**
 * Prints the banner's screen line: "SCREEN   1280X800  78X48 CHARACTERS".
 */
static void put_screen(void) {
    const video_info_t *vi = video_info();
    console_puts(" SCREEN   ");
    console_put_uint(vi->width);
    console_puts("X");
    console_put_uint(vi->height);
    console_puts("  ");
    console_put_uint(vi->cols);
    console_puts("X");
    console_put_uint(vi->rows);
    console_puts(" CHARACTERS\n");
}

/**
 * Prints the banner's keyboard line: "KEYBOARD PS/2 + 1 USB", or whichever
 * of the two there is.
 *
 * @param have_ps2  whether a PS/2 keyboard controller was found
 */
static void put_keyboards(bool have_ps2) {
    size_t usb = keyboard_count();

    console_puts(" KEYBOARD ");
    if (have_ps2) {
        console_puts(usb ? "PS/2 + " : "PS/2");
    }
    if (usb) {
        console_put_uint(usb);
        console_puts(" USB");
    }
    if (!have_ps2 && !usb) {
        console_puts("NONE FOUND");
    }
}

/**
 * Prints the start-up banner: version, RAM and BASIC bytes, processor, screen
 * and keyboard. BASIC prints the first READY. Every screen starts with it.
 *
 * @param have_keyboard  whether a PS/2 keyboard controller was found
 */
void banner_print(bool have_keyboard) {
    static uint64_t ram;
    char            cpu[CPU_NAME_MAX + 1];

    /* The RAM is measured at the first banner: the memory map it comes from
     * is in memory the page allocator may hand out afterwards. */
    if (!ram) {
        ram = installed_ram();
    }

    /* The C64's opening lines, with this machine's numbers. */
    console_puts("\n    **** SIXTYFOUR OS V" SIXTYFOUR_VERSION " ****\n\n ");
    put_size(ram);
    console_puts(" RAM SYSTEM  ");
    console_put_grouped(MEMMAP_BASIC_SIZE, 0);
    console_puts(" BASIC BYTES FREE\n");

    /* Then what it is running on. */
    cpu_name(cpu);
    console_puts(" CPU      ");
    put_upper(cpu);
    console_puts("\n");
    put_screen();
    put_keyboards(have_keyboard);
    console_puts("\n\n");
}
