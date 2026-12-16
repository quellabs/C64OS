/*
 * SIXTYFOUR OS program SDK: include this in a program (.PRG).
 *
 * The k_* functions are the KERNAL jump table (shared/kernal.h): each calls
 * a fixed address in the table, which passes the call to the kernel. A
 * program's main() runs in ring 3, its code and data from 4 GiB
 * (0x100000000), its heap right after them (k_mem_grow), its stack at the
 * top of the lower half; its return value is the exit code. There is no C
 * library: only these calls, lib/lib.h for memset, memcpy, strlen and the
 * like, and gfx/gfx.h for drawing into the bitmap.
 *
 * Build: each folder in src/programs becomes a .PRG of that name (see
 * build.ps1).
 */
#ifndef SIXTYFOUR_SDK_H
#define SIXTYFOUR_SDK_H

#include <stddef.h>
#include <stdint.h>
#include "gfx/gfx.h"
#include "shared/kernal.h"
#include "shared/keys.h"

/* What the program needs as it starts: its stack's size, and heap set
 * aside for it (k_mem_grow up to that much cannot fail), in bytes. RUN
 * fails with ?OUT OF MEMORY ERROR if there is not that much RAM. Write it
 * once, outside any function: SIXTYFOUR_MEMORY(8 * 1024 * 1024, 0); */
#define SIXTYFOUR_MEMORY(stack_bytes, heap_bytes)                                           \
    __attribute__((used, retain, section(".note.sixtyfour"),                                \
                   aligned(8))) static const kernal_memory_note_t sixtyfour_memory_note = { \
        sizeof KERNAL_NOTE_NAME, 16,          KERNAL_NOTE_MEMORY, KERNAL_NOTE_NAME,         \
        (stack_bytes),           (heap_bytes)                                               \
    }

/* The function at KERNAL table entry n, returning type and taking the
 * parameters params (in parentheses), with the table's calling convention. */
#define KERNAL_FUNCTION(type, n, params) \
    ((type(KERNAL_CALL *) params)(uintptr_t)(KERNAL_TABLE + (n) * KERNAL_STRIDE))

/* Some named colours (0x00RRGGBB) for k_color, drawing and screen memory.
 * They are only names: any 0x00RRGGBB value works. */
#define K_BLACK       0x000000
#define K_WHITE       0xFFFFFF
#define K_RED         0x68372B
#define K_CYAN        0x70A4B2
#define K_PURPLE      0x6F3D86
#define K_GREEN       0x588D43
#define K_BLUE        0x352879
#define K_YELLOW      0xB8C76F
#define K_ORANGE      0x6F4F25
#define K_BROWN       0x433900
#define K_LIGHT_RED   0x9A6759
#define K_DARK_GREY   0x444444
#define K_GREY        0x6C6C6C
#define K_LIGHT_GREEN 0x9AD284
#define K_LIGHT_BLUE  0x6C5EB5
#define K_LIGHT_GREY  0x959595

/* Screen memory (shared/screen.h), read and written directly: a change shows
 * on screen within one frame (1/60 s). Text cell (col, row) is
 * K_SCREEN_TEXT[row * K_SCREEN_REGS->cols + col]. */
#define K_SCREEN_REGS   ((volatile screen_regs_t *)(uintptr_t)SCREEN_REGS_BASE)
#define K_SCREEN_TEXT   ((volatile screen_cell_t *)(uintptr_t)SCREEN_TEXT_BASE)
#define K_SCREEN_BITMAP ((volatile uint32_t *)(uintptr_t)SCREEN_BITMAP_BASE)

/**
 * Ends the program.
 *
 * @param code  the exit code
 */
__attribute__((noreturn)) static inline void k_exit(int code) {
    KERNAL_FUNCTION(void, KERNAL_EXIT, (int))(code);
    __builtin_unreachable();
}

/**
 * Prints a character at the cursor ('\n' starts a new line).
 *
 * @param c  the character
 */
static inline void k_putchar(int c) {
    KERNAL_FUNCTION(void, KERNAL_PUTCHAR, (int))(c);
}

