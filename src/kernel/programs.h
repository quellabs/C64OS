/*
 * Programs (.PRG): loading one from the selected drive into the program
 * area, running it in ring 3 until it exits or crashes, and cleaning up.
 * One program runs at a time. A running program has a heap between its
 * image and its stack, which it grows with KERNAL_MEM_GROW, and an argument
 * string. STOP (CTRL+ESC) ends it. See docs/programs.md.
 *
 * BASIC is run the same way, but from its own area (MEMMAP_ROM_BASE), so
 * that the program area is free for the programs it runs.
 */
#ifndef SIXTYFOUR_PROGRAMS_H
#define SIXTYFOUR_PROGRAMS_H

#include <stdbool.h>
#include <stdint.h>
#include "arch/x86_64/interrupts.h"
#include "shared/kernal.h"

typedef enum {
    PROGRAM_EXITED,  /* ran and ended with KERNAL_EXIT */
    PROGRAM_CRASHED, /* ended by a CPU exception; see programs_crash */
    PROGRAM_NOT_FOUND,
    PROGRAM_NOT_A_PROGRAM, /* a directory, or not an image for the program area */
    PROGRAM_TOO_BIG,
    PROGRAM_OUT_OF_MEMORY,
    PROGRAM_DISK_ERROR,
    PROGRAM_BUSY,    /* a program is running already */
    PROGRAM_STOPPED, /* ended by STOP (CTRL+ESC) */
} program_result_t;

/* What made a program crash. */
typedef struct {
    uint64_t vector;  /* CPU exception number */
    uint64_t rip;     /* where */
    uint64_t address; /* for a page fault: the address it touched */
} program_crash_t;

/* Where a program's memory goes, from its image and what it asks for. */
typedef struct {
    uint64_t image_size; /* from MEMMAP_PROGRAM_BASE, whole pages */
    uint64_t heap_start; /* just after the image */
    uint64_t reserved;   /* heap set aside: mapped from heap_start, whole pages */
    uint64_t stack_base; /* the stack, up to MEMMAP_PROGRAM_TOP */
} program_layout_t;

/* The program a task runs, if any. */
typedef struct {
    bool             running;
    bool             cursor;     /* whether the caller's cursor showed (console_show_cursor) */
    program_layout_t layout;     /* where its memory is */
    uint64_t         heap_start; /* just after the image, page-aligned */
    uint64_t         heap_end;   /* the next byte KERNAL_MEM_GROW hands out */
    uint64_t         mapped_end; /* pages are mapped up to this: at least the heap set aside */
} program_t;

/* A task's program, and how its last one ended. Its fields are for
 * programs.c. */
typedef struct {
    program_t       program;
    program_crash_t crash;
    bool            crashed;
    bool            stopped; /* by STOP */
} programs_t;

void programs_init(void);
bool programs_map_table(void);
void programs_use(programs_t *p);

program_result_t program_run(const char *path, uint64_t *exit_code);
program_result_t programs_run_basic(const uint8_t *file, uint64_t size);

int64_t programs_mem_grow(int64_t bytes);
int64_t programs_mem_info(kernal_mem_info_t *info);

const program_crash_t *programs_crash(void);

void programs_stop_check(void);

__attribute__((noreturn)) void programs_fault(const interrupt_frame_t *frame);

#endif
