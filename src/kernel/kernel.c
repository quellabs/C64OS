#include "kernel/kernel.h"
#include "kernel/console.h"
#include "kernel/panic.h"
#include "arch/x86_64/cpu.h"
#include "arch/x86_64/interrupts.h"
#include "arch/x86_64/pic.h"
#include "drivers/ps2kbd.h"
#include "drivers/timer.h"
#include "drivers/video/video.h"

const boot_info_t *boot_info;

__attribute__((noreturn)) static void halt(void) {
    for (;;) {
        cpu_cli();
        cpu_halt();
    }
}

/* RAM the OS may use: free memory plus what the firmware's boot services
 * held. Loader data (kernel image, boot info, page tables) is not counted. */
static uint64_t free_memory(const boot_info_t *bi) {
    const uint8_t *map = (const uint8_t *)(uintptr_t)bi->memory_map;
    uint64_t pages = 0;

    for (uint64_t off = 0; off + bi->memory_map_desc_size <= bi->memory_map_size;
         off += bi->memory_map_desc_size) {
        const boot_memory_descriptor_t *d = (const boot_memory_descriptor_t *)(map + off);
        if (d->type == BOOT_MEM_CONVENTIONAL || d->type == BOOT_MEM_BOOT_SERVICES_CODE
            || d->type == BOOT_MEM_BOOT_SERVICES_DATA) {
            pages += d->page_count;
        }
    }
    return pages * 4096;
}

static void print_banner(bool have_keyboard) {
    const video_info_t *vi = video_info();

    console_puts("\n    **** C64OS V" C64OS_VERSION " ****\n\n ");
    console_put_uint(free_memory(boot_info) / (1024 * 1024));
    console_puts(" MB RAM FREE  ");
    console_put_uint(vi->width);
    console_puts("X");
    console_put_uint(vi->height);
    console_puts(" PIXELS  ");
    console_put_uint(vi->cols);
    console_puts("X");
    console_put_uint(vi->rows);
    console_puts(" CHARACTERS\n KERNEL AT ");
    console_put_hex(boot_info->kernel_virt_base, 16);
    if (boot_info->acpi_rsdp) {
        console_puts("  ACPI ");
        console_puts(boot_info->acpi_revision >= 2 ? "2.0+" : "1.0");
        console_puts(" RSDP AT ");
        console_put_hex(boot_info->acpi_rsdp, 8);
    } else {
        console_puts("  NO ACPI");
    }
    console_puts("\n\n");
    if (!have_keyboard) {
        console_puts("?NO PS/2 KEYBOARD CONTROLLER FOUND\n\n");
    }
    console_puts("READY.\n");
}

void kernel_main(const boot_info_t *info) {
    /* Without valid boot info or a screen there is nowhere to report errors. */
    if (!info || info->magic != BOOT_INFO_MAGIC || info->version != BOOT_INFO_VERSION) {
        halt();
    }
    boot_info = info;
    if (!video_init(&info->framebuffer)) {
        halt();
    }

    /* Own CPU tables next, so any crash from here on shows the panic screen. */
    gdt_init();
    idt_init();
    exception_set_handler(panic_exception);
    pic_init();
    timer_init();
    bool have_keyboard = ps2kbd_init();
    cpu_sti();

    video_set_border(COLOR_LIGHT_BLUE);
    console_init(COLOR_LIGHT_BLUE, COLOR_BLUE);
    console_clear();
    print_banner(have_keyboard);

    /* Placeholder for the command interpreter: edit lines on screen, echo them back. */
    char line[256];
    for (;;) {
        if (console_read_line(line, sizeof line) > 0) {
            console_puts("?SYNTAX ERROR: ");
            console_puts(line);
            console_puts("\nREADY.\n");
        }
    }
}