/**
 * Prints a string at the cursor.
 *
 * @param s  NUL-terminated string
 */
static inline void k_puts(const char *s) {
    KERNAL_FUNCTION(void, KERNAL_PUTS, (const char *))(s);
}

/**
 * Clears the screen in the current colours; the cursor goes to the top left.
 */
static inline void k_clear(void) {
    KERNAL_FUNCTION(void, KERNAL_CLEAR, (void))();
}

/**
 * Where the cursor is.
 *
 * @param col  receives the column, from 0
 * @param row  receives the row, from 0
 */
static inline void k_cursor_get(int *col, int *row) {
    KERNAL_FUNCTION(void, KERNAL_CURSOR_GET, (int *, int *))(col, row);
}

/**
 * Moves the cursor.
 *
 * @param col  column, from 0
 * @param row  row, from 0
 * @return     0, or -1 if the position is off screen
 */
static inline int k_cursor_set(int col, int row) {
    return KERNAL_FUNCTION(int, KERNAL_CURSOR_SET, (int, int))(col, row);
}

/**
 * Shows or hides the text cursor; hidden, it does not show even while a
 * line is typed.
 *
 * @param show  1 to show it, 0 to hide it, -1 to leave it as it is
 * @return      1 if it showed before, else 0
 */
static inline int k_cursor_show(int show) {
    return KERNAL_FUNCTION(int, KERNAL_CURSOR_SHOW, (int))(show);
}

/**
 * Keeps text to some rows of the screen shown, as VIEW PRINT: text printed
 * on the bottom one scrolls only these rows. The cursor does not move.
 * The rows are the whole screen again when the program ends.
 *
 * @param top     the first row, from 0
 * @param bottom  the last
 * @return        0, or KERNAL_ERR_BAD_ARGUMENT if they are not rows of
 *                the screen, top first
 */
static inline int64_t k_text_view(uint32_t top, uint32_t bottom) {
    return KERNAL_FUNCTION(int64_t, KERNAL_TEXT_VIEW, (uint32_t, uint32_t))(top, bottom);
}

/**
 * Clears some rows of the screen shown, in the text colours, and moves the
 * cursor to the start of the first.
 *
 * @param top     the first row, from 0
 * @param bottom  the last
 * @return        0, or KERNAL_ERR_BAD_ARGUMENT if they are not rows of
 *                the screen, top first
 */
static inline int64_t k_text_clear(uint32_t top, uint32_t bottom) {
    return KERNAL_FUNCTION(int64_t, KERNAL_TEXT_CLEAR, (uint32_t, uint32_t))(top, bottom);
}

/**
 * Reads a cell of the text the program prints to: text memory, or in a
 * bitmap mode the text of the work page.
 *
 * @param col   the column, from 0
 * @param row   the row, from 0
 * @param cell  receives the cell's character and colours
 * @return      0, or KERNAL_ERR_BAD_ARGUMENT for a cell off the grid
 */
static inline int64_t k_text_get(uint32_t col, uint32_t row, screen_cell_t *cell) {
    return KERNAL_FUNCTION(int64_t, KERNAL_TEXT_GET,
                           (uint32_t, uint32_t, screen_cell_t *))(col, row, cell);
}

/**
 * Sets the colours for text printed from now on.
 *
 * @param fg  text colour, 0x00RRGGBB (such as K_WHITE)
 * @param bg  background colour, 0x00RRGGBB
 */
static inline void k_color(uint32_t fg, uint32_t bg) {
    KERNAL_FUNCTION(void, KERNAL_COLOR, (uint32_t, uint32_t))(fg, bg);
}

/**
 * Waits for a key, with the cursor blinking.
 *
 * @return  an ASCII character or a KEY_* code
 */
static inline int k_getkey(void) {
    return KERNAL_FUNCTION(int, KERNAL_GETKEY, (void))();
}

/**
 * The next key pressed, without waiting.
 *
 * @return  an ASCII character, a KEY_* code, or KEY_NONE
 */
static inline int k_trykey(void) {
    return KERNAL_FUNCTION(int, KERNAL_TRYKEY, (void))();
}

