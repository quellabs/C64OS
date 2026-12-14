#include "drivers/ps2kbd.h"
#include "arch/x86_64/cpu.h"
#include "arch/x86_64/interrupts.h"
#include "drivers/keyboard.h"

#define PS2_DATA    0x60
#define PS2_STATUS  0x64 /* read */
#define PS2_COMMAND 0x64 /* write */

#define STATUS_OUTPUT_FULL 0x01
#define STATUS_INPUT_FULL  0x02

#define CFG_PORT1_IRQ       0x01
#define CFG_PORT2_IRQ       0x02
#define CFG_PORT1_CLOCK_OFF 0x10
#define CFG_TRANSLATE       0x40 /* controller translates to scancode set 1 */

/* Scancode set 1 -> ASCII, US layout, codes 0x00-0x39 (0 = no character),
 * one keyboard row per line. */
// clang-format off
static const char keymap_normal[] =
    "\0\x1b" "1234567890-=\b\t"
    "qwertyuiop[]\r\0"
    "asdfghjkl;'`\0\\"
    "zxcvbnm,./\0*\0 ";
static const char keymap_shift[] =
    "\0\x1b" "!@#$%^&*()_+\b\t"
    "QWERTYUIOP{}\r\0"
    "ASDFGHJKL:\"~\0|"
    "ZXCVBNM<>?\0*\0 ";
// clang-format on

#define SC_ESC      0x01
#define SC_CTRL     0x1D /* left Ctrl; E0 1D is the right one */
#define SC_LSHIFT   0x2A
#define SC_RSHIFT   0x36
#define SC_ALT      0x38 /* left Alt; E0 38 is the right one */
#define SC_CAPSLOCK 0x3A
#define SC_F1       0x3B /* F1-F10 are 0x3B-0x44 */
#define SC_F10      0x44
#define SC_F11      0x57
#define SC_F12      0x58
#define SC_RELEASE  0x80
#define SC_PADMINUS 0x4A /* counts as the other minus (note_key) */
#define SC_MINUS    0x0C

static bool shift_left, shift_right, caps_lock;
static bool ctrl_left, ctrl_right;
static bool alt_left, alt_right;
static bool extended;   /* previous byte was the 0xE0 prefix */
static int  skip_bytes; /* remaining bytes of a Pause (0xE1) sequence */

/* The keys that are down, without and with the 0xE0 prefix: the keyboard
 * sends a held key's scancode again and again. */
static bool down[2][SC_RELEASE];

/**
 * Waits until the controller can accept a byte (its input buffer is empty).
 *
 * @return  false if it did not become ready in time
 */
static bool wait_input_empty(void) {
    for (int i = 0; i < 100000; i++) {
        if (!(inb(PS2_STATUS) & STATUS_INPUT_FULL)) {
            return true;
        }
    }
    return false;
}

/**
 * Waits until the controller has a byte for us (its output buffer is full).
 *
 * @return  false if no byte arrived in time
 */
static bool wait_output_full(void) {
    for (int i = 0; i < 100000; i++) {
        if (inb(PS2_STATUS) & STATUS_OUTPUT_FULL) {
            return true;
        }
    }
    return false;
}

/**
 * Sends a command to the i8042 controller itself.
 *
 * @param cmd  the command byte (written to port 0x64)
 */
static void controller_command(uint8_t cmd) {
    wait_input_empty();
    outb(PS2_COMMAND, cmd);
}

/**
 * Sends a data byte: the argument of a controller command, or a command for
 * the keyboard.
 *
 * @param value  the byte (written to port 0x60)
 */
static void controller_write(uint8_t value) {
    wait_input_empty();
    outb(PS2_DATA, value);
}

/**
 * Translates the second byte of an 0xE0-prefixed scancode.
 *
 * @param code  the scancode without its release bit
 * @return      a KEY_* code or character, or KEY_NONE for keys we ignore
 */
static int extended_key(uint8_t code) {
    switch (code) {
    case 0x48:
        return KEY_UP;
    case 0x50:
        return KEY_DOWN;
    case 0x4B:
        return KEY_LEFT;
    case 0x4D:
        return KEY_RIGHT;
    case 0x47:
        return KEY_HOME;
    case 0x4F:
        return KEY_END;
    case 0x53:
        return KEY_DELETE;
    case 0x49:
        return KEY_PAGE_UP;
    case 0x51:
        return KEY_PAGE_DOWN;
    case 0x52:
        return KEY_INSERT;
    case 0x1C:
        return KEY_RETURN; /* keypad Enter */
    case 0x35:
        return '/'; /* keypad / */
    default:
        return KEY_NONE; /* right Ctrl/Alt, fake shifts, ... */
    }
}

