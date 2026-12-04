/*
 * Start-up code linked into every program: the entry point calls main() and
 * ends the program with its return value.
 */
#include "sdk/sixtyfour.h"

int main(void);

/**
 * The program's entry point, where the kernel starts it.
 */
__attribute__((noreturn)) void _start(void) {
    k_exit(main());
}

/**
 * Called by GCC at the start of main() on Windows targets to run static
 * constructors; C programs have none.
 */
void __main(void) {
}
