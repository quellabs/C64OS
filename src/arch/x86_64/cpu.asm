; =============================================================================
;  SIXTYFOUR OS - CPU setup: GDT and interrupt entry stubs (x86-64)
;  All functions use the Microsoft x64 calling convention (like the C code).
; =============================================================================

bits 64
default rel

KERNEL_CS equ 0x08
KERNEL_DS equ 0x10
USER_DS   equ 0x18 | 3              ; selectors with requested privilege level 3
USER_CS   equ 0x20 | 3

; -----------------------------------------------------------------------------
;  Global Descriptor Table. In long mode segmentation is mostly ignored, but the
;  CPU still needs valid code and data segments for ring 0 and ring 3, and a
;  TSS. Kept in writable memory: the CPU sets the "accessed" bit when loading
;  a segment (pre-set here as well), and usermode_init fills in the TSS.
;  The order of the user segments is fixed by syscall/sysret (see STAR in
;  usermode.c): user data right below user code.
; -----------------------------------------------------------------------------
section .data
align 16
gdt:
    dq 0                            ; 0x00: null descriptor
    dq 0x00AF9B000000FFFF           ; 0x08: kernel code, 64-bit, ring 0
    dq 0x00CF93000000FFFF           ; 0x10: kernel data, ring 0
    dq 0x00CFF3000000FFFF           ; 0x18: user data, ring 3
    dq 0x00AFFB000000FFFF           ; 0x20: user code, 64-bit, ring 3
global gdt_tss
gdt_tss:
    dq 0, 0                         ; 0x28: TSS (16 bytes), set by usermode_init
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

; -----------------------------------------------------------------------------
;  Programs in ring 3.
;
;  usermode_enter saves the kernel's registers and stack position, then drops
;  to ring 3 at the program's entry point. While the program runs, the kernel
;  stack below that position is free: interrupts (through TSS.RSP0) and
;  system calls use it. usermode_return (from a system call or an exception
;  handler) restores the saved state, so usermode_enter returns. The previous
;  values are kept on the stack, so a program could start another one.
; -----------------------------------------------------------------------------
extern usermode_tss                 ; usermode.c; RSP0 is at offset 4
extern syscall_handler              ; usermode.c: the kernel's dispatcher

section .bss
alignb 8
kernel_resume_rsp: resq 1           ; where usermode_return goes back to
syscall_user_rsp:  resq 1           ; scratch: the program's RSP during syscall entry

section .text

; uint64_t usermode_enter(uint64_t entry, uint64_t stack)
global usermode_enter
usermode_enter:
    push rbx                        ; the callee-saved registers of the MS x64 ABI
    push rbp
    push rdi
    push rsi
    push r12
    push r13
    push r14
    push r15
    sub rsp, 168                    ; xmm6-15, keeping RSP 16-byte aligned
    movdqa [rsp + 0],   xmm6
    movdqa [rsp + 16],  xmm7
    movdqa [rsp + 32],  xmm8
    movdqa [rsp + 48],  xmm9
    movdqa [rsp + 64],  xmm10
    movdqa [rsp + 80],  xmm11
    movdqa [rsp + 96],  xmm12
    movdqa [rsp + 112], xmm13
    movdqa [rsp + 128], xmm14
    movdqa [rsp + 144], xmm15
    push qword [rel kernel_resume_rsp]
    push qword [rel usermode_tss + 4]
    mov [rel kernel_resume_rsp], rsp
    mov [rel usermode_tss + 4], rsp ; ring 3 -> ring 0 continues below here

    push qword USER_DS              ; SS
    push rdx                        ; RSP
    push qword 0x202                ; RFLAGS: interrupts on
    push qword USER_CS              ; CS
    push rcx                        ; RIP
    xor eax, eax                    ; leave no kernel values behind
    xor ebx, ebx
    xor ecx, ecx
    xor edx, edx
    xor esi, esi
    xor edi, edi
    xor ebp, ebp
    xor r8d, r8d
    xor r9d, r9d
    xor r10d, r10d
    xor r11d, r11d
    xor r12d, r12d
    xor r13d, r13d
    xor r14d, r14d
    xor r15d, r15d
    iretq

; void usermode_return(uint64_t value): makes usermode_enter return value.
global usermode_return
usermode_return:
    mov rsp, [rel kernel_resume_rsp]
    pop qword [rel usermode_tss + 4]
    pop qword [rel kernel_resume_rsp]
    movdqa xmm6,  [rsp + 0]
    movdqa xmm7,  [rsp + 16]
    movdqa xmm8,  [rsp + 32]
    movdqa xmm9,  [rsp + 48]
    movdqa xmm10, [rsp + 64]
    movdqa xmm11, [rsp + 80]
    movdqa xmm12, [rsp + 96]
    movdqa xmm13, [rsp + 112]
    movdqa xmm14, [rsp + 128]
    movdqa xmm15, [rsp + 144]
    add rsp, 168
    pop r15
    pop r14
    pop r13
    pop r12
    pop rsi
    pop rdi
    pop rbp
    pop rbx
    mov rax, rcx
    ret

;  Tasks: each has a kernel stack of its own. usermode_switch leaves on the
;  old task's stack all that must survive until it runs again: the registers
;  a function call keeps, the floating-point and SSE state (the program's:
;  the kernel's interrupt stubs save only xmm0-5), and the two variables
;  above, which belong to the task. Then it picks the same up from the new
;  task's stack. usermode_new_stack (usermode.c) writes one by hand, so the
;  layout must match its switch_frame_t. Call with interrupts off.

; void usermode_switch(uint64_t *save, uint64_t load)
global usermode_switch
usermode_switch:
    push rbx
    push rbp
    push rdi
    push rsi
    push r12
    push r13
    push r14
    push r15
    sub rsp, 520                    ; fxsave's 512 bytes, 16-byte aligned
    o64 fxsave [rsp]
    push qword [rel kernel_resume_rsp]
    push qword [rel usermode_tss + 4]
    mov [rcx], rsp

    mov rsp, rdx
    pop qword [rel usermode_tss + 4]
    pop qword [rel kernel_resume_rsp]
    o64 fxrstor [rsp]
    add rsp, 520
    pop r15
    pop r14
    pop r13
    pop r12
    pop rsi
    pop rdi
    pop rbp
    pop rbx
    ret

; Where a new task starts: usermode_switch returns here, with the function
; to run in rbx (usermode_new_stack). It must not return.
global usermode_task_entry
usermode_task_entry:
    sti
    sub rsp, 32                     ; shadow space
    call rbx
    ud2

; System call entry (LSTAR). The KERNAL jump table entries put the number in
; EAX and the arguments in R10, RDX, R8, R9. The CPU has put the program's RIP
; in RCX and RFLAGS in R11, and cleared IF (SFMASK); RSP is still the
; program's. Calls syscall_handler(number, a1, a2, a3, a4).
; The program's RIP is canonical (it just ran there), so sysret is safe.
global syscall_entry
syscall_entry:
    mov [rel syscall_user_rsp], rsp
    mov rsp, [rel usermode_tss + 4] ; the same kernel stack as interrupts
    push qword [rel syscall_user_rsp]
    push r11
    push rcx
    sti
    sub rsp, 40                     ; shadow space + 5th argument; aligned again
    mov [rsp + 32], r9
    mov r9, r8
    mov r8, rdx
    mov rdx, r10
    mov rcx, rax
    call [rel syscall_handler]
    add rsp, 40
    cli
    pop rcx
    pop r11
    pop rsp
    o64 sysret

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
