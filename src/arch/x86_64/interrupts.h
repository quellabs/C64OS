/*
 * Interrupts: IDT, exception handling and IRQ dispatch.
 * Vectors 0-31 are CPU exceptions (passed to the handler the kernel registers,
 * which shows the panic screen), vectors 32-47 are the 16 legacy IRQs from the
 * 8259 PICs.
 */
#ifndef C64OS_INTERRUPTS_H
#define C64OS_INTERRUPTS_H

#include <stdint.h>

#define IRQ_BASE_VECTOR 32

/* Register state saved by isr_common in cpu.asm (lowest address first). */
typedef struct {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t vector, error_code;
    uint64_t rip, cs, rflags, rsp, ss;      /* pushed by the CPU */
} interrupt_frame_t;

typedef void (*irq_handler_t)(void);
typedef void (*exception_handler_t)(const interrupt_frame_t *frame);

void idt_init(void);
void irq_install(int irq, irq_handler_t handler);

/* Exceptions are fatal for now: the handler must not return. Without a
 * handler, an exception halts the CPU. */
void exception_set_handler(exception_handler_t handler);

#endif
