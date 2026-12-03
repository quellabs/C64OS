/*
 * Keyboard: a key buffer shared by all keyboard drivers.
 * Drivers (currently PS/2, see ps2kbd.c) translate their scancodes and call
 * keyboard_push() from their interrupt handler; the rest of the system reads
 * ASCII for printable keys and KEY_* codes for the others.
 */
#ifndef C64OS_KEYBOARD_H
#define C64OS_KEYBOARD_H

#include <stdint.h>

enum {
    KEY_NONE      = -1,
    KEY_BACKSPACE = 0x08,
    KEY_TAB       = 0x09,
    KEY_RETURN    = 0x0D,
    KEY_UP        = 0x100,
    KEY_DOWN,
    KEY_LEFT,
    KEY_RIGHT,
    KEY_HOME,
    KEY_END,
    KEY_DELETE,
    KEY_CLEAR,          /* ESC */
};

void keyboard_push(int key);        /* for drivers; called in interrupt context */
int  keyboard_trygetkey(void);      /* returns KEY_NONE if the buffer is empty */

#endif
