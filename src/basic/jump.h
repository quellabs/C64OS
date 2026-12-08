/*
 * Non-local jumps, like the C library's setjmp and longjmp (which a
 * freestanding program does not have). BASIC uses them as the C version of
 * exceptions: an error deep inside the lexer, parser or interpreter
 * jumps straight back to whoever started the work (see errors.h).
 *
 * basic_setjmp saves the registers the Microsoft x64 calling convention
 * keeps across calls (rbx, rbp, rdi, rsi, r12-r15, the stack pointer, the
 * return address and xmm6-xmm15) and returns 0. basic_longjmp puts them
 * back, so basic_setjmp seems to return a second time, with the given value.
 * As with setjmp, local variables changed between the two must be volatile.
 */
#ifndef SIXTYFOUR_BASIC_JUMP_H
#define SIXTYFOUR_BASIC_JUMP_H

#include "shared/abi.h"
#include <stdint.h>

typedef struct {
    uint64_t saved[30]; /* 10 registers, then xmm6-xmm15 (2 words each) */
} basic_jump_t;

ASM_CALL __attribute__((returns_twice)) int basic_setjmp(basic_jump_t *jump);
ASM_CALL __attribute__((noreturn)) void     basic_longjmp(basic_jump_t *jump, int value);

#endif
