#include "drivers/keyboard.h"
#include "arch/x86_64/cpu.h"

#define BUFFER_SIZE 64 /* power of two */

/* Producers (the keyboard drivers) and one consumer (the main loop): each
 * index is written by one side only. Producers take turns, with interrupts
 * off while they push. */
static int              buffer[BUFFER_SIZE];
static volatile uint8_t head; /* written by the producers */
static volatile uint8_t tail; /* written by the consumer */

/* STOP is in the buffer, not yet taken; and who is told when it is. */
static volatile bool           stop_pending;
static keyboard_stop_handler_t stop_handler;

static size_t keyboards_added; /* keyboards the drivers found (USB ones) */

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
        stop_pending = stop_pending || key == KEY_STOP;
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

    /* STOP goes to the handler first, which may end a running program. */
    if (key == KEY_STOP) {
        if (stop_handler) {
            stop_handler();
        }
        stop_pending = false;
    }
    return key;
}

/**
 * Drops every key in the buffer, STOP too.
 */
void keyboard_flush(void) {
    uint64_t flags = cpu_irq_save();
    tail           = head;
    stop_pending   = false;
    cpu_irq_restore(flags);
}

/**
 * Whether STOP (CTRL+ESC) is in the buffer and has not been taken yet.
 *
 * @return  true if it is
 */
bool keyboard_stop_pending(void) {
    return stop_pending;
}

/**
 * Sets the function called when STOP is taken from the buffer, before it
 * is handed out. It may not return (it can end the running program).
 *
 * @param handler  the function, or NULL
 */
void keyboard_set_stop_handler(keyboard_stop_handler_t handler) {
    stop_handler = handler;
}

/**
 * Counts a keyboard a driver found (a USB keyboard), for the banner.
 */
void keyboard_add(void) {
    keyboards_added++;
}

/**
 * The number of keyboards drivers added with keyboard_add.
 *
 * @return  the count
 */
size_t keyboard_count(void) {
    return keyboards_added;
}
