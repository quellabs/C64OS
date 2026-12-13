#include "kernel/screens.h"
#include "kernel/task.h"
#include "arch/x86_64/cpu.h"
#include "drivers/keyboard.h"
#include "drivers/timer.h"
#include "drivers/video/video.h"
#include "lib/lib.h"
#include <stddef.h>

#define BAR_TICKS (TIMER_HZ * 3 / 2) /* the bar stays up this long after a switch */
#define ALT_TICKS (TIMER_HZ / 5)     /* and comes up when Alt is held this long */
#define SC_ALT    0x38               /* scancode set 1, either Alt (keyboard_down) */
#define SC_CTRL   0x1D               /* either Ctrl */

static task_t     *screens[KEY_SCREENS]; /* NULL: not started yet */
static size_t      visible;              /* the one on the monitor */
static int         wanted;               /* the key that chose one to start; 0: none */
static task_main_t screen_main;          /* what a screen's task runs */

/* When the bar last had news (a switch, or no memory for a screen), and
 * the screen it could not start, if that was the news. */
static uint64_t news_at;
static int      failed = -1;

/**
 * Puts a screen on the monitor, and the bar up to say so.
 *
 * @param i  its number, from 0; it must have been started
 */
static void show(size_t i) {
    visible = i;
    failed  = -1;
    news_at = timer_ticks();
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

    /* Without the memory, the bar says so. */
    size_t  i = chosen(key);
    task_t *t = tasks_new(screen_main);
    flags     = cpu_irq_save();
    if (t) {
        screens[i] = t;
        show(i);
    } else {
        failed  = (int)i;
        news_at = timer_ticks();
    }
    cpu_irq_restore(flags);
}

/**
 * Adds text to the bar, in one style.
 *
 * @param bar    the bar
 * @param text   the text; what does not fit is left out
 * @param style  VIDEO_BAR_*
 */
static void bar_add(video_bar_t *bar, const char *text, uint8_t style) {
    for (; *text && bar->length < VIDEO_BAR_MAX; text++) {
        bar->text[bar->length]  = *text;
        bar->style[bar->length] = style;
        bar->length++;
    }
}

/**
 * Writes a screen's number, from 1, as text.
 *
 * @param out  receives it, with a space on either side
 * @param i    the screen's number, from 0
 */
static void number(char out[5], size_t i) {
    size_t n = i + 1, k = 0;
    out[k++] = ' ';
    if (n >= 10) {
        out[k++] = (char)('0' + n / 10);
    }
    out[k++] = (char)('0' + n % 10);
    out[k++] = ' ';
    out[k]   = '\0';
}

/**
 * Fills the bar: the screen on the monitor, or the one there was no memory
 * for, then every screen's number: the visible one marked, those not
 * started yet dimmed.
 *
 * @param bar  the bar, all zero
 */
static void bar_fill(video_bar_t *bar) {
    char n[5];
    number(n, failed >= 0 ? (size_t)failed : visible);
    bar_add(bar, "SCREEN", VIDEO_BAR_TEXT);
    bar_add(bar, n, VIDEO_BAR_TEXT);
    if (failed >= 0) {
        bar_add(bar, "- NOT ENOUGH MEMORY", VIDEO_BAR_TEXT);
    }
    bar_add(bar, "    ", VIDEO_BAR_TEXT);

    for (size_t i = 0; i < KEY_SCREENS; i++) {
        number(n, i);
        bar_add(bar, n,
                i == visible ? VIDEO_BAR_MARK
                : screens[i] ? VIDEO_BAR_TEXT
                             : VIDEO_BAR_DIM);
    }
}

/**
 * Puts the bar up or takes it down (a timer tick hook): it is up for a
 * while after news, and while Alt is held on its own.
 */
static void screens_tick(void) {
    static uint64_t alt_since;
    uint64_t        now = timer_ticks();
    bool            alt = keyboard_down(SC_ALT) && !keyboard_down(SC_CTRL);
    alt_since           = alt ? (alt_since ? alt_since : now) : 0;

    video_bar_t bar   = { 0 };
    uint64_t    flags = cpu_irq_save();
    if ((news_at && now - news_at < BAR_TICKS) || (alt_since && now - alt_since >= ALT_TICKS)) {
        bar_fill(&bar);
    }
    cpu_irq_restore(flags);
    video_set_bar(&bar);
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
    timer_add_tick_hook(screens_tick);
}
