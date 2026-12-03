#include "kernel/panic.h"
#include "kernel/console.h"
#include "arch/x86_64/cpu.h"
#include "drivers/video/video.h"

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

#define PAGE_FAULT 14

static void begin(void) {
    cpu_cli();
    video_set_border(COLOR_RED);
    console_set_color(COLOR_WHITE, COLOR_RED);
    console_clear();
    console_puts("\n *** KERNEL PANIC ***\n\n ");
}

__attribute__((noreturn)) static void halt_forever(void) {
    console_puts("\n\n SYSTEM HALTED.");
    console_hide_cursor();
    for (;;) {
        cpu_cli();
        cpu_halt();
    }
}

static void reg(const char *name, uint64_t value) {
    console_puts(name);
    console_puts(" ");
    console_put_hex(value, 16);
    console_puts("   ");
}

void panic(const char *message) {
    begin();
    console_puts(message);
    halt_forever();
}

void panic_exception(const interrupt_frame_t *f) {
    begin();
    console_puts("?");
    console_puts(exception_names[f->vector & 31]);
    console_puts(" ERROR  (EXCEPTION ");
    console_put_hex(f->vector, 2);
    console_puts(")\n\n ");

    reg("RIP", f->rip);  reg("ERR", f->error_code);
    if (f->vector == PAGE_FAULT) {
        reg("CR2", cpu_read_cr2());
    }
    console_puts("\n ");
    reg("RSP", f->rsp);  reg("RFL", f->rflags);  reg("CS ", f->cs);  console_puts("\n\n ");
    reg("RAX", f->rax);  reg("RBX", f->rbx);  reg("RCX", f->rcx);  console_puts("\n ");
    reg("RDX", f->rdx);  reg("RSI", f->rsi);  reg("RDI", f->rdi);  console_puts("\n ");
    reg("RBP", f->rbp);  reg("R8 ", f->r8);   reg("R9 ", f->r9);   console_puts("\n ");
    reg("R10", f->r10);  reg("R11", f->r11);  reg("R12", f->r12);  console_puts("\n ");
    reg("R13", f->r13);  reg("R14", f->r14);  reg("R15", f->r15);
    halt_forever();
}
