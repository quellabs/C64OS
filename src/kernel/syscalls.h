/*
 * System calls: what the entries of the KERNAL jump table (shared/kernal.h)
 * do in the kernel. Arguments from programs are checked before use: a bad
 * pointer makes the call fail, it never reaches kernel memory.
 */
#ifndef SIXTYFOUR_SYSCALLS_H
#define SIXTYFOUR_SYSCALLS_H

#include "shared/abi.h"
#include <stdint.h>

ASM_CALL uint64_t syscall_dispatch(uint64_t number, uint64_t a1, uint64_t a2, uint64_t a3,
                                   uint64_t a4);

#endif
