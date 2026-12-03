#include "arch/x86_64/interrupts.h"
#include "arch/x86_64/cpu.h"
#include "arch/x86_64/pic.h"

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

#define KERNEL_CS          0x08
#define GATE_INTERRUPT     0x8E     /* present, ring 0, 64-bit interrupt gate */
#define STUB_COUNT         48

extern const uint64_t isr_stub_table[STUB_COUNT];   /* cpu.asm */

static idt_entry_t         idt[256] __attribute__((aligned(16)));
static irq_handler_t       irq_handlers[16];
static exception_handler_t exception_handler;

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

void irq_install(int irq, irq_handler_t handler) {
    irq_handlers[irq] = handler;
    pic_unmask(irq);
}

void exception_set_handler(exception_handler_t handler) {
    exception_handler = handler;
}

/* Called from isr_common in cpu.asm with interrupts disabled. */
void interrupt_dispatch(const interrupt_frame_t *frame) {
    if (frame->vector < IRQ_BASE_VECTOR) {
        if (exception_handler) {
            exception_handler(frame);
        }
        for (;;) {          /* no handler, or it returned: stop here */
            cpu_halt();     /* interrupts are disabled, so this never wakes */
        }
    }

    int irq = (int)(frame->vector - IRQ_BASE_VECTOR);
    if (pic_is_spurious(irq)) {
        return;
    }
    if (irq_handlers[irq]) {
        irq_handlers[irq]();
    }
    pic_eoi(irq);
}
