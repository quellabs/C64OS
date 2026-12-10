#include "kernel/panic.h"
#include "kernel/console.h"
#include "drivers/kxt.h"
#include "arch/x86_64/cpu.h"
#include "drivers/sound/sound.h"
#include "drivers/video/video.h"

/* CPU exception names by vector, four to a line (Intel SDM vol. 3, 6.3.1). */
// clang-format off
static const char *const exception_names[32] = {
    "DIVIDE ERROR", "DEBUG", "NMI", "BREAKPOINT",
    "OVERFLOW", "BOUND RANGE EXCEEDED", "INVALID OPCODE", "DEVICE NOT AVAILABLE",
    "DOUBLE FAULT", "COPROCESSOR SEGMENT OVERRUN", "INVALID TSS", "SEGMENT NOT PRESENT",
    "STACK SEGMENT FAULT", "GENERAL PROTECTION FAULT", "PAGE FAULT", "RESERVED",
    "X87 FLOATING POINT", "ALIGNMENT CHECK", "MACHINE CHECK", "SIMD FLOATING POINT",
    "VIRTUALIZATION", "CONTROL PROTECTION", "RESERVED", "RESERVED",
    "RESERVED", "RESERVED", "RESERVED", "RESERVED",
    "HYPERVISOR INJECTION", "VMM COMMUNICATION", "SECURITY", "RESERVED",
};
// clang-format on

#define PAGE_FAULT 14

/**
 * Switches the screen to text mode and the panic colours and prints the
 * heading, whichever task was on the monitor. Disables interrupts first.
 */
static void begin(void) {
    cpu_cli();
    sound_off();
    video_show_running();
    video_set_mode(SCREEN_MODE_TEXT); /* the report is text, whatever was shown */
    video_set_border(COLOR_RED);
    console_set_color(COLOR_WHITE, COLOR_RED);
    console_clear();
    console_puts("\n *** KERNEL PANIC ***\n\n ");
}

/**
 * Prints the final line, hides the cursor, draws the screen and stops the
 * CPU for good.
 */
__attribute__((noreturn)) static void halt_forever(void) {
    console_puts("\n\n SYSTEM HALTED.");
    console_hide_cursor();
    video_refresh(); /* interrupts are off: no timer tick will draw it */
    for (;;) {
        cpu_cli();
        cpu_halt();
    }
}

/**
 * Prints a register's name and value as one column of the register table.
 *
 * @param name   register name, padded to 3 characters
 * @param value  register value
 */
static void reg(const char *name, uint64_t value) {
    console_puts(name);
    console_puts(" ");
    console_put_hex(value, 16);
    console_puts("   ");
}

/**
 * Stops the system with a red panic screen showing a message.
 *
 * @param message  what went wrong
 */
void panic(const char *message) {
    begin();
    console_puts(message);
    halt_forever();
}

/**
 * Prints one row of the register table: three registers.
 *
 * @param names   the three names, each padded to 3 characters
 * @param values  their values
 */
static void reg_row(const char *const names[3], const uint64_t values[3]) {
    console_puts("\n ");
    for (int i = 0; i < 3; i++) {
        reg(names[i], values[i]);
    }
}

/**
 * Prints the general-purpose registers, three to a row.
 *
 * @param f  the registers saved when the exception happened
 */
static void put_general_registers(const interrupt_frame_t *f) {
    static const char *const names[5][3] = {
        { "RAX", "RBX", "RCX" },
        { "RDX", "RSI", "RDI" },
        { "RBP", "R8 ", "R9 " },
        { "R10", "R11", "R12" },
        { "R13", "R14", "R15" },
    };
    const uint64_t values[5][3] = {
        { f->rax, f->rbx, f->rcx },
        { f->rdx, f->rsi, f->rdi },
        { f->rbp, f->r8,  f->r9  },
        { f->r10, f->r11, f->r12 },
        { f->r13, f->r14, f->r15 },
    };

    for (int row = 0; row < 5; row++) {
        reg_row(names[row], values[row]);
    }
}

/**
 * Names the extension a crash happened in, if its code is in an extension file:
 * "IN NVME 1.0", on a line of its own.
 *
 * @param rip  where it happened
 */
static void put_extension(uint64_t rip) {
    const kxt_extension_t *extension = kxt_extension_at(rip);
    if (!extension) {
        return;
    }
    console_puts("IN ");
    console_puts(extension->tag->name);
    console_puts(" ");
    console_put_uint(extension->tag->version);
    console_puts(".");
    console_put_uint(extension->tag->revision);
    console_puts(" AT +");
    console_put_hex(rip - extension->base, 8);
    console_puts("\n\n ");
}

/**
 * Handler for CPU exceptions: shows a red panic screen with the exception's
 * name, the extension it happened in if any, the faulting address for page
 * faults, and all registers, then stops.
 *
 * @param f  the registers saved when the exception happened
 */
void panic_exception(const interrupt_frame_t *f) {
    begin();
    console_puts("?");
    console_puts(exception_names[f->vector & 31]);
    console_puts(" ERROR  (EXCEPTION ");
    console_put_hex(f->vector, 2);
    console_puts(")\n\n ");
    put_extension(f->rip);

    /* Where it happened, and for a page fault, the address it touched. */
    reg("RIP", f->rip);
    reg("ERR", f->error_code);
    if (f->vector == PAGE_FAULT) {
        reg("CR2", cpu_read_cr2());
    }

    static const char *const names[3]  = { "RSP", "RFL", "CS " };
    const uint64_t           values[3] = { f->rsp, f->rflags, f->cs };
    reg_row(names, values);
    console_puts("\n");
    put_general_registers(f);
    halt_forever();
}
