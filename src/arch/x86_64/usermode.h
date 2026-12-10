/*
 * Ring 3: the TSS, the syscall instruction, and entering and leaving a
 * program (usermode_enter / usermode_return in cpu.asm). Also switching
 * between tasks, which each have a kernel stack (usermode_switch).
 *
 * System calls go to the handler the kernel registers with usermode_init,
 * so this layer stays below the kernel.
 */
#ifndef SIXTYFOUR_ARCH_USERMODE_H
#define SIXTYFOUR_ARCH_USERMODE_H

#include "shared/abi.h"
#include <stdint.h>

/* Handles a system call: its number and up to four arguments. syscall_entry
 * (cpu.asm) calls it. */
typedef uint64_t(ASM_CALL *syscall_handler_t)(uint64_t number, uint64_t a1, uint64_t a2,
                                              uint64_t a3, uint64_t a4);

void usermode_init(syscall_handler_t handler);

/* What a task runs. It must not return. */
typedef void (*task_main_t)(void);

uint64_t usermode_new_stack(void *top, task_main_t run);

/* cpu.asm */
ASM_CALL void usermode_switch(uint64_t *save, uint64_t load);

ASM_CALL uint64_t                       usermode_enter(uint64_t entry, uint64_t stack);
ASM_CALL __attribute__((noreturn)) void usermode_return(uint64_t value);

#endif
