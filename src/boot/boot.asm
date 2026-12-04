; =============================================================================
;  SIXTYFOUR OS loader - UEFI entry point (x86-64)
;
;  The firmware calls efi_main with the Microsoft x64 calling convention:
;      rcx = EFI_HANDLE        ImageHandle
;      rdx = EFI_SYSTEM_TABLE *SystemTable
;  We pass both straight on to loader_main (loader.c), and hand its EFI_STATUS
;  back to the firmware if it returns: it only does so on an error, so the boot
;  manager can try the next entry.
;
;  Assembled as a COFF object (nasm -f win64) and linked with the C code; the
;  linker writes the PE/UEFI headers.
; =============================================================================

bits 64
default rel

section .text

global efi_main
extern loader_main

efi_main:
    cld                             ; C code assumes the direction flag is clear
    sub rsp, 40                     ; 32-byte shadow space; rsp becomes 16-byte aligned
    call loader_main                ; rcx, rdx are passed through unchanged
    add rsp, 40
    ret                             ; rax = EFI_STATUS from loader_main
