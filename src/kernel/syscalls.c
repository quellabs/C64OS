#include "kernel/syscalls.h"
#include "kernel/console.h"
#include "arch/x86_64/paging.h"
#include "arch/x86_64/usermode.h"
#include "drivers/keyboard.h"
#include "drivers/timer.h"
#include "shared/kernal.h"
#include <stdbool.h>

#define PUTS_MAX        65536       /* longest string KERNAL_PUTS prints */
#define READLINE_MAX    1024        /* longest line KERNAL_READLINE returns */
#define FAILED          ((uint64_t)-1)

/**
 * KERNAL_PUTS: prints a NUL-terminated string from program memory, checking
 * each page before reading from it.
 *
 * @param address  the string, in program memory
 * @return         0, or FAILED if the string is not readable memory
 */
static uint64_t put_string(uint64_t address) {
    uint64_t checked_to = address;              /* readable up to here */
    for (uint64_t i = 0; i < PUTS_MAX; i++) {
        uint64_t at = address + i;
        if (at >= checked_to) {
            uint64_t page_end = (at | 0xFFF) + 1;
            if (!paging_user_accessible(at, page_end - at, false)) {
                return FAILED;
            }
            checked_to = page_end;
        }
        char c = *(const volatile char *)(uintptr_t)at;
        if (c == '\0') {
            break;
        }
        console_putc(c);
    }
    return 0;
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
    size_t limit = size < sizeof line ? (size_t)size : sizeof line;
    size_t len = console_read_input(line, limit);
    char *out = (char *)(uintptr_t)address;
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
    if (!paging_user_accessible(col_address, sizeof(int), true)
        || !paging_user_accessible(row_address, sizeof(int), true)) {
        return FAILED;
    }
    uint32_t c, r;
    console_get_cursor(&c, &r);
    *(int *)(uintptr_t)col_address = (int)c;
    *(int *)(uintptr_t)row_address = (int)r;
    return 0;
}

/**
 * Handles a system call from a program (the syscall handler registered with
 * usermode_init). Runs with interrupts on, on the kernel stack.
 *
 * @param number  which KERNAL function (enum kernal_call)
 * @param a1      first argument
 * @param a2      second argument
 * @param a3      third argument (unused so far)
 * @param a4      fourth argument (unused so far)
 * @return        the function's result; FAILED for an unknown function
 */
uint64_t syscall_dispatch(uint64_t number, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    (void)a3;
    (void)a4;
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
        return timer_ticks();
    default:
        return FAILED;
    }
}
