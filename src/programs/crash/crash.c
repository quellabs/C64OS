/*
 * CRASH.PRG: shows that a program cannot harm the kernel. It tries to read
 * kernel memory, which ring 3 may not touch; SIXTYFOUR OS ends the program with
 * ?ILLEGAL ADDRESS ERROR and carries on.
 */
#include "sdk/sixtyfour.h"

#define KERNEL_IMAGE 0xFFFFFFFF80000000ULL /* where the KERNAL is loaded */

/**
 * Reads from the kernel's image; never gets past that.
 *
 * @return  never returns normally
 */
int main(void) {
    k_puts("READING KERNEL MEMORY...\n");
    volatile const uint8_t *kernel = (volatile const uint8_t *)(uintptr_t)KERNEL_IMAGE;
    uint8_t                 byte   = *kernel;
    k_puts("THIS LINE SHOULD NEVER APPEAR\n");
    return byte;
}
