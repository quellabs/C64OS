#include "kernel/syscalls.h"
#include "kernel/console.h"
#include "kernel/files.h"
#include "arch/x86_64/paging.h"
#include "arch/x86_64/usermode.h"
#include "drivers/keyboard.h"
#include "drivers/timer.h"
#include "shared/kernal.h"
#include <stdbool.h>

#define PUTS_MAX     65536 /* longest string KERNAL_PUTS prints */
#define READLINE_MAX 1024  /* longest line KERNAL_READLINE returns */
#define FAILED       ((uint64_t)-1)
#define PATH_SIZE    (KERNAL_NAME_MAX + 1)

/* A string in program memory being read a character at a time. Each page
 * is checked once, when the first character on it is read. */
typedef struct {
    uint64_t address;    /* the next character */
    uint64_t checked_to; /* readable up to here */
} user_string_t;

/**
 * Whether the program may read (or write) a range of memory.
 *
 * @param address  start of the range
 * @param size     length in bytes; 0 is always fine
 * @param write    whether the kernel will write to it
 * @return         true if the whole range is the program's
 */
static bool user_memory(uint64_t address, uint64_t size, bool write) {
    return size == 0 || paging_user_accessible(address, size, write);
}

/**
 * Reads the next character of a string in program memory.
 *
 * @param s  the string; moves on by one
 * @param c  receives the character
 * @return   false if the program may not read that memory
 */
static bool next_user_char(user_string_t *s, char *c) {
    /* Crossing into a new page: check the whole page at once. */
    if (s->address >= s->checked_to) {
        uint64_t page_end = (s->address | 0xFFF) + 1;
        if (!paging_user_accessible(s->address, page_end - s->address, false)) {
            return false;
        }
        s->checked_to = page_end;
    }

    *c = *(const volatile char *)(uintptr_t)s->address;
    s->address++;
    return true;
}

/**
 * KERNAL_PUTS: prints a NUL-terminated string from program memory.
 *
 * @param address  the string, in program memory
 * @return         0, or FAILED if the string is not readable memory
 */
static uint64_t put_string(uint64_t address) {
    user_string_t s = { address, address };

    for (uint64_t i = 0; i < PUTS_MAX; i++) {
        char c;
        if (!next_user_char(&s, &c)) {
            return FAILED;
        }
        if (c == '\0') {
            break;
        }
        console_putc(c);
    }
    return 0;
}

/**
 * Copies a path (a NUL-terminated string) from program memory.
 *
 * @param address  the string, in program memory
 * @param out      receives it (PATH_SIZE bytes)
 * @return         0, KERNAL_ERR_BAD_ARGUMENT if it is not readable memory,
 *                 or KERNAL_ERR_TOO_LONG
 */
static int64_t copy_path(uint64_t address, char *out) {
    user_string_t s = { address, address };

    for (size_t i = 0; i < PATH_SIZE; i++) {
        if (!next_user_char(&s, &out[i])) {
            return KERNAL_ERR_BAD_ARGUMENT;
        }
        if (out[i] == '\0') {
            return 0;
        }
    }
    return KERNAL_ERR_TOO_LONG;
}

/**
 * KERNAL_READLINE: lets the user edit a line and copies it to the program,
 * without the prompt left of the cursor (see console_read_input).
 *
 * @param address  the program's buffer
 * @param size     its size in bytes, including room for the NUL
 * @return         the line's length, or FAILED for a bad buffer
 */
static uint64_t read_line(uint64_t address, uint64_t size) {
    static char line[READLINE_MAX + 1];

    if (size == 0 || !paging_user_accessible(address, size, true)) {
        return FAILED;
    }

    /* Edit in a kernel buffer, then copy the line and its NUL out. */
    size_t limit = size < sizeof line ? (size_t)size : sizeof line;
    size_t len   = console_read_input(line, limit);
    char  *out   = (char *)(uintptr_t)address;
    for (size_t i = 0; i <= len; i++) {
        out[i] = line[i];
    }
    return len;
}

/**
 * KERNAL_CURSOR_GET: stores the cursor position in the program's variables.
 *
 * @param col_address  the program's int for the column
 * @param row_address  the program's int for the row
 * @return             0, or FAILED for a bad pointer
 */
static uint64_t get_cursor(uint64_t col_address, uint64_t row_address) {
    if (!user_memory(col_address, sizeof(int), true)
        || !user_memory(row_address, sizeof(int), true)) {
        return FAILED;
    }

    uint32_t c, r;
    console_get_cursor(&c, &r);
    *(int *)(uintptr_t)col_address = (int)c;
    *(int *)(uintptr_t)row_address = (int)r;
    return 0;
}

/**
 * The screen, keyboard and timer calls (KERNAL_EXIT to KERNAL_TICKS).
 *
 * @param number  which KERNAL function
 * @param a1      first argument
 * @param a2      second argument
 * @return        the call's result
 */
