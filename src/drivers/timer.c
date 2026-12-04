#include "drivers/timer.h"
#include "arch/x86_64/cpu.h"
#include "arch/x86_64/interrupts.h"

#define PIT_CHANNEL0 0x40
#define PIT_COMMAND  0x43
#define PIT_BASE_HZ  1193182 /* the PIT's input clock */
#define MAX_HOOKS    4

static volatile uint64_t ticks;
static timer_hook_t      hooks[MAX_HOOKS];
static size_t            hook_count;

/**
 * IRQ 0 handler: counts one tick and runs the tick hooks, in the order they
 * were added.
 */
static void timer_irq(void) {
    ticks++;
    for (size_t i = 0; i < hook_count; i++) {
        hooks[i]();
    }
}

/**
 * Adds a function to run on every tick, in the interrupt handler (with
 * interrupts off), such as the screen refresh or USB polling.
 *
 * @param hook  the function
 * @return      false if there are already MAX_HOOKS
 */
bool timer_add_tick_hook(timer_hook_t hook) {
    if (hook_count == MAX_HOOKS) {
        return false;
    }
    hooks[hook_count++] = hook;
    return true;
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
    return ticks; /* a single aligned 64-bit load: atomic on x86-64 */
}
