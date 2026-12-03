; =============================================================================
;  C64OS - CPU setup: GDT, interrupt entry stubs, stack switch (x86-64)
;  All functions use the Microsoft x64 calling convention (like the C code).
; =============================================================================

bits 64
default rel

KERNEL_CS equ 0x08
KERNEL_DS equ 0x10

; -----------------------------------------------------------------------------
;  Global Descriptor Table. In long mode segmentation is mostly ignored, but the
;  CPU still needs a valid 64-bit code segment and a data segment. Kept in
;  writable memory: the CPU sets the "accessed" bit when loading a segment
;  (pre-set here as well).
; -----------------------------------------------------------------------------
section .data
align 16
gdt:
    dq 0                            ; 0x00: null descriptor
    dq 0x00AF9B000000FFFF           ; 0x08: kernel code, 64-bit, ring 0
    dq 0x00CF93000000FFFF           ; 0x10: kernel data, ring 0
gdt_end:

section .text

; void gdt_init(void)
; Loads our GDT and reloads every segment register, replacing the firmware's.
global gdt_init
gdt_init:
    sub rsp, 16
    mov word [rsp], gdt_end - gdt - 1   ; limit
    lea rax, [gdt]
    mov [rsp + 2], rax                  ; base
    lgdt [rsp]
    add rsp, 16

    mov ax, KERNEL_DS
    mov ds, ax
    mov es, ax
    mov ss, ax
    xor eax, eax
    mov fs, ax
    mov gs, ax

    ; CS can only be reloaded with a far jump/return.
    lea rax, [.reload_cs]
    push qword KERNEL_CS
    push rax
    retfq
.reload_cs:
    ret

; void cpu_switch_stack(void *stack_top, void (*entry)(void))   -- never returns
global cpu_switch_stack
cpu_switch_stack:
    mov rsp, rcx
    and rsp, -16
    sub rsp, 32                     ; shadow space for entry()
    call rdx
.halt:
    cli
    hlt
    jmp .halt

; -----------------------------------------------------------------------------
;  Interrupt entry stubs for vectors 0-47 (CPU exceptions 0-31, IRQs 32-47).
;  Each stub pushes an error code (a dummy 0 where the CPU doesn't push one)
;  and its vector number, then jumps to isr_common.
; -----------------------------------------------------------------------------
%macro ISR 1
isr_%1:
%if %1 != 8 && %1 != 10 && %1 != 11 && %1 != 12 && %1 != 13 && %1 != 14 && %1 != 17 && %1 != 21 && %1 != 29 && %1 != 30
    push qword 0                    ; dummy error code
%endif
    push qword %1                   ; vector
    jmp isr_common
%endmacro

%assign i 0
%rep 48
    ISR i
%assign i i + 1
%endrep

; Stack on entry to isr_common (low -> high):
;   vector, error code, RIP, CS, RFLAGS, RSP, SS
; After the pushes below it matches interrupt_frame_t in interrupts.h.
extern interrupt_dispatch
isr_common:
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15

    ; xmm0-5 are caller-saved in the MS x64 ABI, so the C handler may clobber
    ; them; the interrupted code expects them intact. (xmm6-15 are callee-saved.)
    sub rsp, 96
    movdqu [rsp + 0],  xmm0
    movdqu [rsp + 16], xmm1
    movdqu [rsp + 32], xmm2
    movdqu [rsp + 48], xmm3
    movdqu [rsp + 64], xmm4
    movdqu [rsp + 80], xmm5

    cld
    mov rbx, rsp                    ; rbx is callee-saved: survives the call
    lea rcx, [rsp + 96]             ; arg 1: interrupt_frame_t *
    and rsp, -16
    sub rsp, 32                     ; shadow space
    call interrupt_dispatch
    mov rsp, rbx

    movdqu xmm0, [rsp + 0]
    movdqu xmm1, [rsp + 16]
    movdqu xmm2, [rsp + 32]
    movdqu xmm3, [rsp + 48]
    movdqu xmm4, [rsp + 64]
    movdqu xmm5, [rsp + 80]
    add rsp, 96

    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax
    add rsp, 16                     ; drop vector and error code
    iretq

; Addresses of the 48 stubs, used by idt_init().
section .rdata
align 8
global isr_stub_table
isr_stub_table:
%assign i 0
%rep 48
    dq isr_ %+ i
%assign i i + 1
%endrep
