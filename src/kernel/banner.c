#include "kernel/banner.h"
#include "kernel/console.h"
#include "kernel/kernel.h"
#include "kernel/memmap.h"
#include "arch/x86_64/cpuinfo.h"
#include "arch/x86_64/paging.h"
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
 * Prints a number with thousands separators: 16777216 becomes 16,777,216.
 *
 * @param value  the number
 */
static void put_grouped(uint64_t value) {
    char digits[32];
    int  n = 0;
    do {
        if (n % 4 == 3) {
            digits[n++] = ',';
        }
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (n > 0) {
        console_putc(digits[--n]);
    }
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
 * Prints the start-up banner: version, RAM and BASIC bytes, processor, screen
 * and keyboard, followed by the first READY.
 *
 * @param have_keyboard  whether a PS/2 keyboard controller was found
 */
void banner_print(bool have_keyboard) {
    const video_info_t *vi = video_info();
    char cpu[CPU_NAME_MAX + 1];

    console_puts("\n    **** C64OS V" C64OS_VERSION " ****\n\n ");
    put_size(installed_ram());
    console_puts(" RAM SYSTEM  ");
    put_grouped(MEMMAP_BASIC_SIZE);
    console_puts(" BASIC BYTES FREE\n");

    cpu_name(cpu);
    console_puts(" CPU      ");
    put_upper(cpu);

    console_puts("\n SCREEN   ");
    console_put_uint(vi->width);
    console_puts("X");
    console_put_uint(vi->height);
    console_puts("  ");
    console_put_uint(vi->cols);
    console_puts("X");
    console_put_uint(vi->rows);
    console_puts(" CHARACTERS\n KEYBOARD ");
    console_puts(have_keyboard ? "PS/2" : "NONE FOUND");
    console_puts("\n\nREADY.\n");
}
