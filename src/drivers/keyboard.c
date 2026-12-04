#include "drivers/keyboard.h"

#define BUFFER_SIZE 64 /* power of two */

/* Single producer (the keyboard IRQ) and single consumer (the main loop):
 * each index is written by one side only, so no locking is needed. */
static int              buffer[BUFFER_SIZE];
static volatile uint8_t head; /* written by the producer */
static volatile uint8_t tail; /* written by the consumer */

/**
 * Adds a key to the buffer. For keyboard drivers; called from their interrupt
 * handler. When the buffer is full the key is dropped, like on the C64.
 *
 * @param key  an ASCII character or a KEY_* code
 */
void keyboard_push(int key) {
    uint8_t next = (head + 1) & (BUFFER_SIZE - 1);
    if (next == tail) {
        return; /* full: drop the key, like the C64's 10-key buffer */
    }

    buffer[head] = key;
    head         = next;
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
