#include "drivers/timer.h"
#include "arch/x86_64/cpu.h"
#include "arch/x86_64/interrupts.h"

#define PIT_CHANNEL0   0x40
#define PIT_COMMAND    0x43
#define PIT_BASE_HZ    1193182      /* the PIT's input clock */

static volatile uint64_t ticks;

/**
 * IRQ 0 handler: counts one tick.
 */
static void timer_irq(void) {
    ticks++;
}

/**
 * Programs the PIT to interrupt TIMER_HZ times a second and installs the tick
 * handler.
 */
void timer_init(void) {
    /* The PIT counts down from the divisor at PIT_BASE_HZ, rounded. */
    uint32_t divisor = (PIT_BASE_HZ + TIMER_HZ / 2) / TIMER_HZ;

    outb(PIT_COMMAND, 0x36); /* channel 0, lo/hi byte, mode 3 (square wave) */
    outb(PIT_CHANNEL0, (uint8_t)divisor);
    outb(PIT_CHANNEL0, (uint8_t)(divisor >> 8));
    irq_install(0, timer_irq);
}

/**
 * Number of timer ticks since timer_init.
 *
 * @return  ticks, TIMER_HZ per second
 */
uint64_t timer_ticks(void) {
    return ticks;   /* a single aligned 64-bit load: atomic on x86-64 */
}
