/*
 * What the interpreter needs from the machine: the screen, the keyboard,
 * the clock, memory, drives and files, and graphics. BASIC (main.c) fills it in
 * with KERNAL calls (sdk/sixtyfour.h), which most of these mirror one for
 * one: the same arguments, the same negative KERNAL_ERR_* codes. The
 * host-side tests fill it in with a pretend screen that records what is
 * printed, a keyboard that types what the test says, and a drive whose
 * files are strings.
 *
 * Rows and columns count from 0 here; BASIC's LOCATE, CSRLIN and POS count
 * from 1, and the interpreter converts.
 */
#ifndef SIXTYFOUR_BASIC_IO_H
#define SIXTYFOUR_BASIC_IO_H

#include <stdint.h>
#include "gfx/gfx.h"
#include "shared/kernal.h"

typedef struct basic_io basic_io_t;

struct basic_io {
    /* Prints text at the cursor, moving it on; '\n' starts a new line. */
    void (*write)(basic_io_t *io, const char *text, uint32_t length);
    /* Lets the user type a line; returns its length, KERNAL_ERR_STOPPED if
     * STOP (CTRL+ESC) ended the typing, or another KERNAL_ERR_* code. The
     * cursor goes to the next row, or with stay just after the text. */
    int (*read_line)(basic_io_t *io, char *buf, int size, bool stay);
    /* The next key: waiting for one, or KEY_NONE if none is pressed. */
    int (*get_key)(basic_io_t *io);
    int (*try_key)(basic_io_t *io);
    /* Whether a key is held down, by its number in scancode set 1. */
    bool (*key_down)(basic_io_t *io, uint32_t scancode);
    /* The mouse, as k_mouse_get, k_mouse_set and k_mouse_end. */
    int64_t (*mouse_get)(basic_io_t *io, kernal_mouse_t *out);
    int64_t (*mouse_set)(basic_io_t *io, int32_t x, int32_t y, int32_t visible, int32_t clip);
    void    (*mouse_end)(basic_io_t *io);
    void    (*cursor_get)(basic_io_t *io, int *col, int *row);
    /* Moves the cursor; returns -1 if the place is off the screen. */
    int (*cursor_set)(basic_io_t *io, int col, int row);
    /* Shows (1) or hides (0) the cursor, -1 leaves it; whether it showed. */
    int (*cursor_show)(basic_io_t *io, int show);
    /* The text grid's size: of text memory, or of the bitmap shown. */
    void (*screen_size)(basic_io_t *io, int *cols, int *rows);
    /* Clears the screen shown to the background colour, cursor top left. */
    void (*clear)(basic_io_t *io);
    /* As k_text_view, keeps text to some rows (from 0); as k_text_clear,
     * clears some rows, cursor at the start of the first. 0, or an error. */
    int64_t (*text_view)(basic_io_t *io, uint32_t top, uint32_t bottom);
    int64_t (*text_clear)(basic_io_t *io, uint32_t top, uint32_t bottom);
    /* Text colours: 0x00RRGGBB, or palette indexes in an 8-bit bitmap. */
    void (*colors)(basic_io_t *io, uint32_t fg, uint32_t bg);
    /* As k_text_get, a cell of the text printed: its character and the
     * colours as given; 0, or KERNAL_ERR_BAD_ARGUMENT off the grid. */
    int64_t (*text_get)(basic_io_t *io, uint32_t col, uint32_t row, screen_cell_t *cell);
    void    (*border)(basic_io_t *io, uint32_t colour);
    /* The 60 Hz tick counter, and the real-time clock's date and time. */
    uint64_t (*ticks)(basic_io_t *io);
    void     (*clock)(basic_io_t *io, kernal_clock_t *now);
    /* Told when the program starts to wait a while (SLEEP, BEEP, PLAY);
     * may be NULL. */
    void (*waiting)(basic_io_t *io);
    /* Memory PEEK and POKE may reach: a pointer to size bytes at the
     * address, or NULL if they are outside what BASIC may reach. */
    uint8_t *(*memory)(basic_io_t *io, uint64_t address, uint64_t size);