/**
 * Whether a key is held down now, for games. No key is while another
 * screen is on the monitor.
 *
 * @param scancode  the key, by its number in scancode set 1 (FreeBASIC's SC_ values)
 * @return          1 if it is, else 0
 */
static inline int k_key_down(uint32_t scancode) {
    return KERNAL_FUNCTION(int, KERNAL_KEY_DOWN, (uint32_t))(scancode);
}

/**
 * Where the mouse is. From the first call on its pointer shows, until the
 * program ends or calls k_mouse_end.
 *
 * @param out  receives it (shared/kernal.h)
 * @return     0, or KERNAL_ERR_NO_MOUSE if there is none, or another
 *             screen is on the monitor
 */
static inline int64_t k_mouse_get(kernal_mouse_t *out) {
    return KERNAL_FUNCTION(int64_t, KERNAL_MOUSE_GET, (kernal_mouse_t *))(out);
}

/**
 * Moves the mouse, and shows or hides its pointer.
 *
 * @param x        where to, as k_mouse_get tells it, or KERNAL_MOUSE_KEEP
 * @param y        the same
 * @param visible  1 to show the pointer, 0 to hide it, -1 to leave it
 * @param clip     1 or 0, which k_mouse_get then tells; -1 to leave it
 * @return         0, or KERNAL_ERR_NO_MOUSE
 */
static inline int64_t k_mouse_set(int32_t x, int32_t y, int32_t visible, int32_t clip) {
    return KERNAL_FUNCTION(int64_t, KERNAL_MOUSE_SET,
                           (int32_t, int32_t, int32_t, int32_t))(x, y, visible, clip);
}

/**
 * Takes the mouse's pointer off the screen.
 */
static inline void k_mouse_end(void) {
    KERNAL_FUNCTION(void, KERNAL_MOUSE_END, (void))();
}

/**
 * Lets the user type a line with the screen editor, from the cursor on (a
 * prompt printed before is not part of it), until RETURN.
 *
 * @param buf    receives the line, NUL-terminated
 * @param size   size of buf
 * @param flags  0, or KERNAL_READLINE_STOP to let STOP (CTRL+ESC) end the
 *               typing (for BASIC's INPUT: STOP ends a .PRG anyway); with
 *               KERNAL_READLINE_STAY the cursor stays just after the text;
 *               with KERNAL_READLINE_TAB, TAB at the end of the line ends
 *               the typing too, leaving the cursor and the text up to it in
 *               buf; KERNAL_READLINE_MORE goes on with that line, typing
 *               buf's text in first
 * @return       the line's length, -1 if buf is not writable,
 *               KERNAL_ERR_STOPPED if STOP ended the typing, or
 *               KERNAL_ERR_TAB if TAB did
 */
static inline int k_readline(char *buf, int size, int flags) {
    return KERNAL_FUNCTION(int, KERNAL_READLINE, (char *, int, int))(buf, size, flags);
}

/**
 * The 60 Hz tick counter since boot, like the C64's TI.
 *
 * @return  ticks
 */
static inline uint64_t k_ticks(void) {
    return KERNAL_FUNCTION(uint64_t, KERNAL_TICKS, (void))();
}

/* ---- Files and drives -----------------------------------------------------
 * Paths are on the selected drive, from its current directory unless they
 * start with '/', with '/' between names. Calls that fail return a negative
 * KERNAL_ERR_* code. New files and directories get 8.3 names. A file open
 * for writing can be open only once; closing it saves it. Handles still
 * open when the program ends are closed. */

/**
 * Opens a file for reading.
 *
 * @param path  the file's path
 * @return      a handle (1 or more), or a KERNAL_ERR_* code
 */
static inline int64_t k_open(const char *path) {
    return KERNAL_FUNCTION(int64_t, KERNAL_OPEN, (const char *))(path);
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
    return KERNAL_FUNCTION(int64_t, KERNAL_READ, (int64_t, void *, uint64_t))(handle, buf, size);
}

