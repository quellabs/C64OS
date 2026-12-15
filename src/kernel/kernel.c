#include "kernel/kernel.h"
#include "kernel/banner.h"
#include "kernel/console.h"
#include "kernel/files.h"
#include "kernel/panic.h"
#include "kernel/pages.h"
#include "kernel/programs.h"
#include "kernel/memmap.h"
#include "kernel/screens.h"
#include "kernel/selftest.h"
#include "kernel/task.h"
#include "arch/x86_64/cpu.h"
#include "arch/x86_64/interrupts.h"
#include "arch/x86_64/paging.h"
#include "arch/x86_64/pic.h"
#include "kernel/extensions.h"
#include "drivers/kxt.h"
#include "drivers/ps2kbd.h"
#include "drivers/timer.h"
#include "drivers/video/video.h"
#include "fs/volumes.h"

const boot_info_t *boot_info;

/**
 * Stops the CPU for good, for errors that happen before there is a screen to
 * report them on.
 */
__attribute__((noreturn)) static void halt(void) {
    for (;;) {
        cpu_cli();
        cpu_halt();
    }
}

/**
 * Handles CPU exceptions: one in a program (ring 3) ends just that program;
 * one in the kernel is fatal and shows the panic screen.
 *
 * @param frame  the registers when the exception happened
 */
static void exception_handler(const interrupt_frame_t *frame) {
    if ((frame->cs & 3) == 3) {
        programs_fault(frame);
    }
    panic_exception(frame);
}

/**
 * Stops this task for good: interrupts stay on, so the 60 Hz refresh still
 * draws what was printed last, and other tasks go on. The cursor goes, as
 * nothing more can be typed.
 */
__attribute__((noreturn)) static void stop(void) {
    console_hide_cursor();
    for (;;) {
        tasks_wait();
    }
}

/**
 * Sets up the kernel's own CPU tables, interrupts, the timer and the
 * keyboard, so any crash from here on shows the panic screen.
 *
 * @return  whether a PS/2 keyboard was found
 */
static bool init_cpu(void) {
    gdt_init();
    idt_init();
    exception_set_handler(exception_handler);
    pic_init();
    timer_init();
    bool have_keyboard = ps2kbd_init();
    cpu_sti();
    return have_keyboard;
}

/**
 * Sets up memory management, programs, the first task's memory, and the
 * devices with
 * their extensions. Memory management comes after init_cpu: the firmware's
 * tables were in boot-services memory, which the page allocator hands out,
 * and identity-mapped, which memmap_init removes. The extensions need memory
 * (queues, buffers) and the timer; the device numbers need the drives.
 *
 * @param info  the boot info
 */
static void init_memory_and_drives(const boot_info_t *info) {
    pages_init(info);
    memmap_init(info);
    video_map_framebuffer();
    programs_init();
    tasks_map();
    selftest_memory();

    kxt_load_files(info);
    kxt_start(&kxt_api);
    volumes_init();
    files_init();
}

/**
 * Prints why BASIC crashed, C64 style, with where it happened:
 * "?ILLEGAL ADDRESS ERROR AT 02001020". There is no program left to say
 * it, so the KERNAL does (docs/kernel-boundary.md).
 *
 * @param crash  what happened
 */
static void put_crash(const program_crash_t *crash) {
    /* The CPU exception, by its vector number. */
    switch (crash->vector) {
    case 0:
        console_puts("?DIVISION BY ZERO");
        break;
    case 6:
        console_puts("?ILLEGAL INSTRUCTION");
        break;
    case 13:
        console_puts("?PROTECTION"); /* a privileged instruction, mostly */
        break;
    case 12:
    case 14:
        console_puts("?ILLEGAL ADDRESS");
        break;
    default:
        console_puts("?PROGRAM CRASHED (EXCEPTION ");
        console_put_uint(crash->vector);
        console_puts(")");
        break;
    }

    /* Where, and for a page fault, which address it touched. */
    console_puts(" ERROR AT ");
    console_put_hex(crash->rip, crash->rip >> 32 ? 16 : 8);
    if (crash->vector == 14) {
        console_puts(" (ADDRESS ");
        console_put_hex(crash->address, crash->address >> 32 ? 16 : 8);
        console_puts(")");
    }
    console_puts("\n");
}

/**
 * Runs BASIC, the READY. prompt: afresh after it crashes (saying how) or
 * ends. The KERNAL has no prompt of its own, so without BASIC it says so
 * and stops.
 *
 * @param info  the boot info, with BASIC's file
 */
__attribute__((noreturn)) static void run_basic(const boot_info_t *info) {
    if (info->basic_size == 0) {
        console_puts("?BASIC NOT FOUND ERROR\n");
        stop();
    }

    const uint8_t *file = phys_to_virt(info->basic_phys);
    for (;;) {
        program_result_t result = programs_run_basic(file, info->basic_size);
        if (result == PROGRAM_CRASHED) {
            put_crash(programs_crash());
        } else if (result != PROGRAM_EXITED) {
            console_puts("?BASIC CANNOT START ERROR\n");
            stop();
        }
    }
}

/**
 * Gives the running task's screen its colours, clear.
 */
static void start_screen(void) {
    video_set_border(COLOR_LIGHT_BLUE);
    console_init(COLOR_LIGHT_BLUE, COLOR_BLUE);
    console_clear();
}

/* Whether init_cpu found a PS/2 keyboard controller, for every screen's banner. */
static bool have_ps2_keyboard;

/**
 * What each screen but the first runs: the banner, then BASIC, as on the first.
 */
static void screen_main(void) {
    start_screen();
    banner_print(have_ps2_keyboard);
    run_basic(boot_info);
}

/**
 * The kernel: checks the boot info, sets up the screen, CPU tables,
 * interrupts, devices and memory, shows the banner and runs BASIC.
 * Called by kernel_entry (arch/x86_64/entry.asm) on the kernel stack.
 *
 * @param boot_info_phys  physical address of the boot info from the loader
 */
ASM_CALL void kernel_main(uint64_t boot_info_phys) {
    const boot_info_t *info = phys_to_virt(boot_info_phys);

    /* Without valid boot info or a screen there is nowhere to report errors. */
    if (!boot_info_phys || info->magic != BOOT_INFO_MAGIC || info->version != BOOT_INFO_VERSION) {
        halt();
    }
    boot_info = info;
    tasks_init();
    if (!video_init(&info->framebuffer)) {
        halt();
    }
    timer_add_tick_hook(video_refresh); /* the screen follows screen memory from now on */

    have_ps2_keyboard = init_cpu();
    start_screen();
    init_memory_and_drives(info);
    banner_print(have_ps2_keyboard);
    screens_init(screen_main);
    run_basic(info);
}
