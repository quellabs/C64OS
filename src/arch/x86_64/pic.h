/* Legacy 8259 programmable interrupt controllers (master + slave). */
#ifndef SIXTYFOUR_PIC_H
#define SIXTYFOUR_PIC_H

#include <stdbool.h>

void pic_init(void);
void pic_unmask(int irq);
void pic_mask(int irq);
void pic_eoi(int irq);
bool pic_is_spurious(int irq);

#endif