/**
 * Moves the position in an open file.
 *
 * @param handle    from k_open
 * @param position  bytes from the start, at most the file's size
 * @return          0, or a KERNAL_ERR_* code
 */
static inline int64_t k_seek(int64_t handle, uint64_t position) {
    return KERNAL_FUNCTION(int64_t, KERNAL_SEEK, (int64_t, uint64_t))(handle, position);
}

/**
 * Closes a file or directory handle.
 *
 * @param handle  from k_open or k_opendir
 * @return        0, or KERNAL_ERR_BAD_HANDLE
 */
static inline int64_t k_close(int64_t handle) {
    return KERNAL_FUNCTION(int64_t, KERNAL_CLOSE, (int64_t))(handle);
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
    return KERNAL_FUNCTION(int64_t, KERNAL_STAT, (const char *, kernal_file_info_t *))(path, info);
}

/**
 * Opens a directory to go through its entries with k_readdir.
 *
 * @param path  the directory ("" for the current one)
 * @return      a handle, or a KERNAL_ERR_* code
 */
static inline int64_t k_opendir(const char *path) {
    return KERNAL_FUNCTION(int64_t, KERNAL_OPENDIR, (const char *))(path);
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
    return KERNAL_FUNCTION(int64_t, KERNAL_READDIR, (int64_t, kernal_file_info_t *))(handle, info);
}

/**
 * Changes the selected drive's current directory, as CHDIR and @CD do.
 *
 * @param path  the new directory
 * @return      0, or a KERNAL_ERR_* code
 */
static inline int64_t k_chdir(const char *path) {
    return KERNAL_FUNCTION(int64_t, KERNAL_CHDIR, (const char *))(path);
}

/**
 * The selected drive's current directory, such as "/" or "/GAMES".
 *
 * @param buf   receives the path, NUL-terminated
 * @param size  size of buf (KERNAL_NAME_MAX + 1 is always enough)
 * @return      the path's length, or a KERNAL_ERR_* code
 */
static inline int64_t k_getcwd(char *buf, uint64_t size) {
    return KERNAL_FUNCTION(int64_t, KERNAL_GETCWD, (char *, uint64_t))(buf, size);
}

/**
 * The selected drive.
 *
 * @return  its device number (8, 9, ...), or KERNAL_ERR_NO_DRIVE
 */
static inline int64_t k_drive_get(void) {
    return KERNAL_FUNCTION(int64_t, KERNAL_DRIVE_GET, (void))();
}

/**
 * Selects a drive by its device number, as @#9 does. It stays selected
 * after the program.
 *
 * @param device  the drive's device number
 * @return        0, or KERNAL_ERR_NO_DRIVE
 */
static inline int64_t k_drive_set(int device) {
    return KERNAL_FUNCTION(int64_t, KERNAL_DRIVE_SET, (int))(device);
}

/**
 * Describes a drive: its size, free space and label. Going from device 8
 * up until KERNAL_ERR_NO_DRIVE lists all drives.
 *
 * @param device  the drive's device number
 * @param info    receives the description
 * @return        0, or a KERNAL_ERR_* code
 */
static inline int64_t k_drive_info(int device, kernal_drive_info_t *info) {
    return KERNAL_FUNCTION(int64_t, KERNAL_DRIVE_INFO, (int, kernal_drive_info_t *))(device, info);
}

/**
 * Opens a file for reading, writing or both. To write, a missing file is
 * created (in a directory that exists).
 *
 * @param path  the file's path
 * @param mode  KERNAL_MODE_READ (as k_open), KERNAL_MODE_WRITE (an
 *              existing file is emptied), KERNAL_MODE_APPEND (every write
 *              goes to the end) or KERNAL_MODE_UPDATE (read and write)
 * @return      a handle (1 or more), or a KERNAL_ERR_* code
 */
static inline int64_t k_open_mode(const char *path, int mode) {
    return KERNAL_FUNCTION(int64_t, KERNAL_OPEN_MODE, (const char *, int))(path, mode);
}

