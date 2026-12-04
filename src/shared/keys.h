/*
 * Key codes, shared by the keyboard drivers and programs (sdk/sixtyfour.h):
 * printable keys are their ASCII code, the others these values.
 */
#ifndef SIXTYFOUR_SHARED_KEYS_H
#define SIXTYFOUR_SHARED_KEYS_H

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
    KEY_CLEAR, /* ESC */
    KEY_STOP,  /* CTRL+ESC: the C64's RUN/STOP; ends a running .PRG */
};

#endif
