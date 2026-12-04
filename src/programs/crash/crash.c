/*
 * CRASH.PRG: shows that a program cannot harm the system. It asks which of
 * three forbidden things to try:
 *
 *   1  read kernel memory              ?ILLEGAL ADDRESS ERROR
 *   2  run a privileged instruction    ?PROTECTION ERROR
 *   3  write into BASIC's memory       ?ILLEGAL ADDRESS ERROR
 *
 * Each ends the program with a C64-style error; SIXTYFOUR OS and BASIC carry
 * on. A crash ends a program, so one run can show only one of them.
 */
#include "sdk/sixtyfour.h"

#define KERNEL_IMAGE 0xFFFFFFFF80000000ULL /* where the KERNAL is loaded */
#define BASIC_AREA   0x01000000ULL         /* BASIC's working memory (docs/memory-map.md) */

/**
 * Reads from the kernel's image, which ring 3 may not touch.
 *
 * @return  the byte read (never gets that far)
 */
static int read_kernel(void) {
    k_puts("READING KERNEL MEMORY...\n");
    volatile const uint8_t *kernel = (volatile const uint8_t *)(uintptr_t)KERNEL_IMAGE;
    return *kernel;
}

/**
 * Runs HLT, which only ring 0 may run: it would stop the processor.
 */
static void privileged_instruction(void) {
    k_puts("RUNNING HLT, A PRIVILEGED INSTRUCTION...\n");
    __asm__ volatile("hlt");
}

/**
 * Writes over the start of the BASIC area, where BASIC keeps the names and
 * types of the prompt's variables. BASIC's memory and its "ROM" are shut off
 * from ring 3 while a program runs.
 */
static void write_basic(void) {
    k_puts("WRITING INTO BASIC...\n");
    volatile uint8_t *basic = (volatile uint8_t *)(uintptr_t)BASIC_AREA;
    *basic                  = 0xCC;
}

/**
 * Asks which test to run and runs it.
 *
 * @return  1 if the test did not crash, as it should have; 0 if no test
 *          was chosen
 */
int main(void) {
    k_puts("1 READ KERNEL MEMORY\n");
    k_puts("2 RUN A PRIVILEGED INSTRUCTION\n");
    k_puts("3 WRITE INTO BASIC\n");
    k_puts("WHICH (1-3)? ");
    int key = k_getkey();
    k_putchar(key >= 0x20 && key < 0x7F ? key : ' ');
    k_putchar('\n');

    /* Each test should end the program; getting past it is a failure. */
    if (key == '1') {
        read_kernel();
    } else if (key == '2') {
        privileged_instruction();
    } else if (key == '3') {
        write_basic();
    } else {
        return 0;
    }
    k_puts("THIS LINE SHOULD NEVER APPEAR\n");
    return 1;
}
