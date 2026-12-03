#include "arch/x86_64/pic.h"
#include "arch/x86_64/cpu.h"
#include "arch/x86_64/interrupts.h"

#define PIC1_CMD   0x20
#define PIC1_DATA  0x21
#define PIC2_CMD   0xA0
#define PIC2_DATA  0xA1

#define ICW1_INIT  0x11     /* initialise, cascade mode, ICW4 follows */
#define ICW4_8086  0x01
#define OCW3_ISR   0x0B     /* next read of the command port returns the in-service register */
#define CMD_EOI    0x20

void pic_init(void) {
    outb(PIC1_CMD, ICW1_INIT);  io_wait();
    outb(PIC2_CMD, ICW1_INIT);  io_wait();
    outb(PIC1_DATA, IRQ_BASE_VECTOR);       io_wait();  /* master: IRQ 0-7  -> 32-39 */
    outb(PIC2_DATA, IRQ_BASE_VECTOR + 8);   io_wait();  /* slave:  IRQ 8-15 -> 40-47 */
    outb(PIC1_DATA, 0x04);      io_wait();  /* slave is attached to master IRQ 2 */
    outb(PIC2_DATA, 0x02);      io_wait();  /* slave's cascade identity */
    outb(PIC1_DATA, ICW4_8086); io_wait();
    outb(PIC2_DATA, ICW4_8086); io_wait();

    /* Mask everything except the cascade line; drivers unmask their own IRQ. */
    outb(PIC1_DATA, 0xFF & ~(1 << 2));
    outb(PIC2_DATA, 0xFF);
}

void pic_unmask(int irq) {
    uint16_t port = irq < 8 ? PIC1_DATA : PIC2_DATA;
    outb(port, inb(port) & ~(1 << (irq & 7)));
}

void pic_mask(int irq) {
    uint16_t port = irq < 8 ? PIC1_DATA : PIC2_DATA;
    outb(port, inb(port) | (1 << (irq & 7)));
}

void pic_eoi(int irq) {
    if (irq >= 8) {
        outb(PIC2_CMD, CMD_EOI);
    }
    outb(PIC1_CMD, CMD_EOI);
}

/* IRQ 7 and 15 can fire spuriously (e.g. on electrical noise). A spurious IRQ
 * has no in-service bit set and must not be acknowledged on its own PIC. */
bool pic_is_spurious(int irq) {
    if (irq == 7) {
        outb(PIC1_CMD, OCW3_ISR);
        return !(inb(PIC1_CMD) & 0x80);
    }
    if (irq == 15) {
        outb(PIC2_CMD, OCW3_ISR);
        if (!(inb(PIC2_CMD) & 0x80)) {
            outb(PIC1_CMD, CMD_EOI);    /* the master did see IRQ 2 */
            return true;
        }
    }
    return false;
}