/**
 * Writes to an open file from its position on (k_seek moves it, up to the
 * end of the file), making the file longer if it goes past the end.
 *
 * @param handle  from k_open_mode, not opened for reading only
 * @param buf     the data
 * @param size    its length
 * @return        bytes written (fewer than size only when the drive is
 *                full), or a KERNAL_ERR_* code
 */
static inline int64_t k_write(int64_t handle, const void *buf, uint64_t size) {
    return KERNAL_FUNCTION(int64_t, KERNAL_WRITE, (int64_t, const void *, uint64_t))(handle, buf,
                                                                                     size);
}

/**
 * Deletes a file. It must not be open or read-only.
 *
 * @param path  the file's path
 * @return      0, or a KERNAL_ERR_* code
 */
static inline int64_t k_delete(const char *path) {
    return KERNAL_FUNCTION(int64_t, KERNAL_DELETE, (const char *))(path);
}

/**
 * Renames a file or directory, and moves it if the new path is in another
 * directory of the same drive.
 *
 * @param from  its path
 * @param to    its new path: the directory must exist, the name must not
 * @return      0, or a KERNAL_ERR_* code
 */
static inline int64_t k_rename(const char *from, const char *to) {
    return KERNAL_FUNCTION(int64_t, KERNAL_RENAME, (const char *, const char *))(from, to);
}

/**
 * Makes a directory.
 *
 * @param path  its path: the directory it goes in must exist
 * @return      0, or a KERNAL_ERR_* code
 */
static inline int64_t k_mkdir(const char *path) {
    return KERNAL_FUNCTION(int64_t, KERNAL_MKDIR, (const char *))(path);
}

/**
 * Removes an empty directory that is not a current directory.
 *
 * @param path  its path
 * @return      0, or a KERNAL_ERR_* code
 */
static inline int64_t k_rmdir(const char *path) {
    return KERNAL_FUNCTION(int64_t, KERNAL_RMDIR, (const char *))(path);
}

/**
 * Reads the real-time clock: the date and the time of day.
 *
 * @param now  filled in
 * @return     0, or a KERNAL_ERR_* code
 */
static inline int64_t k_clock(kernal_clock_t *now) {
    return KERNAL_FUNCTION(int64_t, KERNAL_CLOCK, (kernal_clock_t *))(now);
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
    int64_t end = KERNAL_FUNCTION(int64_t, KERNAL_MEM_GROW, (int64_t))(bytes);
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
    return KERNAL_FUNCTION(int64_t, KERNAL_MEM_INFO, (kernal_mem_info_t *))(info);
}

/**
 * Runs a program (.PRG) from the selected drive and comes back when it
 * ends. "HELLO" also finds HELLO.PRG. Its open files are its own; the
 * caller's stay open.
 *
 * @param path  the program's path
 * @param info  receives its exit code, or how it crashed
 * @return      0 if it ran (exited or crashed), else a KERNAL_ERR_* code
 */
static inline int64_t k_run(const char *path, kernal_run_info_t *info) {
    return KERNAL_FUNCTION(int64_t, KERNAL_RUN, (const char *, kernal_run_info_t *))(path, info);
}

/* ---- Sound ---------------------------------------------------------------- */

/**
 * Plays a plain tone, in place of the one that plays, if any. Returns at
 * once; the tone ends with the program at the latest. Without sound
 * hardware nothing is heard.
 *
 * @param hz  its pitch, 20 to 20000
 * @param ms  how long, in milliseconds; 0: silence, whatever the pitch
 * @return    0, or KERNAL_ERR_BAD_ARGUMENT for another pitch
 */
static inline int64_t k_sound(uint32_t hz, uint32_t ms) {
    return KERNAL_FUNCTION(int64_t, KERNAL_SOUND, (uint32_t, uint32_t))(hz, ms);
}

/**
 * Adds music to a track, behind what is waiting on it, and returns at once.
 * The 16 tracks play side by side; each has room for 512 messages.
 *
 * @param track   the track, 0 to KERNAL_TRACKS - 1
 * @param events  the MIDI messages (shared/kernal.h)
 * @param count   how many
 * @return        how many were taken, fewer if the track is full, or
 *                KERNAL_ERR_BAD_ARGUMENT
 */
