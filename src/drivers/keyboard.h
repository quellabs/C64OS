/*
 * Keyboard: a key buffer for each task. All keyboard drivers push into the
 * visible task's.
 * Drivers (currently PS/2, see ps2kbd.c) translate their scancodes and call
 * keyboard_push() from their interrupt handler; the rest of the system reads
 * ASCII for printable keys and KEY_* codes (shared/keys.h) for the others.
 * Drivers also say which keys are down (keyboard_hold), by their number in
 * scancode set 1, for games.
 * STOP (CTRL+ESC) is also noted apart, so the kernel can end a running
 * program that never reads the keyboard (programs.c).
 */
#ifndef SIXTYFOUR_KEYBOARD_H
#define SIXTYFOUR_KEYBOARD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "shared/keys.h"

#define KEYBOARD_BUFFER 64  /* keys; a power of two */
#define KEYBOARD_CODES  128 /* scancodes */

/* A task's key buffer. Producers (the keyboard drivers) and one consumer
 * (the task): each index is written by one side only. Producers take
 * turns, with interrupts off while they push. */
typedef struct {
    int              buffer[KEYBOARD_BUFFER];
    volatile uint8_t head;         /* written by the producers */
    volatile uint8_t tail;         /* written by the consumer */
    volatile bool    stop_pending; /* STOP is in the buffer, not yet taken */
} keyboard_t;

typedef void (*keyboard_stop_handler_t)(void);
typedef void (*keyboard_screen_handler_t)(int key);

void   keyboard_use(keyboard_t *k);
void   keyboard_show(keyboard_t *k);
void   keyboard_push(int key);
void   keyboard_hold(uint32_t scancode, bool down);
bool   keyboard_held(uint32_t scancode);
bool   keyboard_down(uint32_t scancode);
int    keyboard_trygetkey(void);
void   keyboard_flush(void);
bool   keyboard_stop_pending(void);
void   keyboard_set_stop_handler(keyboard_stop_handler_t handler);
void   keyboard_set_screen_handler(keyboard_screen_handler_t handler);
void   keyboard_add(void);
size_t keyboard_count(void);

#endif