/**
 * Deals with the bytes that are not keys themselves: the 0xE0 prefix, the
 * Pause sequence, and the keyboard's replies.
 *
 * @param sc  a scancode-set-1 byte
 * @return    true if the byte was one of those and is dealt with
 */
static bool handle_special_byte(uint8_t sc) {
    /* Pause sends E1 1D 45 E1 9D C5 and has no release: skip all of it. */
    if (skip_bytes > 0) {
        skip_bytes--;
        return true;
    }
    if (sc == 0xE1) {
        skip_bytes = 5;
        return true;
    }

    if (sc == 0xE0) {
        extended = true;
        return true;
    }

    /* Keyboard replies, not keys: ACK, resend, errors. (0xAA, the self-test
     * reply, is deliberately not here: it is also the left-Shift release
     * code, and we never reset the keyboard.) */
    if (sc == 0xFA || sc == 0xFE || sc == 0x00 || sc == 0xFF) {
        extended = false;
        return true;
    }
    return false;
}

/**
 * Puts a key in the key buffer, as SHIFT, and ALT held without CTRL,
 * change it (keys_modified).
 *
 * @param key  an ASCII character or KEY_* code; KEY_NONE is ignored
 */
static void push(int key) {
    bool shift = shift_left || shift_right;
    bool alt   = (alt_left || alt_right) && !ctrl_left && !ctrl_right;
    if (key != KEY_NONE) {
        keyboard_push(keys_modified(key, shift, alt));
    }
}

/**
 * Deals with the second byte of an 0xE0 pair: cursor keys and the like, and
 * the right Ctrl and Alt.
 *
 * @param code      the scancode without its release bit
 * @param released  whether the key was released
 */
static void handle_extended(uint8_t code, bool released) {
    if (code == SC_CTRL) {
        ctrl_right = !released;
    } else if (code == SC_ALT) {
        alt_right = !released;
    } else if (!released) {
        push(extended_key(code));
    }
}

/**
 * Whether an 0xE0 pair's second byte is one of the keys FreeBASIC's
 * MULTIKEY knows (fbgfx.bi): the ones that share their scancode with a
 * plain key that means the same, and the Windows keys. Not the fake Shifts
 * around them, nor Print Screen.
 *
 * @param code  the scancode without its release bit
 * @return      true if it is
 */
static bool extended_held(uint8_t code) {
    return code == 0x1C || code == SC_CTRL || code == 0x35 || code == SC_ALT
           || (code >= 0x47 && code <= 0x53) || (code >= 0x5B && code <= 0x5D);
}

/**
 * Tells the KERNAL which keys are down (keyboard_hold).
 *
 * @param code      the scancode without its release bit
 * @param prefixed  whether 0xE0 came before it
 * @param released  whether the key was released
 */
static void note_key(uint8_t code, bool prefixed, bool released) {
    if (down[prefixed][code] == !released || (prefixed && !extended_held(code))) {
        return;
    }
    down[prefixed][code] = !released;
    keyboard_hold(code == SC_PADMINUS ? SC_MINUS : code, !released);
}

/**
 * Keeps track of Shift, Ctrl, Alt and Caps Lock.
 *
 * @param code      the scancode without its release bit
 * @param released  whether the key was released
 * @return          true if the key was Shift, Ctrl, Alt or Caps Lock
 */
static bool track_modifier(uint8_t code, bool released) {
    switch (code) {
    case SC_LSHIFT:
        shift_left = !released;
        return true;
    case SC_RSHIFT:
        shift_right = !released;
        return true;
    case SC_CTRL:
        ctrl_left = !released;
        return true;
    case SC_ALT:
        alt_left = !released;
        return true;
    case SC_CAPSLOCK:
        if (!released) {
            caps_lock = !caps_lock;
        }
        return true;
    default:
        return false;
    }
}

