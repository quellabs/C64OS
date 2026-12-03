/* The start-up screen: version, memory, processor, screen and keyboard. */
#ifndef C64OS_BANNER_H
#define C64OS_BANNER_H

#include <stdbool.h>

/* Prints the banner and the first READY. on the console. */
void banner_print(bool have_keyboard);

#endif
