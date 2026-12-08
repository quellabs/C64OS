#include "arch/x86_64/interrupts.h"
#include "arch/x86_64/cpu.h"
#include "arch/x86_64/pic.h"
#include "shared/abi.h"

typedef struct __attribute__((packed)) {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t  ist;
    uint8_t  type_attr;
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t reserved;
} idt_entry_t;

typedef struct __attribute__((packed)) {
    uint16_t limit;
    uint64_t base;
} idt_pointer_t;

#define KERNEL_CS      0x08
#define GATE_INTERRUPT 0x8E /* present, ring 0, 64-bit interrupt gate */
#define STUB_COUNT     48

extern const uint64_t isr_stub_table[STUB_COUNT]; /* cpu.asm */

static idt_entry_t         idt[256] __attribute__((aligned(16)));
static irq_handler_t       irq_handlers[16];
static exception_handler_t exception_handler;
static irq_handler_t       user_hook; /* after IRQs from ring 3 (irq_set_user_hook) */

/**
 * Fills the IDT with the 48 interrupt stubs from cpu.asm (CPU exceptions 0-31
 * and IRQ vectors 32-47) and loads it.
 */
void idt_init(void) {
    for (int v = 0; v < STUB_COUNT; v++) {
        uint64_t addr = isr_stub_table[v];

        idt[v] = (idt_entry_t){
            .offset_low  = (uint16_t)addr,
            .selector    = KERNEL_CS,
            .ist         = 0,
            .type_attr   = GATE_INTERRUPT,
            .offset_mid  = (uint16_t)(addr >> 16),
            .offset_high = (uint32_t)(addr >> 32),
        };
    }

    idt_pointer_t idtr = { sizeof idt - 1, (uint64_t)(uintptr_t)idt };
    __asm__ volatile("lidt %0" : : "m"(idtr));
}

/**
 * Registers the handler for a legacy IRQ and unmasks that IRQ on the PIC.
 *
 * @param irq      IRQ number, 0-15
 * @param handler  called on every interrupt of that IRQ, with interrupts
 *                 disabled; the PIC is acknowledged afterwards
 */
void irq_install(int irq, irq_handler_t handler) {
    irq_handlers[irq] = handler;
    pic_unmask(irq);
}

/**
 * Sets a function called after an IRQ that came while ring 3 code ran,
 * before going back to it. It may not return (it can end the program).
 *
 * @param hook  the function, or NULL
 */
void irq_set_user_hook(irq_handler_t hook) {
    user_hook = hook;
}

/**
 * Sets the function that handles CPU exceptions (vectors 0-31). The handler
 * must not return: it ends the program that caused the exception, or stops
 * the system. Without a handler, an exception halts the CPU.
 *
 * @param handler  receives the saved registers of the faulting code
 */
void exception_set_handler(exception_handler_t handler) {
    exception_handler = handler;
}

/**
 * Handles every interrupt; called from isr_common in cpu.asm with interrupts
 * disabled. Exceptions go to the exception handler (and stop the CPU if it
 * returns); IRQs go to their handler, after which the PIC is acknowledged.
 * Spurious IRQs are ignored.
 *
 * @param frame  the registers saved on entry, including the vector number
 */
ASM_CALL void interrupt_dispatch(const interrupt_frame_t *frame) {
    /* An exception. With no handler, or if it returned, stop here:
     * interrupts are disabled, so the halt never wakes. */
    if (frame->vector < IRQ_BASE_VECTOR) {
        if (exception_handler) {
            exception_handler(frame);
        }
        for (;;) {
            cpu_halt();
        }
    }

    /* An IRQ: acknowledge it, then run its handler. Acknowledging first lets
     * a handler turn interrupts back on for long work (the timer's tick
     * hooks) without holding back every other IRQ. The handler still starts
     * with interrupts off; an IRQ that comes in meanwhile waits until they
     * are on again (the PIC's IRQs are edge-triggered, so none is lost). */
    int irq = (int)(frame->vector - IRQ_BASE_VECTOR);
    if (pic_is_spurious(irq)) {
        return;
    }
    pic_eoi(irq);
    if (irq_handlers[irq]) {
        irq_handlers[irq]();
    }

    /* Back to ring 3 (the CS selector's low bits): the hook may end the
     * program instead. */
    if ((frame->cs & 3) == 3 && user_hook) {
        user_hook();
    }
}
