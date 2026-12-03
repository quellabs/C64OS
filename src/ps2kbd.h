/* PS/2 keyboard driver: i8042 controller, IRQ 1, scancode set 1, US layout. */
#ifndef C64OS_PS2KBD_H
#define C64OS_PS2KBD_H

#include <stdbool.h>

bool ps2kbd_init(void);     /* false if no PS/2 controller was found */

#endif
