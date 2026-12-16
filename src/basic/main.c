/*
 * SIXTYFOUR OS BASIC, the READY. prompt (session.h does the work). This file
 * is the machine: the io hooks the interpreter uses, made of KERNAL calls
 * and the screen registers. BASIC is the kernel's "ROM": the loader reads
 * it and the kernel runs it at start-up, at MEMMAP_ROM_BASE, outside the
 * program area, so it can run programs (docs/memory-map.md).
 */
#include "sdk/sixtyfour.h"
#include "basic/complete.h"
#include "basic/session.h"

#define LINE_MAX 1024 /* as KERNAL_READLINE's limit: a line may run over several screen rows */

#define BASIC_AREA 0x01000000ULL
#define BASIC_SIZE 0x04000000ULL /* 64 MiB */

static session_t session;

/* The BASIC area's parts; the heap gets the rest, about 24 MiB. */
static const session_sizes_t sizes = {
    .symbols = 0x00400000, /* 4 MiB */
    .line    = 0x00400000, /* 4 MiB */
    .text    = 0x00800000, /* 8 MiB */
    .program = 0x01800000, /* 24 MiB */
};

/**
 * Prints text at the cursor.
 *
 * @param io      the machine
 * @param text    the text
 * @param length  its length
 */
static void io_write(basic_io_t *io, const char *text, uint32_t length) {
    (void)io;
    for (uint32_t i = 0; i < length; i++) {
        k_putchar((uint8_t)text[i]);
    }
}

/**
 * Lets the user type a line with the screen editor.
 *
 * @param io    the machine
 * @param buf   receives the line
 * @param size  size of buf
 * @param stay  leave the cursor just after the text, not on the next row
 * @return      its length, or KERNAL_ERR_STOPPED for STOP (CTRL+ESC)
 */
static int io_read_line(basic_io_t *io, char *buf, int size, bool stay) {
    (void)io;
    return k_readline(buf, size, KERNAL_READLINE_STOP | (stay ? KERNAL_READLINE_STAY : 0));
}

/**
 * Waits for a key.
 *
 * @param io  the machine
 * @return    the key
 */
static int io_get_key(basic_io_t *io) {
    (void)io;
    return k_getkey();
}

/**
 * The key pressed, without waiting.
 *
 * @param io  the machine
 * @return    the key, or KEY_NONE
 */
static int io_try_key(basic_io_t *io) {
    (void)io;
    return k_trykey();
}

/**
 * Whether a key is held down.
 *
 * @param io        the machine
 * @param scancode  the key, in scancode set 1
 * @return          true if it is
 */
static bool io_key_down(basic_io_t *io, uint32_t scancode) {
    (void)io;
    return k_key_down(scancode) != 0;
}

/**
 * Where the mouse is.
 *
 * @param io   the machine
 * @param out  receives it
 * @return     0, or an error
 */
static int64_t io_mouse_get(basic_io_t *io, kernal_mouse_t *out) {
    (void)io;
    return k_mouse_get(out);
}

/**
 * Moves the mouse.
 *
 * @param io       the machine
 * @param x        where to
 * @param y        the same
 * @param visible  whether its pointer shows
 * @param clip     whether it is kept to the screen
 * @return         0, or an error
 */
static int64_t io_mouse_set(basic_io_t *io, int32_t x, int32_t y, int32_t visible, int32_t clip) {
    (void)io;
    return k_mouse_set(x, y, visible, clip);
}

/**
 * Takes the mouse pointer away.
 *
 * @param io  the machine
 */
static void io_mouse_end(basic_io_t *io) {
    (void)io;
    k_mouse_end();
}

/**
 * Where the cursor is.
 *
 * @param io   the machine
 * @param col  receives the column
 * @param row  receives the row
 */
static void io_cursor_get(basic_io_t *io, int *col, int *row) {
    (void)io;
    k_cursor_get(col, row);
}

/**
 * Moves the cursor.
 *
 * @param io   the machine
 * @param col  the column
 * @param row  the row
 * @return     0, or -1 off the screen
 */
