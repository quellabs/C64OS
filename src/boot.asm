; =============================================================================
;  C64OS - UEFI entry point (x86-64)
;
;  The firmware calls efi_main with the Microsoft x64 calling convention:
;      rcx = EFI_HANDLE        ImageHandle
;      rdx = EFI_SYSTEM_TABLE *SystemTable
;  We pass both straight on to the C kernel, and hand its EFI_STATUS back to
;  the firmware if it ever returns (so the boot manager can try the next entry).
;
;  Assembled as a COFF object (nasm -f win64) and linked with the C code; the
;  linker writes the PE/UEFI headers.
; =============================================================================

bits 64
default rel

section .text

global efi_main
extern kernel_main

efi_main:
    cld                             ; C code assumes the direction flag is clear
    sub rsp, 40                     ; 32-byte shadow space; rsp becomes 16-byte aligned
    call kernel_main                ; rcx, rdx are passed through unchanged
    add rsp, 40
    ret                             ; rax = EFI_STATUS from kernel_main
