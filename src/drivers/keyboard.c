#include "drivers/keyboard.h"
#include "arch/x86_64/cpu.h"

static keyboard_t               *keys;           /* the running task's (keyboard_use) */
static keyboard_t               *typed;          /* the visible task's (keyboard_show) */
static keyboard_stop_handler_t   stop_handler;   /* told when STOP is taken */
static keyboard_screen_handler_t screen_handler; /* told of keys that choose a screen */

/* How many keys of each scancode are down: left and right Ctrl have the
 * same one, and so have the same keys of two keyboards. */
static uint8_t held[KEYBOARD_CODES];

static size_t keyboards_added; /* keyboards the drivers found (USB ones) */

/**
 * Makes a key buffer the one keys are taken from: the running task's.
 *
 * @param k  the state; kept in use until the next call
 */
void keyboard_use(keyboard_t *k) {
    keys = k;
}

/**
 * Makes a key buffer the one that keys typed go into: the visible task's.
 *
 * @param k  the buffer; kept in use until the next call
 */
void keyboard_show(keyboard_t *k) {
    typed = k;
}

/**
 * Adds a key to the buffer. For keyboard drivers, from their interrupt
 * handler or elsewhere. When the buffer is full the key is dropped, like on the C64.
 * A key that chooses a screen goes to its handler instead.
 *
 * @param key  an ASCII character or a KEY_* code
 */
void keyboard_push(int key) {
    /* Several drivers push (PS/2 and USB, from different interrupts and
     * from setup code): one at a time. */
    uint64_t flags = cpu_irq_save();
    if (KEY_IS_SCREEN(key)) {
        if (screen_handler) {
            screen_handler(key);
        }
        cpu_irq_restore(flags);
        return;
    }

    uint8_t next = (typed->head + 1) & (KEYBOARD_BUFFER - 1);
    if (next != typed->tail) { /* full: drop the key, like the C64's 10-key buffer */
        typed->buffer[typed->head] = key;
        typed->head                = next;
        typed->stop_pending        = typed->stop_pending || key == KEY_STOP;
    } else if (key == KEY_STOP) {
        /* STOP is never dropped: it takes the place of the newest key. */
        typed->buffer[(typed->head - 1) & (KEYBOARD_BUFFER - 1)] = key;
        typed->stop_pending                                      = true;
    }
    cpu_irq_restore(flags);
}

/**
 * Notes that a key went down or up. For keyboard drivers, which must call
 * it once for each: not again as the key repeats.
 *
 * @param scancode  the key, in scancode set 1
 * @param down      true if it went down
 */
void keyboard_hold(uint32_t scancode, bool down) {
    if (scancode >= KEYBOARD_CODES) {
        return;
    }

    uint64_t flags = cpu_irq_save();
    if (down && held[scancode] < UINT8_MAX) {
        held[scancode]++;
    } else if (!down && held[scancode] > 0) {
        held[scancode]--;
    }
    cpu_irq_restore(flags);
}

/**
 * Whether a key is down, for the running task: to one that is not on the
 * monitor none is.
 *
 * @param scancode  the key, in scancode set 1
 * @return          true if it is
 */
bool keyboard_held(uint32_t scancode) {
    return keys == typed && scancode < KEYBOARD_CODES && held[scancode] > 0;
}

/**
 * Whether a key is down, whichever task is on the monitor: for the KERNAL.
 *
 * @param scancode  the key, in scancode set 1
 * @return          true if it is
 */
bool keyboard_down(uint32_t scancode) {
    return scancode < KEYBOARD_CODES && held[scancode] > 0;
}

/**
 * Takes the oldest key from the buffer, without waiting.
 *
 * @return  an ASCII character or a KEY_* code, or KEY_NONE if the buffer is empty
 */
int keyboard_trygetkey(void) {
    if (keys->tail == keys->head) {
        return KEY_NONE;
    }

    int key    = keys->buffer[keys->tail];
    keys->tail = (keys->tail + 1) & (KEYBOARD_BUFFER - 1);

    /* STOP goes to the handler first, which may end a running program. */
    if (key == KEY_STOP) {
        if (stop_handler) {
            stop_handler();
        }
        keys->stop_pending = false;
    }
    return key;
}

/**
 * Drops every key in the buffer, STOP too.
 */
void keyboard_flush(void) {
    uint64_t flags     = cpu_irq_save();
    keys->tail         = keys->head;
    keys->stop_pending = false;
    cpu_irq_restore(flags);
}

/**
 * Whether STOP (CTRL+ESC) is in the running task's buffer and has not been taken yet.
 *
 * @return  true if it is
 */
bool keyboard_stop_pending(void) {
    return keys->stop_pending;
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
 * Sets the function called when a key that chooses a screen is pressed
 * (KEY_IS_SCREEN). It runs with interrupts off, often in an interrupt.
 *
 * @param handler  the function, or NULL
 */
void keyboard_set_screen_handler(keyboard_screen_handler_t handler) {
    screen_handler = handler;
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