static int io_cursor_set(basic_io_t *io, int col, int row) {
    (void)io;
    return k_cursor_set(col, row);
}

/**
 * Shows or hides the cursor.
 *
 * @param io    unused
 * @param show  1 to show it, 0 to hide it, -1 to leave it
 * @return      1 if it showed before, else 0
 */
static int io_cursor_show(basic_io_t *io, int show) {
    (void)io;
    return k_cursor_show(show);
}

/**
 * Keeps text to some rows of the screen.
 *
 * @param io      unused
 * @param top     the first row, from 0
 * @param bottom  the last
 * @return        0, or a KERNAL_ERR_* code
 */
static int64_t io_text_view(basic_io_t *io, uint32_t top, uint32_t bottom) {
    (void)io;
    return k_text_view(top, bottom);
}

/**
 * Clears some rows of the screen; the cursor goes to the first.
 *
 * @param io      unused
 * @param top     the first row, from 0
 * @param bottom  the last
 * @return        0, or a KERNAL_ERR_* code
 */
static int64_t io_text_clear(basic_io_t *io, uint32_t top, uint32_t bottom) {
    (void)io;
    return k_text_clear(top, bottom);
}

/**
 * The text grid's size, as the console uses it: text memory's, or with a
 * bitmap shown its 8x8 cells' (drivers/video, bitmap_cols).
 *
 * @param io    the machine
 * @param cols  receives the columns
 * @param rows  receives the rows
 */
static void io_screen_size(basic_io_t *io, int *cols, int *rows) {
    (void)io;
    kernal_gfx_info_t info;
    k_gfx_info(&info);
    bool bitmap = info.mode == SCREEN_MODE_BITMAP;
    *cols       = (int)(bitmap ? info.width / 8 : info.cols);
    *rows       = (int)(bitmap ? info.height / 8 : info.rows);
}

/**
 * Clears the screen.
 *
 * @param io  the machine
 */
static void io_clear(basic_io_t *io) {
    (void)io;
    k_clear();
}

/**
 * Sets the text colours.
 *
 * @param io  the machine
 * @param fg  the text colour
 * @param bg  the background colour
 */
static void io_colors(basic_io_t *io, uint32_t fg, uint32_t bg) {
    (void)io;
    k_color(fg, bg);
}

/**
 * Reads a cell of the text printed.
 *
 * @param io    the machine
 * @param col   the column, from 0
 * @param row   the row, from 0
 * @param cell  receives the cell
 * @return      0, or KERNAL_ERR_BAD_ARGUMENT off the grid
 */
static int64_t io_text_get(basic_io_t *io, uint32_t col, uint32_t row, screen_cell_t *cell) {
    (void)io;
    return k_text_get(col, row, cell);
}

/**
 * Sets the border colour, in the screen registers.
 *
 * @param io      the machine
 * @param colour  the colour
 */
static void io_border(basic_io_t *io, uint32_t colour) {
    (void)io;
    K_SCREEN_REGS->border = colour;
}

/**
 * The 60 Hz tick counter.
 *
 * @param io  the machine
 * @return    the ticks since start-up
 */
static uint64_t io_ticks(basic_io_t *io) {
    (void)io;
    return k_ticks();
}

/**
 * Reads the real-time clock.
 *
 * @param io   unused
 * @param now  filled in
 */
static void io_clock(basic_io_t *io, kernal_clock_t *now) {
    (void)io;
    k_clock(now);
}

/**
 * Whether a range lies inside a window of memory.
 *
 * @param address  the range's start
 * @param size     its length
 * @param base     the window's start
 * @param room     its length
 * @return         true if it does
 */
static bool inside(uint64_t address, uint64_t size, uint64_t base, uint64_t room) {
    return address >= base && size <= room && address - base <= room - size;
}

/**
 * The memory PEEK and POKE may reach: the BASIC area, the screen
 * registers, and as much of text memory and the bitmap as is in use (the
 * rest is not mapped).
 *
 * @param io       the machine
 * @param address  the address
 * @param size     how many bytes
 * @return         a pointer to them, or NULL if they are outside
 */
