#include "kernel/kernel.h"
#include "kernel/console.h"
#include "kernel/panic.h"
#include "kernel/pages.h"
#include "kernel/memmap.h"
#include "kernel/selftest.h"
#include "arch/x86_64/cpu.h"
#include "arch/x86_64/interrupts.h"
#include "arch/x86_64/paging.h"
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

static void print_banner(bool have_keyboard) {
    const video_info_t *vi = video_info();

    console_puts("\n    **** C64OS V" C64OS_VERSION " ****\n\n ");
    console_put_uint(pages_free() * PAGE_SIZE / (1024 * 1024));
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

void kernel_main(uint64_t boot_info_phys) {
    const boot_info_t *info = phys_to_virt(boot_info_phys);

    /* Without valid boot info or a screen there is nowhere to report errors. */
    if (!boot_info_phys || info->magic != BOOT_INFO_MAGIC || info->version != BOOT_INFO_VERSION) {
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

    /* Memory management. After gdt_init and idt_init: the firmware's tables
     * were in boot-services memory, which the page allocator hands out, and
     * identity-mapped, which memmap_init removes. */
    pages_init(info);
    memmap_init(info);
    selftest_memory();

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