    /* Files and drives, as k_open_mode, k_read, k_write, k_delete, ... */
    int64_t (*open)(basic_io_t *io, const char *path, int mode);
    int64_t (*read)(basic_io_t *io, int64_t handle, void *buf, uint64_t size);
    int64_t (*seek)(basic_io_t *io, int64_t handle, uint64_t position);
    int64_t (*write_file)(basic_io_t *io, int64_t handle, const void *buf, uint64_t size);
    int64_t (*close)(basic_io_t *io, int64_t handle);
    int64_t (*stat)(basic_io_t *io, const char *path, kernal_file_info_t *info);
    int64_t (*kill)(basic_io_t *io, const char *path);
    int64_t (*rename)(basic_io_t *io, const char *from, const char *to);
    int64_t (*mkdir)(basic_io_t *io, const char *path);
    int64_t (*rmdir)(basic_io_t *io, const char *path);
    int64_t (*opendir)(basic_io_t *io, const char *path);
    int64_t (*readdir)(basic_io_t *io, int64_t handle, kernal_file_info_t *info);
    int64_t (*chdir)(basic_io_t *io, const char *path);
    int64_t (*getcwd)(basic_io_t *io, char *buf, uint64_t size);
    int64_t (*drive_get)(basic_io_t *io);
    int64_t (*drive_set)(basic_io_t *io, int device);
    int64_t (*drive_info)(basic_io_t *io, int device, kernal_drive_info_t *info);
    /* Runs a native program (.PRG), as k_run. */
    int64_t (*run)(basic_io_t *io, const char *path, kernal_run_info_t *info);
    /* Describes hardware, as k_device: the count of a kind, and one device. */
    int64_t (*device)(basic_io_t *io, int kind, uint64_t index, kernal_device_info_t *info);
    /* A display's modes, as k_display: the count of displays, and one's modes. */
    int64_t (*display)(basic_io_t *io, uint64_t index, kernal_display_info_t *info);

    /* Graphics, as k_gfx_mode, k_gfx_set, k_gfx_info and k_gfx_surface:
     * the mode, the bitmap's size and pages, and the work page to draw
     * into with src/gfx. */
    int64_t (*gfx_mode)(basic_io_t *io, int mode);
    int64_t (*gfx_set)(basic_io_t *io, uint32_t width, uint32_t height, uint32_t depth,
                       uint32_t pages);
    int64_t (*gfx_info)(basic_io_t *io, kernal_gfx_info_t *info);
    int64_t (*gfx_surface)(basic_io_t *io, gfx_surface_t *s);
    /* The pages: the screen registers' work and visible page, as
     * k_text_copy a page's text onto another, and as k_gfx_sync the next
     * frame. */
    void    (*gfx_page)(basic_io_t *io, uint32_t work, uint32_t visible);
    int64_t (*text_copy)(basic_io_t *io, uint32_t from, uint32_t to);
    int64_t (*gfx_sync)(basic_io_t *io);
    /* Plays a tone, as k_sound. */
    int64_t (*sound)(basic_io_t *io, uint32_t hz, uint32_t ms);
    /* Music, as k_play, k_play_file, k_playing and k_silence. */
    int64_t (*play_file)(basic_io_t *io, const char *path);
    int64_t (*play)(basic_io_t *io, uint32_t track, const kernal_midi_t *events, uint64_t count);
    int64_t (*playing)(basic_io_t *io, uint32_t track);
    void    (*silence)(basic_io_t *io);
    /* The 8-bit palette in the screen registers, 0x00RRGGBB. */
    uint32_t (*palette_get)(basic_io_t *io, uint32_t index);
    void     (*palette_set)(basic_io_t *io, uint32_t index, uint32_t colour);

    uint32_t fg, bg; /* the text colours when BASIC starts */
};

#endif
