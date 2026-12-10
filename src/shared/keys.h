/*
 * Key codes, shared by the PS/2 keyboard, USBKBD.KXT and programs (sdk/sixtyfour.h):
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
    KEY_PAGE_UP,
    KEY_PAGE_DOWN,
    KEY_INSERT,
    KEY_F1, /* KEY_F1 + n - 1 for Fn, up to KEY_F12 */
    KEY_F12 = KEY_F1 + 11,
};

/* CTRL with a letter: KEY_CTRL('S') for CTRL+S. These are codes of their own,
 * not ASCII 1-26, so CTRL+H, CTRL+I and CTRL+M are not BACKSPACE, TAB and
 * RETURN. KEY_CTRL(c) - KEY_CTRL_BASE is the letter's place, 1 to 26. */
#define KEY_CTRL_BASE    0x200
#define KEY_CTRL(letter) (KEY_CTRL_BASE + ((letter) & 0x1F))
#define KEY_IS_CTRL(key) ((key) > KEY_CTRL_BASE && (key) <= KEY_CTRL_BASE + 26)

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
 * What a key gives with Alt held, with Ctrl or without: F1 to F12 and the
 * cursor keys left and right choose a screen, as on Linux.
 *
 * @param key  the key
 * @return     its KEY_SCREEN code; any other key as it is
 */
static inline int keys_alt(int key) {
    if (key >= KEY_F1 && key <= KEY_F12) {
        return KEY_SCREEN(key - KEY_F1 + 1);
    }
    if (key == KEY_LEFT) {
        return KEY_SCREEN_BEFORE;
    }
    return key == KEY_RIGHT ? KEY_SCREEN_AFTER : key;
}

#endif
