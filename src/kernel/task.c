#include "kernel/task.h"
#include "kernel/memmap.h"
#include "kernel/panic.h"
#include "arch/x86_64/paging.h"

static task_t first; /* the task the kernel starts with */

/**
 * Makes every module work on a task's state.
 *
 * @param t  the task
 */
static void use_task(task_t *t) {
    video_use(&t->screen);
    console_use(&t->console);
    keyboard_use(&t->keyboard);
    volumes_use(&t->places);
    files_use(&t->files);
    graphics_use(&t->graphics);
    programs_use(&t->programs);
}

/**
 * Sets up the first task, which the kernel starts in. Call before anything
 * else: printing, keys and the panic screen all need a task.
 */
void tasks_init(void) {
    video_boot_screen(&first.screen);
    console_fresh(&first.console);
    use_task(&first);
}

/**
 * Fills the first task's lower half of the address space, the loader's:
 * the KERNAL jump table, the BASIC area and screen memory. Call after
 * memmap_init and programs_init; panics if memory runs out.
 */
void tasks_map(void) {
    first.space = paging_space();
    if (!programs_map_table() || !memmap_add(MEMMAP_BASIC_BASE, MEMMAP_BASIC_SIZE, PAGE_USER)) {
        panic("?OUT OF MEMORY ERROR: CANNOT MAP THE BASIC AREA");
    }
    video_map();
}
