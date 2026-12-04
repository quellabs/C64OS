/*
 * The KERNAL jump table: how programs call the kernel.
 *
 * Like the C64's KERNAL jump table at $FF81-$FFF3, a read-only page at a
 * fixed address holds one entry per function, KERNAL_STRIDE bytes apart.
 * A program calls an entry like an ordinary function (Microsoft x64
 * convention, at most 4 arguments, result in RAX); the entry switches to
 * the kernel with the syscall instruction, passing its number in EAX.
 *
 * The numbers below are the interface: new functions are only ever added at
 * the end, so programs keep working with newer kernels. Programs use the
 * k_* names from sdk/c64os.h.
 */
#ifndef C64OS_SHARED_KERNAL_H
#define C64OS_SHARED_KERNAL_H

#define KERNAL_TABLE    0x0000F000ULL   /* address of entry 0 */
#define KERNAL_STRIDE   16              /* bytes per entry */

enum kernal_call {
    KERNAL_EXIT,            /* void exit(int code): end the program */
    KERNAL_PUTCHAR,         /* void putchar(int c): print a character */
    KERNAL_PUTS,            /* void puts(const char *s): print a string */
    KERNAL_CLEAR,           /* void clear(void): clear the screen */
    KERNAL_CURSOR_GET,      /* void cursor_get(int *col, int *row) */
    KERNAL_CURSOR_SET,      /* int cursor_set(int col, int row): 0, or -1 if off screen */
    KERNAL_COLOR,           /* void color(int fg, int bg): text colours, 0-15 */
    KERNAL_GETKEY,          /* int getkey(void): wait for a key */
    KERNAL_TRYKEY,          /* int trykey(void): a key, or KEY_NONE */
    KERNAL_READLINE,        /* int readline(char *buf, int size): edit a line, returns its length */
    KERNAL_TICKS,           /* uint64 ticks(void): 60 Hz counter since boot (the C64's TI) */
    KERNAL_CALL_COUNT
};

#endif
