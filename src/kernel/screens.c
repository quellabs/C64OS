#include "kernel/screens.h"
#include "kernel/task.h"
#include "arch/x86_64/cpu.h"
#include "drivers/keyboard.h"
#include <stddef.h>

static task_t     *screens[KEY_SCREENS]; /* NULL: not started yet */
static size_t      visible;              /* the one on the monitor */
static int         wanted;               /* the key that chose one to start; 0: none */
static task_main_t screen_main;          /* what a screen's task runs */

/**
 * Puts a screen on the monitor.
 *
 * @param i  its number, from 0; it must have been started
 */
static void show(size_t i) {
    visible = i;
    tasks_show(screens[i]);
}

/**
 * The screen a key chooses. The one before or after is the next that has
 * been started, after the last the first again.
 *
 * @param key  the key (KEY_IS_SCREEN)
 * @return     the screen's number, from 0
 */
static size_t chosen(int key) {
    if (key <= KEY_SCREEN(KEY_SCREENS)) {
        return (size_t)(key - KEY_SCREEN(1));
    }

    /* Ends at the visible one at the latest. */
    size_t step = key == KEY_SCREEN_AFTER ? 1 : KEY_SCREENS - 1;
    size_t i    = visible;
    do {
        i = (i + step) % KEY_SCREENS;
    } while (!screens[i]);
    return i;
}

/**
 * Takes a key that chooses a screen (the keyboard's screen handler; runs
 * with interrupts off). One that has been started is shown at once,
 * whatever the kernel is doing; to start one, it must be done first.
 *
 * @param key  the key
 */
static void take_key(int key) {
    size_t i = chosen(key);
    wanted   = 0;
    if (screens[i]) {
        show(i);
    } else {
        wanted = key;
    }
}

/**
 * Starts the screen a key chose, if it was not started yet, and shows it.
 * Without enough memory nothing happens. Called between tasks' turns,
 * where the kernel is not in the middle of anything.
 */
void screens_check(void) {
    uint64_t flags = cpu_irq_save();
    int      key   = wanted;
    wanted         = 0;
    cpu_irq_restore(flags);
    if (!key) {
        return;
    }

    size_t  i = chosen(key);
    task_t *t = tasks_new(screen_main);
    if (t) {
        flags      = cpu_irq_save();
        screens[i] = t;
        show(i);
        cpu_irq_restore(flags);
    }
}

/**
 * Makes the running task the first screen, and lets keys choose others.
 *
 * @param run  what each other screen's task runs; it must not return
 */
void screens_init(task_main_t run) {
    screen_main = run;
    screens[0]  = tasks_running();
    keyboard_set_screen_handler(take_key);
}
