/* PS/2 keyboard driver: i8042 controller, IRQ 1, scancode set 1, US layout. */
#ifndef SIXTYFOUR_PS2KBD_H
#define SIXTYFOUR_PS2KBD_H

#include <stdbool.h>

bool ps2kbd_init(void);

#endif
