#include "drivers/ps2kbd.h"
#include "arch/x86_64/cpu.h"
#include "arch/x86_64/interrupts.h"
#include "drivers/keyboard.h"

#define PS2_DATA      0x60
#define PS2_STATUS    0x64      /* read */
#define PS2_COMMAND   0x64      /* write */

#define STATUS_OUTPUT_FULL  0x01
#define STATUS_INPUT_FULL   0x02

#define CFG_PORT1_IRQ       0x01
#define CFG_PORT2_IRQ       0x02
#define CFG_PORT1_CLOCK_OFF 0x10
#define CFG_TRANSLATE       0x40    /* controller translates to scancode set 1 */

/* Scancode set 1 -> ASCII, US layout, codes 0x00-0x39 (0 = no character). */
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

#define SC_ESC        0x01
#define SC_LSHIFT     0x2A
#define SC_RSHIFT     0x36
#define SC_CAPSLOCK   0x3A
#define SC_RELEASE    0x80

static bool shift_left, shift_right, caps_lock;
static bool extended;           /* previous byte was the 0xE0 prefix */
static int  skip_bytes;         /* remaining bytes of a Pause (0xE1) sequence */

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
    case 0x48: return KEY_UP;
    case 0x50: return KEY_DOWN;
    case 0x4B: return KEY_LEFT;
    case 0x4D: return KEY_RIGHT;
    case 0x47: return KEY_HOME;
    case 0x4F: return KEY_END;
    case 0x53: return KEY_DELETE;
    case 0x1C: return KEY_RETURN;   /* keypad Enter */
    case 0x35: return '/';          /* keypad / */
    default:   return KEY_NONE;     /* right Ctrl/Alt, fake shifts, ... */
    }
}

/**
 * Processes one byte from the keyboard: tracks Shift, Caps Lock and prefix
 * bytes, and pushes a key into the key buffer for each key press.
 *
 * @param sc  a scancode-set-1 byte
 */
static void handle_scancode(uint8_t sc) {
    if (skip_bytes > 0) {
        skip_bytes--;
        return;
    }
    if (sc == 0xE1) {             /* Pause: E1 1D 45 E1 9D C5 */
        skip_bytes = 5;
        return;
    }
    if (sc == 0xE0) {
        extended = true;
        return;
    }
    /* Keyboard replies, not keys: ACK, resend, errors. (0xAA, the self-test
     * reply, is deliberately not here: it is also the left-Shift release code,
     * and we never reset the keyboard.) */
    if (sc == 0xFA || sc == 0xFE || sc == 0x00 || sc == 0xFF) {
        extended = false;
        return;
    }

    bool    released = sc & SC_RELEASE;
    uint8_t code     = sc & ~SC_RELEASE;

    if (extended) {
        extended = false;
        if (!released) {
            int key = extended_key(code);
            if (key != KEY_NONE) {
                keyboard_push(key);
            }
        }
        return;
    }

    switch (code) {
    case SC_LSHIFT: shift_left  = !released; return;
    case SC_RSHIFT: shift_right = !released; return;
    case SC_CAPSLOCK:
        if (!released) {
            caps_lock = !caps_lock;
        }
        return;
    }
    if (released) {
        return;
    }
    if (code == SC_ESC) {
        keyboard_push(KEY_CLEAR);
        return;
    }
    if (code >= sizeof keymap_normal - 1) {
        return;     /* F-keys, keypad, ... not mapped yet */
    }

    bool shift = shift_left || shift_right;
    char c     = keymap_normal[code];
    if (c >= 'a' && c <= 'z' && caps_lock) {
        shift = !shift;
    }
    if (shift) {
        c = keymap_shift[code];
    }
    if (c) {
        keyboard_push((unsigned char)c);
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
 * Sets up the i8042 controller and the keyboard: interrupts on, scancode
 * translation to set 1 on, mouse port off; installs the IRQ 1 handler.
 *
 * @return  false if no PS/2 controller was found
 */
bool ps2kbd_init(void) {
    if (inb(PS2_STATUS) == 0xFF) {
        return false;               /* nothing decodes the port: no controller */
    }

    controller_command(0xAD);       /* disable port 1 (keyboard) */
    controller_command(0xA7);       /* disable port 2 (mouse) */
    while (inb(PS2_STATUS) & STATUS_OUTPUT_FULL) {
        inb(PS2_DATA);              /* flush stale bytes */
    }

    controller_command(0x20);       /* read configuration byte */
    if (!wait_output_full()) {
        return false;
    }
    uint8_t cfg = inb(PS2_DATA);
    cfg |= CFG_PORT1_IRQ | CFG_TRANSLATE;
    cfg &= ~(CFG_PORT2_IRQ | CFG_PORT1_CLOCK_OFF);
    controller_command(0x60);       /* write configuration byte */
    controller_write(cfg);

    controller_command(0xAE);       /* enable port 1 */
    controller_write(0xF4);         /* keyboard: enable scanning (its ACK is ignored) */

    irq_install(1, ps2kbd_irq);
    return true;
}
