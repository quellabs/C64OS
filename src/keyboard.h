/*
 * Keyboard: returns ASCII for printable keys and KEY_* codes for the rest.
 * Phase 1 backend: UEFI Simple Text Input (works with PS/2 and USB keyboards
 * while boot services are active).
 */
#ifndef C64OS_KEYBOARD_H
#define C64OS_KEYBOARD_H

#include "efi.h"

enum {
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

void keyboard_init(EFI_SYSTEM_TABLE *st);
int  keyboard_getkey(void);     /* blocks until a key is pressed */

#endif
