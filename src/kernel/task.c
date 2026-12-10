#include "kernel/task.h"
#include "kernel/memmap.h"
#include "kernel/music.h"
#include "kernel/pages.h"
#include "kernel/panic.h"
#include "kernel/screens.h"
#include "arch/x86_64/cpu.h"
#include "arch/x86_64/interrupts.h"
#include "arch/x86_64/paging.h"
#include "arch/x86_64/usermode.h"
#include "drivers/timer.h"
#include "lib/lib.h"

#define STACK_PAGES 16                                /* a task's kernel stack: 64 KiB */
#define TASK_PAGES  (sizeof(task_t) / PAGE_SIZE + 1)  /* the task_t itself */
#define ROOM        (32ULL * 1024 * 1024 / PAGE_SIZE) /* free pages to start a task with */

static task_t  first;   /* the task the kernel starts with */
static task_t *current; /* the running one */

static uint64_t wakes = 1; /* counts the times there may be something to do again */

/**
 * Makes every module work on a task's state.
 *
 * @param t  the task
 */
static void use_task(task_t *t) {
    video_use(&t->screen);
    console_use(&t->console);
    keyboard_use(&t->keyboard);
    mouse_use(&t->mouse, &t->screen.pointer);
    volumes_use(&t->places);
    files_use(&t->files);
    graphics_use(&t->graphics);
    programs_use(&t->programs);
    sound_use(&t->sound);
}

/**
 * The running task.
 *
 * @return  the task
 */
task_t *tasks_running(void) {
    return current;
}

/**
 * Puts a task on the monitor: its screen is shown, and keys and the mouse
 * go to it.
 *
 * @param t  the task
 */
void tasks_show(task_t *t) {
    video_show(&t->screen);
    keyboard_show(&t->keyboard);
    mouse_show(&t->mouse, &t->screen.pointer);
}

/**
 * Sets up the first task, which the kernel starts in. Call before anything
 * else: printing, keys and the panic screen all need a task.
 */
void tasks_init(void) {
    first.next = &first;
    current    = &first;
    video_boot_screen(&first.screen);
    console_fresh(&first.console);
    files_add(&first.files);
    volumes_add(&first.places);
    sound_add(&first.sound);
    use_task(&first);
    tasks_show(&first);
}

/**
 * Fills the lower half of the address space in use, for the task in use:
 * the KERNAL jump table, the BASIC area and screen memory. Panics if
 * memory runs out.
 */
static void fill_space(void) {
    if (!programs_map_table() || !memmap_add(MEMMAP_BASIC_BASE, MEMMAP_BASIC_SIZE, PAGE_USER)) {
        panic("?OUT OF MEMORY ERROR: CANNOT MAP THE BASIC AREA");
    }
    video_map();
}

/**
 * Looks after the running program on the way back to it from an interrupt:
 * STOP ends it, and other tasks get their turn.
 */
static void back_to_program(void) {
    programs_stop_check();
    tasks_check();
}

/**
 * Gives the first task its memory, in the loader's address space. Call
 * after memmap_init and programs_init; panics if memory runs out.
 */
void tasks_map(void) {
    first.space = paging_space();
    fill_space();
    irq_set_user_hook(back_to_program);
}

/**
 * Allocates zeroed pages that the kernel keeps for good.
 *
 * @param count  how many
 * @return       their start, or NULL if there is not enough memory
 */
static void *new_pages(uint64_t count) {
    uint64_t phys = page_alloc(count);
    if (!phys) {
        return NULL;
    }
    return memset(phys_to_virt(phys), 0, count * PAGE_SIZE);
}

/**
 * Makes a task, which runs a function from its first turn on. Its screen is
 * not shown yet (tasks_show).
 *
 * @param run  the function; it must not return
 * @return     the task, or NULL if there is not enough memory
 */
task_t *tasks_new(task_main_t run) {
    if (pages_free() < ROOM) {
        return NULL;
    }

    /* With that much free, these few pages are there. */
    task_t  *t     = new_pages(TASK_PAGES);
    uint8_t *stack = new_pages(STACK_PAGES);
    if (!t || !stack || !video_new_screen(&t->screen) || !(t->space = paging_space_new())) {
        panic("?OUT OF MEMORY ERROR: CANNOT START A TASK");
    }
    t->stack = usermode_new_stack(stack + STACK_PAGES * PAGE_SIZE, run);
    console_fresh(&t->console);
    volumes_fresh(&t->places);
    volumes_add(&t->places);
    files_add(&t->files);
    sound_add(&t->sound);

    /* Fill its memory as if it ran, then be the running task again. */
    use_task(t);
    paging_space_use(t->space);
    fill_space();
    paging_space_use(current->space);
    use_task(current);

    t->next       = current->next;
    current->next = t;
    return t;
}

/**
 * Goes on with another task. Returns when it is this task's turn again.
 *
 * @param t  the task; not the running one
 */
static void switch_to(task_t *t) {
    uint64_t flags = cpu_irq_save();
    task_t  *from  = current;

    current = t;
    use_task(t);
    paging_space_use(t->space);
    usermode_switch(&from->stack, t->stack);
    cpu_irq_restore(flags);
}

/**
 * The next task that may have something to do: one that has not found
 * nothing to do since the last wake-up.
 *
 * @return  the task, or NULL if all others are idle
 */
static task_t *next_ready(void) {
    for (task_t *t = current->next; t != current; t = t->next) {
        if (t->idle != wakes) {
            return t;
        }
    }
    return NULL;
}

/**
 * Lets other tasks run while this one waits for something, such as a key.
 * Returns after a while: look whether it has come, and if not, call this
 * again. If every task waits, the CPU sleeps until the next interrupt (the
 * 60 Hz timer's at the latest), and then each gets to look once. Call with
 * interrupts on; other tasks run the kernel's code meanwhile.
 */
void tasks_wait(void) {
    screens_check();
    music_collect();
    current->idle = wakes;

    task_t *t = next_ready();
    if (t) {
        switch_to(t);
    } else {
        cpu_halt();
        wakes++;
    }
    current->idle = 0;
}

/**
 * Gives the next task its turn if there was a timer tick since the last
 * turn was given. Called where the running task's program is about to go on.
 */
void tasks_check(void) {
    static uint64_t last;
    uint64_t        now = timer_ticks();
    if (now == last) {
        return;
    }

    last = now;
    wakes++;
    screens_check();
    music_collect();
    if (current->next != current) {
        switch_to(current->next);
    }
}
