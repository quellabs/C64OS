#include "arch/x86_64/pic.h"
#include "arch/x86_64/cpu.h"
#include "arch/x86_64/interrupts.h"
#include <stddef.h>

#define PIC1_CMD  0x20
#define PIC1_DATA 0x21
#define PIC2_CMD  0xA0
#define PIC2_DATA 0xA1

#define ICW1_INIT 0x11 /* initialise, cascade mode, ICW4 follows */
#define ICW4_8086 0x01
#define OCW3_ISR  0x0B /* next read of the command port returns the in-service register */
#define CMD_EOI   0x20

/**
 * Initialises both 8259 PICs: remaps IRQ 0-15 to vectors 32-47 and masks
 * every IRQ except the cascade line. Drivers unmask their own IRQ.
 */
void pic_init(void) {
    /* The initialisation sequence: ICW1 on the command ports, then ICW2-4
     * on the data ports, each followed by a short delay for old chips. */
    static const struct {
        uint16_t port;
        uint8_t  value;
    } sequence[] = {
        { PIC1_CMD,  ICW1_INIT           },
        { PIC2_CMD,  ICW1_INIT           },
        { PIC1_DATA, IRQ_BASE_VECTOR     }, /* master: IRQ 0-7  -> 32-39 */
        { PIC2_DATA, IRQ_BASE_VECTOR + 8 }, /* slave:  IRQ 8-15 -> 40-47 */
        { PIC1_DATA, 0x04                }, /* slave is attached to master IRQ 2 */
        { PIC2_DATA, 0x02                }, /* slave's cascade identity */
        { PIC1_DATA, ICW4_8086           },
        { PIC2_DATA, ICW4_8086           },
    };

    for (size_t i = 0; i < sizeof sequence / sizeof sequence[0]; i++) {
        outb(sequence[i].port, sequence[i].value);
        io_wait();
    }

    /* Mask everything except the cascade line; drivers unmask their own IRQ. */
    outb(PIC1_DATA, 0xFF & ~(1 << 2));
    outb(PIC2_DATA, 0xFF);
}

/**
 * Lets an IRQ through to the CPU.
 *
 * @param irq  IRQ number, 0-15
 */
void pic_unmask(int irq) {
    uint16_t port = irq < 8 ? PIC1_DATA : PIC2_DATA;
    outb(port, inb(port) & ~(1 << (irq & 7)));
}

/**
 * Blocks an IRQ.
 *
 * @param irq  IRQ number, 0-15
 */
void pic_mask(int irq) {
    uint16_t port = irq < 8 ? PIC1_DATA : PIC2_DATA;
    outb(port, inb(port) | (1 << (irq & 7)));
}

/**
 * Acknowledges an IRQ (end of interrupt), so the PIC can deliver the next one.
 *
 * @param irq  IRQ number, 0-15; IRQs 8-15 are acknowledged on both PICs
 */
void pic_eoi(int irq) {
    if (irq >= 8) {
        outb(PIC2_CMD, CMD_EOI);
    }
    outb(PIC1_CMD, CMD_EOI);
}

/**
 * Checks whether IRQ 7 or 15 was spurious (from electrical noise, for
 * example). A spurious IRQ has no in-service bit set and must not be
 * acknowledged on its own PIC; for IRQ 15 the master is acknowledged here.
 *
 * @param irq  IRQ number, 0-15
 * @return     true if the IRQ was spurious and must be ignored
 */
bool pic_is_spurious(int irq) {
    if (irq == 7) {
        outb(PIC1_CMD, OCW3_ISR);
        return !(inb(PIC1_CMD) & 0x80);
    }
    if (irq == 15) {
        outb(PIC2_CMD, OCW3_ISR);
        if (!(inb(PIC2_CMD) & 0x80)) {
            outb(PIC1_CMD, CMD_EOI); /* the master did see IRQ 2 */
            return true;
        }
    }
    return false;
}
