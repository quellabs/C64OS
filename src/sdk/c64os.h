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

#include <stddef.h>
#include <stdint.h>
#include "shared/kernal.h"
#include "shared/keys.h"

/* The function at KERNAL table entry n, with the given C type. */
#define KERNAL_FUNCTION(type, n) ((type)(uintptr_t)(KERNAL_TABLE + (n) * KERNAL_STRIDE))

/* Colours for k_color: the palette indexes of the video chip. */
enum {
    K_BLACK,
    K_WHITE,
    K_RED,
    K_CYAN,
    K_PURPLE,
    K_GREEN,
    K_BLUE,
    K_YELLOW,
    K_ORANGE,
    K_BROWN,
    K_LIGHT_RED,
    K_DARK_GREY,
    K_GREY,
    K_LIGHT_GREEN,
    K_LIGHT_BLUE,
    K_LIGHT_GREY,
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

/* ---- Files and drives -----------------------------------------------------
 * Paths are on the selected drive, from its current directory unless they
 * start with '/', with '/' between names. Calls that fail return a negative
 * KERNAL_ERR_* code. Files are read-only for now. Handles still open when
 * the program ends are closed. */

/**
 * Opens a file for reading.
 *
 * @param path  the file's path
 * @return      a handle (1 or more), or a KERNAL_ERR_* code
 */
static inline int64_t k_open(const char *path) {
    return KERNAL_FUNCTION(int64_t (*)(const char *), KERNAL_OPEN)(path);
}

/**
 * Reads from an open file, from where the last read ended (or k_seek put
 * the position).
 *
 * @param handle  from k_open
 * @param buf     receives the data
 * @param size    how many bytes to read at most
 * @return        bytes read (fewer than size only at the end of the file,
 *                0 at the end), or a KERNAL_ERR_* code
 */
static inline int64_t k_read(int64_t handle, void *buf, uint64_t size) {
    return KERNAL_FUNCTION(int64_t (*)(int64_t, void *, uint64_t), KERNAL_READ)(handle, buf, size);
}

/**
 * Moves the position in an open file.
 *
 * @param handle    from k_open
 * @param position  bytes from the start, at most the file's size
 * @return          0, or a KERNAL_ERR_* code
 */
static inline int64_t k_seek(int64_t handle, uint64_t position) {
    return KERNAL_FUNCTION(int64_t (*)(int64_t, uint64_t), KERNAL_SEEK)(handle, position);
}

/**
 * Closes a file or directory handle.
 *
 * @param handle  from k_open or k_opendir
 * @return        0, or KERNAL_ERR_BAD_HANDLE
 */
static inline int64_t k_close(int64_t handle) {
    return KERNAL_FUNCTION(int64_t (*)(int64_t), KERNAL_CLOSE)(handle);
}

/**
 * Describes a file or directory; also a way to see whether it exists.
 *
 * @param path  its path
 * @param info  receives its size, attributes and name
 * @return      0, or a KERNAL_ERR_* code (KERNAL_ERR_NOT_FOUND if it does
 *              not exist)
 */
static inline int64_t k_stat(const char *path, kernal_file_info_t *info) {
    return KERNAL_FUNCTION(int64_t (*)(const char *, kernal_file_info_t *), KERNAL_STAT)(path,
                                                                                         info);
}

/**
 * Opens a directory to go through its entries with k_readdir.
 *
 * @param path  the directory ("" for the current one)
 * @return      a handle, or a KERNAL_ERR_* code
 */
static inline int64_t k_opendir(const char *path) {
    return KERNAL_FUNCTION(int64_t (*)(const char *), KERNAL_OPENDIR)(path);
}

/**
 * The next entry of an open directory, in the order on the disk (not
 * sorted), without "." and "..".
 *
 * @param handle  from k_opendir
 * @param info    receives the entry
 * @return        1, 0 after the last entry, or a KERNAL_ERR_* code
 */
static inline int64_t k_readdir(int64_t handle, kernal_file_info_t *info) {
    return KERNAL_FUNCTION(int64_t (*)(int64_t, kernal_file_info_t *), KERNAL_READDIR)(handle,
                                                                                       info);
}

/**
 * Changes the selected drive's current directory, as CD does.
 *
 * @param path  the new directory
 * @return      0, or a KERNAL_ERR_* code
 */
static inline int64_t k_chdir(const char *path) {
    return KERNAL_FUNCTION(int64_t (*)(const char *), KERNAL_CHDIR)(path);
}

/**
 * The selected drive's current directory, such as "/" or "/GAMES".
 *
 * @param buf   receives the path, NUL-terminated
 * @param size  size of buf (KERNAL_NAME_MAX + 1 is always enough)
 * @return      the path's length, or a KERNAL_ERR_* code
 */
static inline int64_t k_getcwd(char *buf, uint64_t size) {
    return KERNAL_FUNCTION(int64_t (*)(char *, uint64_t), KERNAL_GETCWD)(buf, size);
}

/**
 * The selected drive.
 *
 * @return  its letter ('A', 'B', ...), or KERNAL_ERR_NO_DRIVE
 */
static inline int64_t k_drive_get(void) {
    return KERNAL_FUNCTION(int64_t (*)(void), KERNAL_DRIVE_GET)();
}

/**
 * Selects a drive, as DRIVE B does. It stays selected after the program.
 *
 * @param letter  the drive's letter
 * @return        0, or KERNAL_ERR_NO_DRIVE
 */
static inline int64_t k_drive_set(int letter) {
    return KERNAL_FUNCTION(int64_t (*)(int), KERNAL_DRIVE_SET)(letter);
}

/**
 * Describes a drive: its size, free space and label. Going from 'A' up
 * until KERNAL_ERR_NO_DRIVE lists all drives.
 *
 * @param letter  the drive's letter
 * @param info    receives the description
 * @return        0, or a KERNAL_ERR_* code
 */
static inline int64_t k_drive_info(int letter, kernal_drive_info_t *info) {
    return KERNAL_FUNCTION(int64_t (*)(int, kernal_drive_info_t *), KERNAL_DRIVE_INFO)(letter,
                                                                                       info);
}

/* ---- Memory and programs --------------------------------------------------
 * A program's heap lies between its image and its stack, and starts empty;
 * k_mem_grow moves its end, like sbrk. Only one program runs at a time, so
 * a program cannot start another (k_run returns KERNAL_ERR_BUSY): k_run is
 * for BASIC, which lives outside the program area. */

/**
 * Grows or shrinks the heap. Memory it adds is zeroed.
 *
 * @param bytes  how much to add, or to give back if negative
 * @return       the heap's old end (with a positive bytes: the start of the
 *               new memory), or NULL if there is not enough memory, or the
 *               heap would shrink below its start
 */
static inline void *k_mem_grow(int64_t bytes) {
    int64_t end = KERNAL_FUNCTION(int64_t (*)(int64_t), KERNAL_MEM_GROW)(bytes);
    return end < 0 ? NULL : (void *)(uintptr_t)end;
}

/**
 * Describes the heap: where it starts and ends, how far it can grow, and how
 * much RAM is free.
 *
 * @param info  receives the description
 * @return      0, or KERNAL_ERR_BAD_ARGUMENT
 */
static inline int64_t k_mem_info(kernal_mem_info_t *info) {
    return KERNAL_FUNCTION(int64_t (*)(kernal_mem_info_t *), KERNAL_MEM_INFO)(info);
}

/**
 * Runs a program (.PRG) from the selected drive and comes back when it
 * ends. "HELLO" also finds HELLO.PRG. Its open files are its own; the
 * caller's stay open.
 *
 * @param path  the program's path
 * @param args  the argument string it gets with k_args (at most
 *              KERNAL_ARGS_MAX characters), or NULL for none
 * @param info  receives its exit code, or how it crashed
 * @return      0 if it ran (exited or crashed), else a KERNAL_ERR_* code
 */
static inline int64_t k_run(const char *path, const char *args, kernal_run_info_t *info) {
    return KERNAL_FUNCTION(int64_t (*)(const char *, const char *, kernal_run_info_t *),
                           KERNAL_RUN)(path, args, info);
}

/**
 * The program's arguments: the rest of the line after RUN NAME, or the
 * string passed to k_run.
 *
 * @param buf   receives the arguments, NUL-terminated
 * @param size  size of buf (KERNAL_ARGS_MAX + 1 is always enough)
 * @return      their length, or a KERNAL_ERR_* code
 */
static inline int64_t k_args(char *buf, uint64_t size) {
    return KERNAL_FUNCTION(int64_t (*)(char *, uint64_t), KERNAL_ARGS)(buf, size);
}

#endif
