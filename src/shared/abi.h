/*
 * The calling convention where C and assembly meet: the C functions the .asm
 * files call (kernel_main, interrupt_dispatch, the syscall handler,
 * loader_main) and the assembly functions C calls (gdt_init,
 * usermode_enter, basic_setjmp, ...). The .asm files are written for the
 * Microsoft x64 convention: arguments in RCX, RDX, R8 and R9, 32 bytes of
 * shadow space, and RBX, RBP, RDI, RSI, R12-R15 and XMM6-XMM15 kept across
 * a call.
 *
 * clang's own convention for the ELF images is System V, which passes the
 * arguments in other registers: ASM_CALL makes it use the assembly's. (For
 * the loader, a Windows target, it changes nothing.) Code that calls
 * nothing in assembly and is not called from it keeps the compiler's own
 * convention.
 *
 * The extension interface has its own marker, KXT_CALL (shared/kxt.h), and
 * the KERNAL jump table for programs too, KERNAL_CALL (shared/kernal.h):
 * the same convention, since those headers stand alone.
 */
#ifndef SIXTYFOUR_ABI_H
#define SIXTYFOUR_ABI_H

#define ASM_CALL __attribute__((ms_abi))

#endif
