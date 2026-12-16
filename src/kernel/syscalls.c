#include "kernel/syscalls.h"
#include "kernel/devices.h"
#include "kernel/console.h"
#include "kernel/files.h"
#include "kernel/graphics.h"
#include "kernel/music.h"
#include "kernel/programs.h"
#include "kernel/task.h"
#include "arch/x86_64/paging.h"
#include "arch/x86_64/usermode.h"
#include "drivers/keyboard.h"
#include "drivers/mouse.h"
#include "drivers/timer.h"
#include "drivers/sound/sound.h"
#include "drivers/rtc.h"
#include "drivers/video/video.h"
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
 * Copies a NUL-terminated string, such as a path, from program memory.
 *
 * @param address  the string, in program memory
 * @param out      receives it
 * @param size     size of out, including room for the NUL
 * @return         0, KERNAL_ERR_BAD_ARGUMENT if it is not readable memory,
 *                 or KERNAL_ERR_TOO_LONG
 */
static int64_t copy_string(uint64_t address, char *out, size_t size) {
    user_string_t s = { address, address };

    for (size_t i = 0; i < size; i++) {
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
 * @param address  the program's buffer; with KERNAL_READLINE_MORE it holds
 *                 the text to type in first, NUL-terminated
 * @param size     its size in bytes, including room for the NUL
 * @param flags    KERNAL_READLINE_STOP to let STOP (CTRL+ESC) end the
 *                 editing (without it STOP is ignored, as at READY.);
 *                 KERNAL_READLINE_STAY to leave the cursor after the text;
 *                 KERNAL_READLINE_TAB to let TAB end it at the end of the
 *                 line; KERNAL_READLINE_MORE to go on with that line
 * @return         the line's length, FAILED for a bad buffer,
 *                 KERNAL_ERR_STOPPED if STOP ended the editing, or
 *                 KERNAL_ERR_TAB if TAB did (the buffer then holds the
 *                 text up to the cursor)
 */
static uint64_t read_line(uint64_t address, uint64_t size, uint64_t flags) {
    char line[READLINE_MAX + 1]; /* not static: every task may be typing one */

    if (size == 0 || !paging_user_accessible(address, size, true)) {
        return FAILED;
    }

    /* The text to type in first comes from the program's buffer. */
    size_t limit = size < sizeof line ? (size_t)size : sizeof line;
    line[0]      = '\0';
    if ((flags & KERNAL_READLINE_MORE) && copy_string(address, line, limit) != 0) {
        return FAILED;
    }

    /* Edit in a kernel buffer, then copy the line and its NUL out. */
    size_t len;
    int    key = console_read_input(line, limit, (uint32_t)flags, &len);
    char  *out = (char *)(uintptr_t)address;
    for (size_t i = 0; i <= len; i++) {
        out[i] = line[i];
    }

    /* A running .PRG never gets here on STOP (the stop handler ends it);
     * BASIC does, and stops its own program. */
    if (key == KEY_STOP) {
        return (uint64_t)(int64_t)KERNAL_ERR_STOPPED;
    }
    return key == KEY_TAB ? (uint64_t)(int64_t)KERNAL_ERR_TAB : len;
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
 * @param a3      third argument
 * @return        the call's result
 */
static uint64_t console_call(uint64_t number, uint64_t a1, uint64_t a2, uint64_t a3) {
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
    case KERNAL_COLOR: {
        /* A bitmap keeps a colour's top byte (gfx_encode); text cells do not. */
        uint32_t mask = video_mode() == SCREEN_MODE_BITMAP ? 0xFFFFFFFF : 0xFFFFFF;
        console_set_color((uint32_t)a1 & mask, (uint32_t)a2 & mask);
        return 0;
    }
    case KERNAL_GETKEY:
        return (uint64_t)(int64_t)console_getkey();
    case KERNAL_TRYKEY:
        return (uint64_t)(int64_t)keyboard_trygetkey();
    case KERNAL_READLINE:
        return read_line(a1, a2, a3);
    case KERNAL_TICKS:
    default:
        return timer_ticks();
    }
}

/**
 * The file calls that take a path: copies it in, checks the info
 * structure KERNAL_STAT fills in, and calls the files module.
 *
 * @param number  KERNAL_OPEN, KERNAL_STAT, KERNAL_OPENDIR, KERNAL_CHDIR,
 *                KERNAL_OPEN_MODE, KERNAL_DELETE, KERNAL_MKDIR or
 *                KERNAL_RMDIR
 * @param path    the path, in program memory
 * @param a2      KERNAL_STAT: the program's kernal_file_info_t;
 *                KERNAL_OPEN_MODE: the mode
 * @return        the call's result
 */
static int64_t path_call(uint64_t number, uint64_t path, uint64_t a2) {
    static char buffer[PATH_SIZE];

    int64_t error = copy_string(path, buffer, sizeof buffer);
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
    case KERNAL_OPEN_MODE:
        return files_open_mode(buffer, (int64_t)a2);
    case KERNAL_DELETE:
        return files_delete(buffer);
    case KERNAL_MKDIR:
        return files_mkdir(buffer);
    case KERNAL_RMDIR:
        return files_rmdir(buffer);
    case KERNAL_STAT:
    default:
        if (!user_memory(a2, sizeof(kernal_file_info_t), true)) {
            return KERNAL_ERR_BAD_ARGUMENT;
        }
        return files_stat(buffer, (kernal_file_info_t *)(uintptr_t)a2);
    }
}

/**
 * KERNAL_RENAME: copies in both paths and renames.
 *
 * @param from  the old path, in program memory
 * @param to    the new path, in program memory
 * @return      0, or a KERNAL_ERR_* code
 */
static int64_t rename_call(uint64_t from, uint64_t to) {
    static char from_buffer[PATH_SIZE], to_buffer[PATH_SIZE];

    int64_t error = copy_string(from, from_buffer, sizeof from_buffer);
    if (!error) {
        error = copy_string(to, to_buffer, sizeof to_buffer);
    }
    return error ? error : files_rename(from_buffer, to_buffer);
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
    case KERNAL_WRITE:
        if (!user_memory(a2, a3, false)) {
            return KERNAL_ERR_BAD_ARGUMENT;
        }
        return files_write((int64_t)a1, (const uint8_t *)(uintptr_t)a2, a3);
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
 * Turns the way a program run ended into KERNAL_RUN's result, filling in
 * the caller's description if it ran at all.
 *
 * @param result  what program_run said
 * @param code    the exit code, if it exited
 * @param info    the caller's kernal_run_info_t (checked already)
 * @return        0 if the program ran, else a KERNAL_ERR_* code
 */
static int64_t run_result(program_result_t result, uint64_t code, kernal_run_info_t *info) {
    switch (result) {
    case PROGRAM_EXITED:
    case PROGRAM_CRASHED:
    case PROGRAM_STOPPED:
        break;
    case PROGRAM_NOT_FOUND:
        return KERNAL_ERR_NOT_FOUND;
    case PROGRAM_NOT_A_PROGRAM:
        return KERNAL_ERR_NOT_PROGRAM;
    case PROGRAM_TOO_BIG:
    case PROGRAM_OUT_OF_MEMORY:
        return KERNAL_ERR_NO_MEMORY;
    case PROGRAM_BUSY:
        return KERNAL_ERR_BUSY;
    case PROGRAM_DISK_ERROR:
    default:
        return KERNAL_ERR_DISK;
    }

    /* KERNAL_EXIT's code is a 32-bit int: keep its sign. */
    const program_crash_t *crash   = programs_crash();
    bool                   crashed = result == PROGRAM_CRASHED;
    info->exit_code     = result == PROGRAM_EXITED ? (int64_t)(int32_t)(uint32_t)code : 0;
    info->crashed       = crashed;
    info->vector        = crashed ? (uint32_t)crash->vector : 0;
    info->address       = crashed ? crash->rip : 0;
    info->fault_address = crashed ? crash->address : 0;
    info->stopped       = result == PROGRAM_STOPPED;
    info->reserved      = 0;
    return 0;
}

/**
 * KERNAL_RUN: copies in the path, runs the program and describes how it
 * ended.
 *
 * @param path  the program's path, in program memory
 * @param info  the caller's kernal_run_info_t
 * @return      0 if the program ran, else a KERNAL_ERR_* code
 */
static int64_t run_call(uint64_t path, uint64_t info) {
    static char path_buffer[PATH_SIZE];

    int64_t error = copy_string(path, path_buffer, sizeof path_buffer);
    if (error) {
        return error;
    }
    if (!user_memory(info, sizeof(kernal_run_info_t), true)) {
        return KERNAL_ERR_BAD_ARGUMENT;
    }

    /* A view the program set (VIEW PRINT) ends with it. */
    uint64_t         code   = 0;
    program_result_t result = program_run(path_buffer, &code);
    console_reset_views();
    return run_result(result, code, (kernal_run_info_t *)(uintptr_t)info);
}

/**
 * KERNAL_PLAY_FILE: plays a music or sound file.
 *
 * @param path  the path, in program memory
 * @return      0, or a KERNAL_ERR_* code
 */
static int64_t play_file(uint64_t path) {
    char path_buffer[PATH_SIZE];

    int64_t error = copy_string(path, path_buffer, sizeof path_buffer);
    return error ? error : music_play(path_buffer);
}

/**
 * The mouse calls.
 *
 * @param number  KERNAL_MOUSE_GET, KERNAL_MOUSE_SET or KERNAL_MOUSE_END
 * @param a1      first argument
 * @param a2      second argument
 * @param a3      third argument
 * @param a4      fourth argument
 * @return        0, or a KERNAL_ERR_* code
 */
static int64_t mouse_call(uint64_t number, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    switch (number) {
    case KERNAL_MOUSE_GET:
        if (!user_memory(a1, sizeof(kernal_mouse_t), true)) {
            return KERNAL_ERR_BAD_ARGUMENT;
        }
        return mouse_get((kernal_mouse_t *)(uintptr_t)a1);
    case KERNAL_MOUSE_SET:
        return mouse_set((int32_t)a1, (int32_t)a2, (int32_t)a3, (int32_t)a4);
    default:
        mouse_end();
        return 0;
    }
}

/**
 * The program calls: memory and running a program. Buffers the kernel
 * writes to are checked first.
 *
 * @param number  which KERNAL function
 * @param a1      first argument
 * @param a2      second argument
 * @return        the call's result
 */
static int64_t program_call(uint64_t number, uint64_t a1, uint64_t a2) {
    switch (number) {
    case KERNAL_MEM_GROW:
        return programs_mem_grow((int64_t)a1);
    case KERNAL_MEM_INFO:
        if (!user_memory(a1, sizeof(kernal_mem_info_t), true)) {
            return KERNAL_ERR_BAD_ARGUMENT;
        }
        return programs_mem_info((kernal_mem_info_t *)(uintptr_t)a1);
    case KERNAL_RUN:
        return run_call(a1, a2);
    default:
        return KERNAL_ERR_BAD_ARGUMENT;
    }
}

/**
 * The graphics calls: the display mode and the bitmap's size, not drawing,
 * which programs do themselves (src/gfx). The info structure is checked
 * before it is written.
 *
 * @param number  which KERNAL function
 * @param a1      first argument
 * @param a2      second argument
 * @param a3      third argument
 * @param a4      fourth argument
 * @return        the call's result
 */
static int64_t graphics_call(uint64_t number, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    switch (number) {
    case KERNAL_GFX_MODE:
        return graphics_mode((int32_t)a1);
    case KERNAL_GFX_INFO:
        if (!user_memory(a1, sizeof(kernal_gfx_info_t), true)) {
            return KERNAL_ERR_BAD_ARGUMENT;
        }
        graphics_info((kernal_gfx_info_t *)(uintptr_t)a1);
        return 0;
    case KERNAL_GFX_SET:
        return graphics_set((uint32_t)a1, (uint32_t)a2, (uint32_t)a3, (uint32_t)a4);
    case KERNAL_TEXT_COPY:
        return graphics_copy_text((uint32_t)a1, (uint32_t)a2);
    case KERNAL_GFX_SYNC:
        return graphics_sync();
    default:
        return KERNAL_ERR_BAD_ARGUMENT;
    }
}

/**
 * KERNAL_TEXT_GET: a cell of the text the program prints to, text memory
 * or, in a bitmap mode, the work page's text (the cell BASIC's SCREEN
 * function reads).
 *
 * @param col  the column, from 0
 * @param row  the row, from 0
 * @param out  the program's screen_cell_t to fill in
 * @return     0, or KERNAL_ERR_BAD_ARGUMENT for a cell off the grid or a
 *             pointer the program cannot write
 */
static int64_t text_get(uint64_t col, uint64_t row, uint64_t out) {
    if (col >= video_cols() || row >= video_rows()
        || !user_memory(out, sizeof(screen_cell_t), true)) {
        return KERNAL_ERR_BAD_ARGUMENT;
    }
    *(screen_cell_t *)(uintptr_t)out = video_get((uint32_t)col, (uint32_t)row);
    return 0;
}

/**
 * Does what a system call asks.
 *
 * @param number  which KERNAL function (enum kernal_call)
 * @param a1      first argument
 * @param a2      second argument
 * @param a3      third argument
 * @param a4      fourth argument
 * @return        the function's result; FAILED for an unknown function
 */
static uint64_t do_call(uint64_t number, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    if (number <= KERNAL_TICKS) {
        return console_call(number, a1, a2, a3);
    }
    switch (number) {
    case KERNAL_OPEN:
    case KERNAL_STAT:
    case KERNAL_OPENDIR:
    case KERNAL_CHDIR:
    case KERNAL_OPEN_MODE:
    case KERNAL_DELETE:
    case KERNAL_MKDIR:
    case KERNAL_RMDIR:
        return (uint64_t)path_call(number, a1, a2);
    case KERNAL_RENAME:
        return (uint64_t)rename_call(a1, a2);
    case KERNAL_READ:
    case KERNAL_WRITE:
    case KERNAL_SEEK:
    case KERNAL_CLOSE:
    case KERNAL_READDIR:
    case KERNAL_GETCWD:
    case KERNAL_DRIVE_GET:
    case KERNAL_DRIVE_SET:
    case KERNAL_DRIVE_INFO:
        return (uint64_t)file_call(number, a1, a2, a3);
    case KERNAL_MEM_GROW:
    case KERNAL_MEM_INFO:
    case KERNAL_RUN:
        return (uint64_t)program_call(number, a1, a2);
    case KERNAL_GFX_MODE:
    case KERNAL_GFX_INFO:
    case KERNAL_GFX_SET:
    case KERNAL_TEXT_COPY:
    case KERNAL_GFX_SYNC:
        return (uint64_t)graphics_call(number, a1, a2, a3, a4);
    case KERNAL_DEVICE:
        if (!user_memory(a3, sizeof(kernal_device_info_t), true)) {
            return (uint64_t)(int64_t)KERNAL_ERR_BAD_ARGUMENT;
        }
        return (uint64_t)devices_info((int)a1, a2, (kernal_device_info_t *)(uintptr_t)a3);
    case KERNAL_DISPLAY:
        if (!user_memory(a2, sizeof(kernal_display_info_t), true)) {
            return (uint64_t)(int64_t)KERNAL_ERR_BAD_ARGUMENT;
        }
        return (uint64_t)devices_display(a1, (kernal_display_info_t *)(uintptr_t)a2);
    case KERNAL_CLOCK:
        if (!user_memory(a1, sizeof(kernal_clock_t), true)) {
            return (uint64_t)(int64_t)KERNAL_ERR_BAD_ARGUMENT;
        }
        rtc_read((kernal_clock_t *)(uintptr_t)a1);
        return 0;
    case KERNAL_PLAY:
        if (a3 > UINT32_MAX || !user_memory(a2, a3 * sizeof(kernal_midi_t), false)) {
            return (uint64_t)(int64_t)KERNAL_ERR_BAD_ARGUMENT;
        }
        return (uint64_t)sound_play((uint32_t)a1, (const kernal_midi_t *)(uintptr_t)a2, a3);
    case KERNAL_PLAYING:
        return (uint64_t)sound_playing((uint32_t)a1);
    case KERNAL_SILENCE:
        sound_silence();
        return 0;
    case KERNAL_PLAY_FILE:
        return (uint64_t)play_file(a1);
    case KERNAL_MOUSE_GET:
    case KERNAL_MOUSE_SET:
    case KERNAL_MOUSE_END:
        return (uint64_t)mouse_call(number, a1, a2, a3, a4);
    case KERNAL_KEY_DOWN:
        return a1 < KEYBOARD_CODES && keyboard_held((uint32_t)a1);
    case KERNAL_SOUND:
        return sound_tone((uint32_t)a1, (uint32_t)a2) ? 0 : (uint64_t)KERNAL_ERR_BAD_ARGUMENT;
    case KERNAL_CURSOR_SHOW:
        return console_show_cursor((int)a1) ? 1 : 0;
    case KERNAL_TEXT_VIEW:
        return console_set_view((uint32_t)a1, (uint32_t)a2) ? 0 : (uint64_t)KERNAL_ERR_BAD_ARGUMENT;
    case KERNAL_TEXT_CLEAR:
        return console_clear_rows((uint32_t)a1, (uint32_t)a2) ? 0
                                                              : (uint64_t)KERNAL_ERR_BAD_ARGUMENT;
    case KERNAL_TEXT_GET:
        return (uint64_t)text_get(a1, a2, a3);
    default:
        return FAILED;
    }
}

/**
 * Handles a system call from a program (the syscall handler registered with
 * usermode_init). Runs with interrupts on, on the task's kernel stack. Other
 * tasks get their turn when it is done: a program that does little but
 * calls is hardly ever caught outside one by the timer.
 *
 * @param number  which KERNAL function (enum kernal_call)
 * @param a1      first argument
 * @param a2      second argument
 * @param a3      third argument
 * @param a4      fourth argument
 * @return        the function's result; FAILED for an unknown function
 */
ASM_CALL uint64_t syscall_dispatch(uint64_t number, uint64_t a1, uint64_t a2, uint64_t a3,
                                   uint64_t a4) {
    uint64_t result = do_call(number, a1, a2, a3, a4);
    tasks_check();
    return result;
}
