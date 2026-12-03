#ifndef C64OS_KERNEL_H
#define C64OS_KERNEL_H

#include <stdint.h>
#include "drivers/video/video.h"

#define C64OS_VERSION "0.3"

/* What the boot stage (boot/efi_boot.c) hands over to the kernel. */
typedef struct {
    framebuffer_t framebuffer;
    uint64_t      free_memory;  /* bytes of RAM available to the OS after ExitBootServices */
} boot_info_t;

extern boot_info_t boot_info;

/* Kernel entry after leaving UEFI: runs on the kernel stack, never returns. */
__attribute__((noreturn)) void kernel_start(void);

#endif