static uint8_t *io_memory(basic_io_t *io, uint64_t address, uint64_t size) {
    (void)io;
    const volatile screen_regs_t *regs = K_SCREEN_REGS;
    uint64_t                      text = (uint64_t)regs->cols * regs->rows * sizeof(screen_cell_t);
    uint64_t                      bmp  = (uint64_t)regs->height * regs->pitch;

    bool ok = inside(address, size, BASIC_AREA, BASIC_SIZE)
              || inside(address, size, SCREEN_REGS_BASE, 4096)
              || inside(address, size, SCREEN_TEXT_BASE, text)
              || inside(address, size, SCREEN_BITMAP_BASE, bmp);
    return ok ? (uint8_t *)(uintptr_t)address : NULL;
}

/**
 * Opens a file, to read or to write.
 *
 * @param io    the machine
 * @param path  its path
 * @param mode  KERNAL_MODE_*
 * @return      a handle, or a KERNAL_ERR_* code
 */
static int64_t io_open(basic_io_t *io, const char *path, int mode) {
    (void)io;
    return k_open_mode(path, mode);
}

/**
 * Writes to a file.
 *
 * @param io      the machine
 * @param handle  the file
 * @param buf     the bytes
 * @param size    how many
 * @return        bytes written, or a KERNAL_ERR_* code
 */
static int64_t io_write_file(basic_io_t *io, int64_t handle, const void *buf, uint64_t size) {
    (void)io;
    return k_write(handle, buf, size);
}

/**
 * Deletes a file.
 *
 * @param io    the machine
 * @param path  its path
 * @return      0, or a KERNAL_ERR_* code
 */
static int64_t io_kill(basic_io_t *io, const char *path) {
    (void)io;
    return k_delete(path);
}

/**
 * Renames or moves a file or directory.
 *
 * @param io    the machine
 * @param from  its path
 * @param to    its new path
 * @return      0, or a KERNAL_ERR_* code
 */
static int64_t io_rename(basic_io_t *io, const char *from, const char *to) {
    (void)io;
    return k_rename(from, to);
}

/**
 * Makes a directory.
 *
 * @param io    the machine
 * @param path  its path
 * @return      0, or a KERNAL_ERR_* code
 */
static int64_t io_mkdir(basic_io_t *io, const char *path) {
    (void)io;
    return k_mkdir(path);
}

/**
 * Removes an empty directory.
 *
 * @param io    the machine
 * @param path  its path
 * @return      0, or a KERNAL_ERR_* code
 */
static int64_t io_rmdir(basic_io_t *io, const char *path) {
    (void)io;
    return k_rmdir(path);
}

/**
 * Reads from a file.
 *
 * @param io      the machine
 * @param handle  the file
 * @param buf     receives the bytes
 * @param size    how many at most
 * @return        bytes read, 0 at the end, or a KERNAL_ERR_* code
 */
static int64_t io_read(basic_io_t *io, int64_t handle, void *buf, uint64_t size) {
    (void)io;
    return k_read(handle, buf, size);
}

/**
 * Moves an open file's position, as k_seek: at most to its end.
 *
 * @param io        the machine
 * @param handle    the file
 * @param position  bytes from its start
 * @return          0, or a KERNAL_ERR_* code
 */
static int64_t io_seek(basic_io_t *io, int64_t handle, uint64_t position) {
    (void)io;
    return k_seek(handle, position);
}

/**
 * Closes a file or directory.
 *
 * @param io      the machine
 * @param handle  the handle
 * @return        0, or a KERNAL_ERR_* code
 */
static int64_t io_close(basic_io_t *io, int64_t handle) {
    (void)io;
    return k_close(handle);
}

/**
 * Describes a file or directory.
 *
 * @param io    the machine
 * @param path  its path
 * @param info  receives its size, attributes and name
 * @return      0, or a KERNAL_ERR_* code
 */
static int64_t io_stat(basic_io_t *io, const char *path, kernal_file_info_t *info) {
    (void)io;
    return k_stat(path, info);
}

/**
 * Opens a directory.
 *
 * @param io    the machine
 * @param path  its path
 * @return      a handle, or a KERNAL_ERR_* code
 */
