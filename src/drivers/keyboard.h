/*
 * Keyboard: a key buffer shared by all keyboard drivers.
 * Drivers (currently PS/2, see ps2kbd.c) translate their scancodes and call
 * keyboard_push() from their interrupt handler; the rest of the system reads
 * ASCII for printable keys and KEY_* codes (shared/keys.h) for the others.
 */
#ifndef SIXTYFOUR_KEYBOARD_H
#define SIXTYFOUR_KEYBOARD_H

#include <stdint.h>
#include "shared/keys.h"

void keyboard_push(int key);
int  keyboard_trygetkey(void);

#endif
