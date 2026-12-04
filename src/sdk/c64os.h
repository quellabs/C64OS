/*
 * C64OS program SDK: include this in a program (.PRG).
 *
 * The k_* functions are the KERNAL jump table (shared/kernal.h): each calls
 * a fixed address in the table, which passes the call to the kernel. A
 * program's main() runs in ring 3 in the program area (0x04000000); its
 * return value is the exit code. There is no C library: only these calls,
 * and lib/lib.h for memset, memcpy, strlen and the like.
 *
 * Build: each folder in src/programs becomes a .PRG of that name (see
 * build.ps1).
 */
#ifndef C64OS_SDK_H
#define C64OS_SDK_H

#include <stdint.h>
#include "shared/kernal.h"
#include "shared/keys.h"

/* The function at KERNAL table entry n, with the given C type. */
#define KERNAL_FUNCTION(type, n) ((type)(uintptr_t)(KERNAL_TABLE + (n) * KERNAL_STRIDE))

/* Colours for k_color: the palette indexes of the video chip. */
enum {
    K_BLACK, K_WHITE, K_RED, K_CYAN, K_PURPLE, K_GREEN, K_BLUE, K_YELLOW,
    K_ORANGE, K_BROWN, K_LIGHT_RED, K_DARK_GREY, K_GREY, K_LIGHT_GREEN,
    K_LIGHT_BLUE, K_LIGHT_GREY,
};

/**
 * Ends the program.
 *
 * @param code  the exit code
 */
__attribute__((noreturn)) static inline void k_exit(int code) {
    KERNAL_FUNCTION(void (*)(int), KERNAL_EXIT)(code);
    __builtin_unreachable();
}

/**
 * Prints a character at the cursor ('\n' starts a new line).
 *
 * @param c  the character
 */
static inline void k_putchar(int c) {
    KERNAL_FUNCTION(void (*)(int), KERNAL_PUTCHAR)(c);
}

/**
 * Prints a string at the cursor.
 *
 * @param s  NUL-terminated string
 */
static inline void k_puts(const char *s) {
    KERNAL_FUNCTION(void (*)(const char *), KERNAL_PUTS)(s);
}

/**
 * Clears the screen in the current colours; the cursor goes to the top left.
 */
static inline void k_clear(void) {
    KERNAL_FUNCTION(void (*)(void), KERNAL_CLEAR)();
}

/**
 * Where the cursor is.
 *
 * @param col  receives the column, from 0
 * @param row  receives the row, from 0
 */
static inline void k_cursor_get(int *col, int *row) {
    KERNAL_FUNCTION(void (*)(int *, int *), KERNAL_CURSOR_GET)(col, row);
}

/**
 * Moves the cursor.
 *
 * @param col  column, from 0
 * @param row  row, from 0
 * @return     0, or -1 if the position is off screen
 */
static inline int k_cursor_set(int col, int row) {
    return KERNAL_FUNCTION(int (*)(int, int), KERNAL_CURSOR_SET)(col, row);
}

/**
 * Sets the colours for text printed from now on.
 *
 * @param fg  text colour (K_*)
 * @param bg  background colour (K_*)
 */
static inline void k_color(int fg, int bg) {
    KERNAL_FUNCTION(void (*)(int, int), KERNAL_COLOR)(fg, bg);
}

/**
 * Waits for a key, with the cursor blinking.
 *
 * @return  an ASCII character or a KEY_* code
 */
static inline int k_getkey(void) {
    return KERNAL_FUNCTION(int (*)(void), KERNAL_GETKEY)();
}

/**
 * The next key pressed, without waiting.
 *
 * @return  an ASCII character, a KEY_* code, or KEY_NONE
 */
static inline int k_trykey(void) {
    return KERNAL_FUNCTION(int (*)(void), KERNAL_TRYKEY)();
}

/**
 * Lets the user type a line with the screen editor, from the cursor on (a
 * prompt printed before is not part of it), until RETURN.
 *
 * @param buf   receives the line, NUL-terminated
 * @param size  size of buf
 * @return      the line's length, or -1 if buf is not writable
 */
static inline int k_readline(char *buf, int size) {
    return KERNAL_FUNCTION(int (*)(char *, int), KERNAL_READLINE)(buf, size);
}

/**
 * The 60 Hz tick counter since boot, like the C64's TI.
 *
 * @return  ticks
 */
static inline uint64_t k_ticks(void) {
    return KERNAL_FUNCTION(uint64_t (*)(void), KERNAL_TICKS)();
}

#endif
