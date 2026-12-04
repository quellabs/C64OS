/* Fatal errors: show a red panic screen and halt the machine. */
#ifndef SIXTYFOUR_PANIC_H
#define SIXTYFOUR_PANIC_H

#include "arch/x86_64/interrupts.h"

__attribute__((noreturn)) void panic(const char *message);
__attribute__((noreturn)) void panic_exception(const interrupt_frame_t *frame);

#endif