static int64_t io_opendir(basic_io_t *io, const char *path) {
    (void)io;
    return k_opendir(path);
}

/**
 * The next entry of a directory.
 *
 * @param io      the machine
 * @param handle  the directory
 * @param info    receives the entry
 * @return        1, 0 after the last, or a KERNAL_ERR_* code
 */
static int64_t io_readdir(basic_io_t *io, int64_t handle, kernal_file_info_t *info) {
    (void)io;
    return k_readdir(handle, info);
}

/**
 * Changes the current directory.
 *
 * @param io    the machine
 * @param path  the new one
 * @return      0, or a KERNAL_ERR_* code
 */
static int64_t io_chdir(basic_io_t *io, const char *path) {
    (void)io;
    return k_chdir(path);
}

/**
 * The current directory.
 *
 * @param io    the machine
 * @param buf   receives its path
 * @param size  size of buf
 * @return      the path's length, or a KERNAL_ERR_* code
 */
static int64_t io_getcwd(basic_io_t *io, char *buf, uint64_t size) {
    (void)io;
    return k_getcwd(buf, size);
}

/**
 * The selected drive.
 *
 * @param io  the machine
 * @return    its device number, or a KERNAL_ERR_* code
 */
static int64_t io_drive_get(basic_io_t *io) {
    (void)io;
    return k_drive_get();
}

/**
 * Selects a drive.
 *
 * @param io      the machine
 * @param device  its device number
 * @return        0, or a KERNAL_ERR_* code
 */
static int64_t io_drive_set(basic_io_t *io, int device) {
    (void)io;
    return k_drive_set(device);
}

/**
 * Describes a drive.
 *
 * @param io      the machine
 * @param device  its device number
 * @param info    receives the description
 * @return        0, or a KERNAL_ERR_* code
 */
static int64_t io_drive_info(basic_io_t *io, int device, kernal_drive_info_t *info) {
    (void)io;
    return k_drive_info(device, info);
}

/**
 * Runs a native program.
 *
 * @param io    the machine
 * @param path  its file
 * @param info  receives how it ended
 * @return      0, or a KERNAL_ERR_* code
 */
static int64_t io_run(basic_io_t *io, const char *path, kernal_run_info_t *info) {
    (void)io;
    return k_run(path, info);
}

/**
 * Describes hardware.
 *
 * @param io     the machine
 * @param kind   KERNAL_DEVICE_*
 * @param index  which device
 * @param info   receives the description
 * @return       the number of devices of that kind, or a KERNAL_ERR_* code
 */
static int64_t io_device(basic_io_t *io, int kind, uint64_t index, kernal_device_info_t *info) {
    (void)io;
    return k_device(kind, index, info);
}

/**
 * Describes a display's modes.
 *
 * @param io     the machine
 * @param index  which display
 * @param info   receives its modes
 * @return       the number of displays, or a KERNAL_ERR_* code
 */
static int64_t io_display(basic_io_t *io, uint64_t index, kernal_display_info_t *info) {
    (void)io;
    return k_display(index, info);
}

/**
 * Shows text or the bitmap.
 *
 * @param io    the machine
 * @param mode  SCREEN_MODE_*
 * @return      0, or a KERNAL_ERR_* code
 */
static int64_t io_gfx_mode(basic_io_t *io, int mode) {
    (void)io;
    return k_gfx_mode(mode);
}

/**
 * Gives the bitmap a new size, depth and number of pages.
 *
 * @param io      the machine
 * @param width   pixels across
 * @param height  pixels down
 * @param depth   bits per pixel
 * @param pages   how many pages
 * @return        0, or a KERNAL_ERR_* code
 */
static int64_t io_gfx_set(basic_io_t *io, uint32_t width, uint32_t height, uint32_t depth,
                          uint32_t pages) {
    (void)io;
    return k_gfx_set(width, height, depth, pages);
}

/**
 * Describes the bitmap: its size, depth and pages.
 *
 * @param io    the machine
 * @param info  receives the description
 * @return      0, or a KERNAL_ERR_* code
 */
