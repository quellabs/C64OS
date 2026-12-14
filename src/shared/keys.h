/*
 * Key codes, shared by the PS/2 keyboard, USBKBD.KXT and programs (sdk/sixtyfour.h):
 * printable keys are their ASCII code, the others these values.
 */
#ifndef SIXTYFOUR_SHARED_KEYS_H
#define SIXTYFOUR_SHARED_KEYS_H

#include <stdbool.h>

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
    KEY_PAGE_UP,
    KEY_PAGE_DOWN,
    KEY_INSERT,
    KEY_F1, /* KEY_F1 + n - 1 for Fn, up to KEY_F12 */
    KEY_F12 = KEY_F1 + 11,
    KEY_SHIFT_TAB, /* SHIFT+TAB: back through a dialog */
};

/* CTRL with a letter: KEY_CTRL('S') for CTRL+S. These are codes of their own,
 * not ASCII 1-26, so CTRL+H, CTRL+I and CTRL+M are not BACKSPACE, TAB and
 * RETURN. KEY_CTRL(c) - KEY_CTRL_BASE is the letter's place, 1 to 26. */
#define KEY_CTRL_BASE    0x200
#define KEY_CTRL(letter) (KEY_CTRL_BASE + ((letter) & 0x1F))
#define KEY_IS_CTRL(key) ((key) > KEY_CTRL_BASE && (key) <= KEY_CTRL_BASE + 26)

/* ALT with a letter or digit: KEY_ALT('X') for ALT+X, KEY_ALT('1') for
 * ALT+1. Letters are always upper case. */
#define KEY_ALT_BASE 0x400
#define KEY_ALT(c)   (KEY_ALT_BASE + (c))
#define KEY_IS_ALT(key)                               \
    (((key) >= KEY_ALT('0') && (key) <= KEY_ALT('9')) \
     || ((key) >= KEY_ALT('A') && (key) <= KEY_ALT('Z')))

/* SHIFT with a cursor key (the arrows, HOME, END, PAGE UP, PAGE DOWN):
 * KEY_SHIFT(KEY_LEFT) for SHIFT+LEFT, to select text. KEY_UNSHIFTED gives
 * the key without SHIFT, for whoever does not select. */
#define KEY_SHIFT_FLAG     0x800
#define KEY_SHIFT(key)     ((key) | KEY_SHIFT_FLAG)
#define KEY_UNSHIFTED(key) ((key) & ~KEY_SHIFT_FLAG)

/* The keys that choose the screen on the monitor: KEY_SCREEN(1) to
 * KEY_SCREEN(12), and the screen before and after. Keyboard drivers push
 * them as other keys (keys_alt), but the KERNAL takes them: no program gets
 * them. */
#define KEY_SCREEN_BASE    0x300
#define KEY_SCREENS        12
#define KEY_SCREEN(n)      (KEY_SCREEN_BASE + (n))
#define KEY_SCREEN_BEFORE  (KEY_SCREEN_BASE + KEY_SCREENS + 1)
#define KEY_SCREEN_AFTER   (KEY_SCREEN_BASE + KEY_SCREENS + 2)
#define KEY_IS_SCREEN(key) ((key) > KEY_SCREEN_BASE && (key) <= KEY_SCREEN_AFTER)

/**
 * Whether a key is one of the cursor keys SHIFT selects with.
 *
 * @param key  the key
 * @return     true for the arrows, HOME, END, PAGE UP and PAGE DOWN
 */
static inline bool keys_is_cursor(int key) {
    return (key >= KEY_UP && key <= KEY_END) || key == KEY_PAGE_UP || key == KEY_PAGE_DOWN;
}

/**
 * A key without SHIFT, for whoever does not select: SHIFT with a cursor key
 * becomes the cursor key; any other key stays as it is.
 *
 * @param key  the key
 * @return     the key without SHIFT
 */
static inline int keys_without_shift(int key) {
    return key >= 0 && keys_is_cursor(KEY_UNSHIFTED(key)) ? KEY_UNSHIFTED(key) : key;
}

/**
 * What a key gives with ALT held (and not CTRL): F1 to F12 and the cursor
 * keys left and right choose a screen, as on Linux; a letter or digit is
 * its KEY_ALT code.
 *
 * @param key  the key, as SHIFT and Caps Lock make it
 * @return     its KEY_SCREEN or KEY_ALT code; any other key as it is
 */
static inline int keys_alt(int key) {
    if (key >= KEY_F1 && key <= KEY_F12) {
        return KEY_SCREEN(key - KEY_F1 + 1);
    }
    if (key == KEY_LEFT || key == KEY_RIGHT) {
        return key == KEY_LEFT ? KEY_SCREEN_BEFORE : KEY_SCREEN_AFTER;
    }
    if (key >= 'a' && key <= 'z') {
        return KEY_ALT(key - 'a' + 'A');
    }
    return (key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9') ? KEY_ALT(key) : key;
}

/**
 * The code a keyboard driver pushes for a key with the modifiers held.
 *
 * @param key    the key, as SHIFT, Caps Lock and CTRL make it
 * @param shift  SHIFT is held
 * @param alt    ALT is held and CTRL is not
 * @return       its code: KEY_SCREEN, KEY_ALT, KEY_SHIFT_TAB, KEY_SHIFT(...)
 *               or the key as it is
 */
static inline int keys_modified(int key, bool shift, bool alt) {
    if (alt) {
        return keys_alt(key);
    }
    if (shift && key == KEY_TAB) {
        return KEY_SHIFT_TAB;
    }
    return shift && keys_is_cursor(key) ? KEY_SHIFT(key) : key;
}

#endif