/**
 * The key a character key gives with the current Shift, Ctrl and Caps Lock
 * state. Caps Lock only affects letters, and Shift undoes it; Ctrl with a
 * letter gives a KEY_CTRL code.
 *
 * @param code  the scancode, below sizeof keymap_normal - 1
 * @return      the character or KEY_CTRL code, or KEY_NONE if the key has none
 */
static int key_character(uint8_t code) {
    bool shift = shift_left || shift_right;
    char c     = keymap_normal[code];
    if (c >= 'a' && c <= 'z') {
        if (ctrl_left || ctrl_right) {
            return KEY_CTRL(c);
        }
        shift = caps_lock ? !shift : shift;
    }

    c = shift ? keymap_shift[code] : c;
    return c ? (unsigned char)c : KEY_NONE;
}

/**
 * The function key a plain scancode stands for.
 *
 * @param code  the scancode, without the release bit
 * @return      KEY_F1 to KEY_F12, or KEY_NONE if it is no function key
 */
static int function_key(uint8_t code) {
    if (code >= SC_F1 && code <= SC_F10) {
        return KEY_F1 + (code - SC_F1);
    }
    if (code == SC_F11 || code == SC_F12) {
        return KEY_F1 + 10 + (code - SC_F11);
    }
    return KEY_NONE;
}

/**
 * Processes one byte from the keyboard: tracks Shift, Ctrl, Alt, Caps Lock and prefix
 * bytes, and pushes a key into the key buffer for each key press.
 *
 * @param sc  a scancode-set-1 byte
 */
static void handle_scancode(uint8_t sc) {
    if (handle_special_byte(sc)) {
        return;
    }
    bool    released = sc & SC_RELEASE;
    uint8_t code     = sc & ~SC_RELEASE;
    note_key(code, extended, released);

    if (extended) {
        extended = false;
        handle_extended(code, released);
        return;
    }

    /* A plain key: only presses count. The keypad and others above the map
     * are not mapped yet, apart from the function keys. */
    if (track_modifier(code, released) || released) {
        return;
    }
    if (code == SC_ESC) {
        push(ctrl_left || ctrl_right ? KEY_STOP : KEY_CLEAR);
    } else if (function_key(code) != KEY_NONE) {
        push(function_key(code));
    } else if (code < sizeof keymap_normal - 1) {
        push(key_character(code));
    }
}

/**
 * IRQ 1 handler: reads every byte the controller has waiting.
 */
static void ps2kbd_irq(void) {
    /* One byte per IRQ; drain anything else that is waiting too. */
    while (inb(PS2_STATUS) & STATUS_OUTPUT_FULL) {
        handle_scancode(inb(PS2_DATA));
    }
}

/**
 * Rewrites the controller's configuration byte: keyboard interrupts and
 * translation to scancode set 1 on, mouse interrupts off, keyboard clock on.
 *
 * @return  false if the controller did not answer
 */
static bool configure_controller(void) {
    controller_command(0x20); /* read configuration byte */
    if (!wait_output_full()) {
        return false;
    }

    uint8_t cfg = inb(PS2_DATA);
    cfg |= CFG_PORT1_IRQ | CFG_TRANSLATE;
    cfg &= ~(CFG_PORT2_IRQ | CFG_PORT1_CLOCK_OFF);
    controller_command(0x60); /* write configuration byte */
    controller_write(cfg);
    return true;
}

/**
 * Sets up the i8042 controller and the keyboard: interrupts on, scancode
 * translation to set 1 on, mouse port off; installs the IRQ 1 handler.
 *
 * @return  false if no PS/2 controller was found
 */
bool ps2kbd_init(void) {
    /* Nothing decodes the port: no controller. */
    if (inb(PS2_STATUS) == 0xFF) {
        return false;
    }

    /* Both ports off while configuring, and no stale bytes left over. */
    controller_command(0xAD); /* disable port 1 (keyboard) */
    controller_command(0xA7); /* disable port 2 (mouse) */
    while (inb(PS2_STATUS) & STATUS_OUTPUT_FULL) {
        inb(PS2_DATA);
    }
    if (!configure_controller()) {
        return false;
    }

    /* The keyboard back on, scanning (its ACK is ignored). */
    controller_command(0xAE); /* enable port 1 */
    controller_write(0xF4);   /* keyboard: enable scanning */
    irq_install(1, ps2kbd_irq);
    return true;
}