static int64_t io_gfx_info(basic_io_t *io, kernal_gfx_info_t *info) {
    (void)io;
    return k_gfx_info(info);
}

/**
 * Names the work and the visible page in the screen registers: the
 * kernel's text goes to the one at once, the screen shows the other from
 * the next frame on.
 *
 * @param io       the machine
 * @param work     the work page
 * @param visible  the visible page
 */
static void io_gfx_page(basic_io_t *io, uint32_t work, uint32_t visible) {
    (void)io;
    volatile screen_regs_t *regs = (volatile screen_regs_t *)SCREEN_REGS_BASE;
    regs->work_page              = work;
    regs->visible_page           = visible;
}

/**
 * Copies the text printed into a page of the bitmap onto another.
 *
 * @param io    the machine
 * @param from  the page copied
 * @param to    the page copied onto
 * @return      0, or a KERNAL_ERR_* code
 */
static int64_t io_text_copy(basic_io_t *io, uint32_t from, uint32_t to) {
    (void)io;
    return k_text_copy(from, to);
}

/**
 * Adds music to a track.
 *
 * @param io      the machine
 * @param track   the track
 * @param events  the MIDI messages
 * @param count   how many
 * @return        how many were taken
 */
static int64_t io_play(basic_io_t *io, uint32_t track, const kernal_midi_t *events,
                       uint64_t count) {
    (void)io;
    return k_play(track, events, count);
}

/**
 * Plays a music or sound file.
 *
 * @param io    the machine
 * @param path  the file
 * @return      0, or an error
 */
static int64_t io_play_file(basic_io_t *io, const char *path) {
    (void)io;
    return k_play_file(path);
}

/**
 * How much music is waiting on a track.
 *
 * @param io     the machine
 * @param track  the track
 * @return       how many messages
 */
static int64_t io_playing(basic_io_t *io, uint32_t track) {
    (void)io;
    return k_playing(track);
}

/**
 * Ends all sound.
 *
 * @param io  the machine
 */
static void io_silence(basic_io_t *io) {
    (void)io;
    k_silence();
}

/**
 * Plays a tone.
 *
 * @param io  the machine
 * @param hz  its pitch
 * @param ms  how long
 * @return    0, or an error
 */
static int64_t io_sound(basic_io_t *io, uint32_t hz, uint32_t ms) {
    (void)io;
    return k_sound(hz, ms);
}

/**
 * Waits for the next frame.
 *
 * @param io  the machine
 * @return    0
 */
static int64_t io_gfx_sync(basic_io_t *io) {
    (void)io;
    return k_gfx_sync();
}

/**
 * Describes the bitmap, to draw into.
 *
 * @param io  the machine
 * @param s   receives the surface
 * @return    0, or a KERNAL_ERR_* code
 */
static int64_t io_gfx_surface(basic_io_t *io, gfx_surface_t *s) {
    (void)io;
    return k_gfx_surface(s);
}

/**
 * One colour of the 8-bit palette, from the screen registers.
 *
 * @param io     the machine
 * @param index  which, 0-255
 * @return       the colour, 0x00RRGGBB
 */
static uint32_t io_palette_get(basic_io_t *io, uint32_t index) {
    (void)io;
    return K_SCREEN_REGS->palette[index & 255];
}

/**
 * Changes one colour of the 8-bit palette, in the screen registers.
 *
 * @param io      the machine
 * @param index   which, 0-255
 * @param colour  the colour, 0x00RRGGBB
 */
static void io_palette_set(basic_io_t *io, uint32_t index, uint32_t colour) {
    (void)io;
    K_SCREEN_REGS->palette[index & 255] = colour;
}

