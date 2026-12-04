/*
 * Programs (.PRG): loading one from the selected drive into the program
 * area, running it in ring 3 until it exits or crashes, and cleaning up.
 * One program runs at a time. See docs/programs.md.
 */
#ifndef C64OS_PROGRAMS_H
#define C64OS_PROGRAMS_H

#include <stdint.h>
#include "arch/x86_64/interrupts.h"

typedef enum {
    PROGRAM_EXITED,         /* ran and ended with KERNAL_EXIT */
    PROGRAM_CRASHED,        /* ended by a CPU exception; see programs_crash */
    PROGRAM_NOT_FOUND,
    PROGRAM_NOT_A_PROGRAM,  /* a directory, or not a PE32+ file for the program area */
    PROGRAM_TOO_BIG,
    PROGRAM_OUT_OF_MEMORY,
    PROGRAM_DISK_ERROR,
} program_result_t;

/* What made a program crash. */
typedef struct {
    uint64_t vector;        /* CPU exception number */
    uint64_t rip;           /* where */
    uint64_t address;       /* for a page fault: the address it touched */
} program_crash_t;

void programs_init(void);

program_result_t program_run(const char *path, uint64_t *exit_code);

const program_crash_t *programs_crash(void);

__attribute__((noreturn)) void programs_fault(const interrupt_frame_t *frame);

#endif