static uint64_t console_call(uint64_t number, uint64_t a1, uint64_t a2) {
    switch (number) {
    case KERNAL_EXIT:
        usermode_return((uint32_t)a1);
    case KERNAL_PUTCHAR:
        console_putc((char)a1);
        return 0;
    case KERNAL_PUTS:
        return put_string(a1);
    case KERNAL_CLEAR:
        console_clear();
        return 0;
    case KERNAL_CURSOR_GET:
        return get_cursor(a1, a2);
    case KERNAL_CURSOR_SET:
        return console_set_cursor((uint32_t)a1, (uint32_t)a2) ? 0 : FAILED;
    case KERNAL_COLOR:
        console_set_color((uint8_t)(a1 & 0xF), (uint8_t)(a2 & 0xF));
        return 0;
    case KERNAL_GETKEY:
        return (uint64_t)(int64_t)console_getkey();
    case KERNAL_TRYKEY:
        return (uint64_t)(int64_t)keyboard_trygetkey();
    case KERNAL_READLINE:
        return read_line(a1, a2);
    case KERNAL_TICKS:
    default:
        return timer_ticks();
    }
}

/**
 * The file calls that take a path: copies it in, checks the info
 * structure KERNAL_STAT fills in, and calls the files module.
 *
 * @param number  KERNAL_OPEN, KERNAL_STAT, KERNAL_OPENDIR or KERNAL_CHDIR
 * @param path    the path, in program memory
 * @param info    KERNAL_STAT: the program's kernal_file_info_t
 * @return        the call's result
 */
static int64_t path_call(uint64_t number, uint64_t path, uint64_t info) {
    static char buffer[PATH_SIZE];

    int64_t error = copy_path(path, buffer);
    if (error) {
        return error;
    }

    switch (number) {
    case KERNAL_OPEN:
        return files_open(buffer);
    case KERNAL_OPENDIR:
        return files_opendir(buffer);
    case KERNAL_CHDIR:
        return files_chdir(buffer);
    case KERNAL_STAT:
    default:
        if (!user_memory(info, sizeof(kernal_file_info_t), true)) {
            return KERNAL_ERR_BAD_ARGUMENT;
        }
        return files_stat(buffer, (kernal_file_info_t *)(uintptr_t)info);
    }
}

/**
 * The file and drive calls that take no path. Buffers the kernel writes
 * to are checked first.
 *
 * @param number  which KERNAL function
 * @param a1      first argument
 * @param a2      second argument
 * @param a3      third argument
 * @return        the call's result
 */
static int64_t file_call(uint64_t number, uint64_t a1, uint64_t a2, uint64_t a3) {
    switch (number) {
    case KERNAL_READ:
        if (!user_memory(a2, a3, true)) {
            return KERNAL_ERR_BAD_ARGUMENT;
        }
        return files_read((int64_t)a1, (uint8_t *)(uintptr_t)a2, a3);
    case KERNAL_SEEK:
        return files_seek((int64_t)a1, a2);
    case KERNAL_CLOSE:
        return files_close((int64_t)a1);
    case KERNAL_READDIR:
        if (!user_memory(a2, sizeof(kernal_file_info_t), true)) {
            return KERNAL_ERR_BAD_ARGUMENT;
        }
        return files_readdir((int64_t)a1, (kernal_file_info_t *)(uintptr_t)a2);
    case KERNAL_GETCWD:
        if (a2 == 0 || !user_memory(a1, a2, true)) {
            return KERNAL_ERR_BAD_ARGUMENT;
        }
        return files_getcwd((char *)(uintptr_t)a1, a2);
    case KERNAL_DRIVE_GET:
        return files_drive_get();
    case KERNAL_DRIVE_SET:
        return files_drive_set((int64_t)a1);
    case KERNAL_DRIVE_INFO:
        if (!user_memory(a2, sizeof(kernal_drive_info_t), true)) {
            return KERNAL_ERR_BAD_ARGUMENT;
        }
        return files_drive_info((int64_t)a1, (kernal_drive_info_t *)(uintptr_t)a2);
    default:
        return KERNAL_ERR_BAD_ARGUMENT;
    }
}

/**
 * Handles a system call from a program (the syscall handler registered with
 * usermode_init). Runs with interrupts on, on the kernel stack.
 *
 * @param number  which KERNAL function (enum kernal_call)
 * @param a1      first argument
 * @param a2      second argument
 * @param a3      third argument
 * @param a4      fourth argument (unused so far)
 * @return        the function's result; FAILED for an unknown function
 */
uint64_t syscall_dispatch(uint64_t number, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    (void)a4;

    if (number <= KERNAL_TICKS) {
        return console_call(number, a1, a2);
    }
    switch (number) {
    case KERNAL_OPEN:
    case KERNAL_STAT:
    case KERNAL_OPENDIR:
    case KERNAL_CHDIR:
        return (uint64_t)path_call(number, a1, a2);
    case KERNAL_READ:
    case KERNAL_SEEK:
    case KERNAL_CLOSE:
    case KERNAL_READDIR:
    case KERNAL_GETCWD:
    case KERNAL_DRIVE_GET:
    case KERNAL_DRIVE_SET:
    case KERNAL_DRIVE_INFO:
        return (uint64_t)file_call(number, a1, a2, a3);
    default:
        return FAILED;
    }
}
