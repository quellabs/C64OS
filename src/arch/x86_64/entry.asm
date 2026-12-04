; =============================================================================
;  SIXTYFOUR OS kernel - entry point (x86-64)
;
;  The loader jumps here (see shared/boot_info.h) with:
;      rcx = physical address of the boot_info_t   (Microsoft x64 ABI)
;      interrupts disabled, the loader's page tables active,
;      still running on the loader's (firmware-allocated) stack.
;  We switch to the kernel's own stack and call kernel_main(boot_info).
; =============================================================================

bits 64
default rel

KERNEL_STACK_SIZE equ 64 * 1024

section .bss
alignb 16
kernel_stack:
    resb KERNEL_STACK_SIZE
kernel_stack_top:

section .text

global kernel_entry
extern kernel_main

kernel_entry:
    cli
    cld
    lea rsp, [kernel_stack_top]     ; 16-byte aligned
    xor ebp, ebp                    ; end of the frame-pointer chain
    sub rsp, 32                     ; shadow space; rcx (boot_info) is untouched
    call kernel_main                ; never returns
.halt:
    cli
    hlt
    jmp .halt
