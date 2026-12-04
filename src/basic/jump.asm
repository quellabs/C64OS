; Non-local jumps for BASIC (see jump.h), in the Microsoft x64 calling
; convention: the first argument in rcx, the second in rdx.
;
; basic_jump_t layout, 8 bytes per slot:
;   0 rbx   1 rbp   2 rdi   3 rsi   4 r12   5 r13   6 r14   7 r15
;   8 rsp (as the caller sees it after the call returns)
;   9 return address
;   10-29 xmm6-xmm15, 16 bytes each

bits 64
default rel
section .text

global basic_setjmp
global basic_longjmp

; int basic_setjmp(basic_jump_t *jump): saves the registers, returns 0.
basic_setjmp:
    mov [rcx + 0*8], rbx
    mov [rcx + 1*8], rbp
    mov [rcx + 2*8], rdi
    mov [rcx + 3*8], rsi
    mov [rcx + 4*8], r12
    mov [rcx + 5*8], r13
    mov [rcx + 6*8], r14
    mov [rcx + 7*8], r15
    lea rax, [rsp + 8]              ; the stack pointer once we have returned
    mov [rcx + 8*8], rax
    mov rax, [rsp]                  ; where to return to
    mov [rcx + 9*8], rax
    movdqu [rcx + 80],  xmm6
    movdqu [rcx + 96],  xmm7
    movdqu [rcx + 112], xmm8
    movdqu [rcx + 128], xmm9
    movdqu [rcx + 144], xmm10
    movdqu [rcx + 160], xmm11
    movdqu [rcx + 176], xmm12
    movdqu [rcx + 192], xmm13
    movdqu [rcx + 208], xmm14
    movdqu [rcx + 224], xmm15
    xor eax, eax
    ret

; void basic_longjmp(basic_jump_t *jump, int value): puts the registers back
; and returns from basic_setjmp again, with value (1 if value is 0).
basic_longjmp:
    movdqu xmm6,  [rcx + 80]
    movdqu xmm7,  [rcx + 96]
    movdqu xmm8,  [rcx + 112]
    movdqu xmm9,  [rcx + 128]
    movdqu xmm10, [rcx + 144]
    movdqu xmm11, [rcx + 160]
    movdqu xmm12, [rcx + 176]
    movdqu xmm13, [rcx + 192]
    movdqu xmm14, [rcx + 208]
    movdqu xmm15, [rcx + 224]
    mov rbx, [rcx + 0*8]
    mov rbp, [rcx + 1*8]
    mov rdi, [rcx + 2*8]
    mov rsi, [rcx + 3*8]
    mov r12, [rcx + 4*8]
    mov r13, [rcx + 5*8]
    mov r14, [rcx + 6*8]
    mov r15, [rcx + 7*8]
    mov rsp, [rcx + 8*8]
    mov eax, edx
    test eax, eax
    jnz .value
    mov eax, 1                      ; setjmp must not seem to return 0 twice
.value:
    jmp [rcx + 9*8]
