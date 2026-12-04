/*
 * Memory commands for the READY. prompt: PEEK and PEEK32 show a byte or a
 * 32-bit value, POKE and POKE32 change one. Addresses are decimal, or hex
 * after $ or &H, and must lie in RAM of the public memory map that programs
 * may use: the BASIC area and screen memory. Anything else, the kernel's own
 * memory included, is ?ILLEGAL QUANTITY ERROR.
 */
#ifndef SIXTYFOUR_MEMORY_COMMANDS_H
#define SIXTYFOUR_MEMORY_COMMANDS_H

void cmd_peek(const char *args);

void cmd_peek32(const char *args);

void cmd_poke(const char *args);

void cmd_poke32(const char *args);

#endif