static inline int64_t k_play(uint32_t track, const kernal_midi_t *events, uint64_t count) {
    return KERNAL_FUNCTION(int64_t, KERNAL_PLAY,
                           (uint32_t, const kernal_midi_t *, uint64_t))(track, events, count);
}

/**
 * Plays a file, a tune (.MID) or recorded sound (.WAV), in the background.
 * A tune comes in place of the one that plays, if any; of recorded sounds
 * eight can play at once.
 *
 * @param path  the file
 * @return      0, or a KERNAL_ERR_* code: KERNAL_ERR_NOT_SOUND for another
 *              kind of file
 */
static inline int64_t k_play_file(const char *path) {
    return KERNAL_FUNCTION(int64_t, KERNAL_PLAY_FILE, (const char *))(path);
}

/**
 * How much music is waiting on a track, or how many files play.
 *
 * @param track  the track, 0 to KERNAL_TRACKS - 1; KERNAL_TRACKS: the files
 * @return       how many MIDI messages or files, 0 once all has ended, or
 *               KERNAL_ERR_BAD_ARGUMENT
 */
static inline int64_t k_playing(uint32_t track) {
    return KERNAL_FUNCTION(int64_t, KERNAL_PLAYING, (uint32_t))(track);
}

/**
 * Ends all that plays, music and tone, and makes every channel a piano
 * again.
 *
 * @return  0
 */
static inline int64_t k_silence(void) {
    return KERNAL_FUNCTION(int64_t, KERNAL_SILENCE, (void))();
}

/* ---- Graphics -------------------------------------------------------------
 * Like the C64's VIC-II, the screen shows either text or a bitmap. Each keeps
 * its contents while the other is shown, and both can be drawn on at any
 * time. The program picks the bitmap's size and depth with k_gfx_set (as
 * FreeBASIC's SCREENRES); the kernel scales it up to fill the screen.
 * Colours are palette indexes in an 8-bit bitmap (the palette is in the
 * screen registers), otherwise 0x00RRGGBB. While the bitmap is shown, text
 * printed with k_putchar and friends is drawn into it with the 8x8 font.
 * The KERNAL only sets the mode and the bitmap's size; the program draws
 * into the bitmap itself, with src/gfx on the surface k_gfx_surface gives,
 * or through K_SCREEN_BITMAP directly. When the program ends, the
 * screen goes back to the mode and bitmap size its caller had: READY. is
 * always text. */

/**
 * Shows text or the bitmap.
 *
 * @param mode  SCREEN_MODE_TEXT or SCREEN_MODE_BITMAP
 * @return      0, or KERNAL_ERR_BAD_ARGUMENT, or KERNAL_ERR_NO_MEMORY if
 *              the kernel has no bitmap
 */
static inline int64_t k_gfx_mode(int mode) {
    return KERNAL_FUNCTION(int64_t, KERNAL_GFX_MODE, (int))(mode);
}

/**
 * Gives the bitmap a new size, depth and number of pages. The new pages
 * are black (an 8-bit bitmap gets the default palette), page 0 is the work
 * and the visible page (the screen registers' work_page and visible_page),
 * and text starts white on black. It does not show it:
 * k_gfx_mode(SCREEN_MODE_BITMAP) does.
 *
 * @param width   pixels across, SCREEN_BITMAP_MIN to SCREEN_BITMAP_MAX
 * @param height  pixels down, the same
 * @param depth   bits per pixel: 8, 16 or 32
 * @param pages   1 to SCREEN_PAGES_MAX, all within SCREEN_BITMAP_ROOM
 * @return        0, KERNAL_ERR_BAD_ARGUMENT, or KERNAL_ERR_NO_MEMORY (the
 *                old bitmap stays)
 */
static inline int64_t k_gfx_set(uint32_t width, uint32_t height, uint32_t depth, uint32_t pages) {
    return KERNAL_FUNCTION(int64_t, KERNAL_GFX_SET,
                           (uint32_t, uint32_t, uint32_t, uint32_t))(width, height, depth, pages);
}

