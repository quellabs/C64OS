/*
 * Tasks: what the kernel keeps for each thing that runs on its own (for now
 * only one, BASIC with the program it runs). Everything a program can see
 * or change is in its task: its address space with all its memory, its
 * screen, its files,
 * where it is on the drives, and the keys typed to it.
 *
 * Each part belongs to a module, which knows what is in it and works on the
 * one it was told to use last (console_use, files_use, ...): the running
 * task's. What is not
 * here is shared by all tasks: the hardware, the drives, what the monitor
 * shows now.
 *
 * One task is visible: the monitor shows its screen and keys typed are its.
 * The others run on all the same. The timer takes the CPU from one task and
 * gives it to the next, on every tick, but only while the task's program
 * runs: a task inside the kernel goes on until its call is done, or has to
 * wait for something (tasks_wait). So the kernel never has to expect
 * another task halfway through its own work, except across tasks_wait.
 */
#ifndef SIXTYFOUR_TASK_H
#define SIXTYFOUR_TASK_H

#include "arch/x86_64/usermode.h"
#include "drivers/keyboard.h"
#include "drivers/mouse.h"
#include "drivers/sound/sound.h"
#include "drivers/video/video.h"
#include "fs/volumes.h"
#include "kernel/console.h"
#include "kernel/files.h"
#include "kernel/graphics.h"
#include "kernel/programs.h"

typedef struct task {
    struct task *next;  /* the tasks form a ring, and take turns along it */
    uint64_t     stack; /* its kernel stack pointer, while it does not run */
    uint64_t     idle;  /* the wake-up it found nothing to do at (tasks_wait) */

    uint64_t       space; /* its address space (paging_space_new) */
    video_screen_t screen;
    console_t      console;
    keyboard_t     keyboard;
    mouse_t        mouse;
    places_t       places; /* the selected device and current directories */
    files_t        files;
    graphics_t     graphics;
    programs_t     programs;
    sound_state_t  sound;
} task_t;

void tasks_init(void);
void tasks_map(void);

task_t *tasks_new(task_main_t run);
task_t *tasks_running(void);
void    tasks_show(task_t *t);

void tasks_wait(void);
void tasks_check(void);

#endif
