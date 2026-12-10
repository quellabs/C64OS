/*
 * Tasks: what the kernel keeps for each thing that runs on its own (for now
 * only one, BASIC with the program it runs). Everything a program can see
 * or change is in its task: its address space with all its memory, its
 * screen, its files,
 * where it is on the drives, and the keys typed to it.
 *
 * Each part belongs to a module, which knows what is in it and works on the
 * one it was told to use last (console_use, files_use, ...). What is not
 * here is shared by all tasks: the hardware, the drives, what the monitor
 * shows now.
 */
#ifndef SIXTYFOUR_TASK_H
#define SIXTYFOUR_TASK_H

#include "drivers/keyboard.h"
#include "drivers/video/video.h"
#include "fs/volumes.h"
#include "kernel/console.h"
#include "kernel/files.h"
#include "kernel/graphics.h"
#include "kernel/programs.h"

typedef struct {
    uint64_t       space; /* its address space (paging_space_new) */
    video_screen_t screen;
    console_t      console;
    keyboard_t     keyboard;
    places_t       places; /* the selected device and current directories */
    files_t        files;
    graphics_t     graphics;
    programs_t     programs;
} task_t;

void tasks_init(void);
void tasks_map(void);

#endif