/**
 * Copies the text printed into one page of the bitmap onto another. The
 * pixels are in the program's memory: it copies them itself.
 *
 * @param from  the page copied
 * @param to    the page copied onto
 * @return      0, or KERNAL_ERR_BAD_ARGUMENT if either is not a page
 */
static inline int64_t k_text_copy(uint32_t from, uint32_t to) {
    return KERNAL_FUNCTION(int64_t, KERNAL_TEXT_COPY, (uint32_t, uint32_t))(from, to);
}

/**
 * Waits for the next frame: what screen memory held is on the screen (a
 * visible page set before shows), and a new frame's time begins.
 *
 * @return  0
 */
static inline int64_t k_gfx_sync(void) {
    return KERNAL_FUNCTION(int64_t, KERNAL_GFX_SYNC, (void))();
}

/**
 * Describes the screen: the bitmap's size and depth, the text grid's size,
 * and the mode shown now.
 *
 * @param info  receives the description
 * @return      0, or KERNAL_ERR_BAD_ARGUMENT
 */
static inline int64_t k_gfx_info(kernal_gfx_info_t *info) {
    return KERNAL_FUNCTION(int64_t, KERNAL_GFX_INFO, (kernal_gfx_info_t *))(info);
}

/**
 * Describes the bitmap as a surface to draw on with src/gfx (gfx_plot,
 * gfx_line, gfx_fill, gfx_point, ...), which writes the pixels at
 * SCREEN_BITMAP_BASE directly. Ask again after k_gfx_set: the size, depth
 * and pitch change with it.
 *
 * @param s  receives the surface; pixels is NULL if there is no bitmap
 * @return   0, or KERNAL_ERR_BAD_ARGUMENT
 */
static inline int64_t k_gfx_surface(gfx_surface_t *s) {
    kernal_gfx_info_t info;
    int64_t           r = k_gfx_info(&info);
    if (r < 0) {
        return r;
    }

    /* The work page: where the text goes, and drawing with it. */
    const volatile screen_regs_t *regs = (const volatile screen_regs_t *)SCREEN_REGS_BASE;
    uint64_t                      page = regs->work_page < info.pages ? regs->work_page : 0;
    *s = (gfx_surface_t){
        .pixels =
            info.height ? (uint8_t *)(uintptr_t)(SCREEN_BITMAP_BASE + page * info.page_size) : NULL,
        .width  = info.width,
        .height = info.height,
        .depth  = info.depth,
        .pitch  = info.pitch,
    };
    return 0;
}

/* ---- Hardware ------------------------------------------------------------ */

/**
 * How many devices of a kind there are, and a description of one of them:
 * the data BASIC's SHOW DRIVES, SHOW PCI, SHOW USB and SHOW DISPLAYS lay out. Ask for
 * index 0 to learn the count, then for the others.
 *
 * @param kind   KERNAL_DEVICE_DISK, _PCI, _USB, _DISPLAY or _USB_HOST (only counted)
 * @param index  which device, from 0; past the last, info is only cleared
 * @param info   receives the description (shared/kernal.h)
 * @return       the number of devices of that kind, or KERNAL_ERR_BAD_ARGUMENT
 */
static inline int64_t k_device(int kind, uint64_t index, kernal_device_info_t *info) {
    return KERNAL_FUNCTION(int64_t, KERNAL_DEVICE,
                           (int, uint64_t, kernal_device_info_t *))(kind, index, info);
}

/**
 * How many displays there are, and the modes of one of them: the data
 * BASIC's SHOW DISPLAY and SCREENLIST use. Display n is the same as
 * k_device's KERNAL_DEVICE_DISPLAY n.
 *
 * @param index  which display, from 0; past the last, info is only cleared
 * @param info   receives its modes (shared/kernal.h)
 * @return       the number of displays
 */
static inline int64_t k_display(uint64_t index, kernal_display_info_t *info) {
    return KERNAL_FUNCTION(int64_t, KERNAL_DISPLAY, (uint64_t, kernal_display_info_t *))(index,
                                                                                         info);
}

#endif
