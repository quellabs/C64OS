#include "drivers/keyboard.h"
#include "arch/x86_64/cpu.h"

#define BUFFER_SIZE 64 /* power of two */

/* Producers (the keyboard drivers) and one consumer (the main loop): each
 * index is written by one side only. Producers take turns, with interrupts
 * off while they push. */
static int              buffer[BUFFER_SIZE];
static volatile uint8_t head; /* written by the producers */
static volatile uint8_t tail; /* written by the consumer */

/**
 * Adds a key to the buffer. For keyboard drivers, from their interrupt
 * handler or elsewhere. When the buffer is full the key is dropped, like on the C64.
 *
 * @param key  an ASCII character or a KEY_* code
 */
void keyboard_push(int key) {
    /* Several drivers push (PS/2 and USB, from different interrupts and
     * from setup code): one at a time. */
    uint64_t flags = cpu_irq_save();

    uint8_t next = (head + 1) & (BUFFER_SIZE - 1);
    if (next != tail) { /* full: drop the key, like the C64's 10-key buffer */
        buffer[head] = key;
        head         = next;
    }
    cpu_irq_restore(flags);
}

/**
 * Takes the oldest key from the buffer, without waiting.
 *
 * @return  an ASCII character or a KEY_* code, or KEY_NONE if the buffer is empty
 */
int keyboard_trygetkey(void) {
    if (tail == head) {
        return KEY_NONE;
    }

    int key = buffer[tail];
    tail    = (tail + 1) & (BUFFER_SIZE - 1);
    return key;
}
