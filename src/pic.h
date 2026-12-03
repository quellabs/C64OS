/* Legacy 8259 programmable interrupt controllers (master + slave). */
#ifndef C64OS_PIC_H
#define C64OS_PIC_H

#include <stdbool.h>

void pic_init(void);            /* remaps IRQ 0-15 to vectors 32-47, all masked */
void pic_unmask(int irq);
void pic_mask(int irq);
void pic_eoi(int irq);
bool pic_is_spurious(int irq);

#endif
