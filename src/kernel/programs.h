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

#include <stdint.h>
#include "arch/x86_64/interrupts.h"
#include "shared/kernal.h"

typedef enum {
    PROGRAM_EXITED,  /* ran and ended with KERNAL_EXIT */
    PROGRAM_CRASHED, /* ended by a CPU exception; see programs_crash */
    PROGRAM_NOT_FOUND,
    PROGRAM_NOT_A_PROGRAM, /* a directory, or not a PE32+ file for the program area */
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

void programs_init(void);

program_result_t program_run(const char *path, const char *args, uint64_t *exit_code);
program_result_t programs_run_basic(const uint8_t *file, uint64_t size);

int64_t programs_mem_grow(int64_t bytes);
int64_t programs_mem_info(kernal_mem_info_t *info);
int64_t programs_args(char *buf, uint64_t size);

const program_crash_t *programs_crash(void);

void programs_stop_check(void);

__attribute__((noreturn)) void programs_fault(const interrupt_frame_t *frame);

#endif