static basic_io_t machine = {
    .write       = io_write,
    .read_line   = io_read_line,
    .get_key     = io_get_key,
    .try_key     = io_try_key,
    .key_down    = io_key_down,
    .mouse_get   = io_mouse_get,
    .mouse_set   = io_mouse_set,
    .mouse_end   = io_mouse_end,
    .cursor_get  = io_cursor_get,
    .cursor_set  = io_cursor_set,
    .cursor_show = io_cursor_show,
    .screen_size = io_screen_size,
    .clear       = io_clear,
    .text_view   = io_text_view,
    .text_clear  = io_text_clear,
    .colors      = io_colors,
    .text_get    = io_text_get,
    .border      = io_border,
    .ticks       = io_ticks,
    .clock       = io_clock,
    .memory      = io_memory,
    .open        = io_open,
    .read        = io_read,
    .seek        = io_seek,
    .write_file  = io_write_file,
    .close       = io_close,
    .kill        = io_kill,
    .rename      = io_rename,
    .mkdir       = io_mkdir,
    .rmdir       = io_rmdir,
    .stat        = io_stat,
    .opendir     = io_opendir,
    .readdir     = io_readdir,
    .chdir       = io_chdir,
    .getcwd      = io_getcwd,
    .drive_get   = io_drive_get,
    .drive_set   = io_drive_set,
    .drive_info  = io_drive_info,
    .run         = io_run,
    .device      = io_device,
    .display     = io_display,
    .gfx_mode    = io_gfx_mode,
    .gfx_set     = io_gfx_set,
    .gfx_info    = io_gfx_info,
    .gfx_page    = io_gfx_page,
    .text_copy   = io_text_copy,
    .gfx_sync    = io_gfx_sync,
    .sound       = io_sound,
    .play        = io_play,
    .play_file   = io_play_file,
    .playing     = io_playing,
    .silence     = io_silence,
    .gfx_surface = io_gfx_surface,
    .palette_get = io_palette_get,
    .palette_set = io_palette_set,
};

/**
 * Takes the colours BASIC starts with from the cell under the cursor.
 */
static void take_colours(void) {
    int col, row;
    k_cursor_get(&col, &row);

    screen_cell_t cell;
    if (k_text_get((uint32_t)col, (uint32_t)row, &cell) == 0) {
        machine.fg = cell.fg;
        machine.bg = cell.bg;
    }
}

/**
 * Takes TAB's completion of a line (complete.h): the text to type in after
 * the cursor, or, where several names fit and none adds a letter, those
 * names listed below the line and the line typed again after them.
 *
 * @param line  the line up to the cursor; receives the text to type in
 */
static void complete(char *line) {
    completion_t c;
    if (!complete_line(&machine, line, &c) || c.matches == 0) {
        line[0] = '\0';
        return;
    }
    if (c.add[0] != '\0' || c.matches == 1) {
        uint32_t n = 0;
        for (; c.add[n] && n + 1 < LINE_MAX; n++) {
            line[n] = c.add[n];
        }
        line[n] = '\0';
        return;
    }

    /* The line itself stays in the buffer, to be typed in again. */
    k_putchar('\n');
    complete_list(&machine, line);
}

/**
 * Lets the user type a line at READY.; TAB at its end completes the name
 * being typed (complete) and the typing goes on.
 *
 * @param line  receives the line
 * @return      its length
 */
static int read_ready_line(char *line) {
    int flags = KERNAL_READLINE_TAB;
    for (;;) {
        int length = k_readline(line, LINE_MAX, flags);
        if (length != KERNAL_ERR_TAB) {
            return length;
        }
        complete(line);
        flags = KERNAL_READLINE_TAB | KERNAL_READLINE_MORE;
    }
}

/**
 * Runs the lines typed, for ever; an empty line does nothing.
 *
 * @return  never
 */
int main(void) {
    char line[LINE_MAX];

    take_colours();
    session_init(&session, &machine, (uint8_t *)(uintptr_t)BASIC_AREA, BASIC_SIZE, &sizes);
    k_puts("READY.\n");

    for (;;) {
        /* STOP does nothing at READY.: the line being typed stays. */
        int length = read_ready_line(line);
        if (length <= 0) {
            continue;
        }
        session_line(&session, line, (uint32_t)length);

        /* A line that cleared the screen (CLS) and printed nothing after it
         * leaves the cursor in the top-left corner: keep the screen clear. */
        int col, row;
        k_cursor_get(&col, &row);
        if (col != 0 || row != 0) {
            k_puts("READY.\n");
        }
    }
}
