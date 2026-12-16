/*
 * The pretend machine BASIC's tests run on (machine.h).
 */
#include "machine.h"
#include "drive.h"
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "shared/keys.h"
#include "shared/screen.h"

#define SCREEN_COLS 80
#define SCREEN_ROWS 25
#define LINES       64
#define KEYS        64
#define SNAPSHOTS   16 /* the snapshots of text memory kept (MACHINE_KEY_SNAPSHOT) */
#define PIXELS      (1024 * 1024)

static char        output[65536];
static uint32_t    output_length;
static char        grid[SCREEN_ROWS][SCREEN_COLS]; /* the screen's characters */
static char        screen[SCREEN_ROWS * (SCREEN_COLS + 1) + 1];
static int         col, row;
static int         view_top, view_bottom = SCREEN_ROWS - 1; /* the rows text scrolls in */
static const char *lines[LINES];
static uint32_t    line_count, line_next;
static int         keys[KEYS];
static uint32_t    key_count, key_next;
static uint64_t    tick;
static uint32_t    waits; /* how often the program waited since a key was taken */
static bool        shifted; /* the last key taken was typed with SHIFT */
static bool        waited;  /* the program has waited (SLEEP, SCREENSYNC) */
static bool        hidden; /* the cursor is turned off (io_cursor_show) */
static uint8_t     memory[256];
static screen_cell_t text_memory[SCREEN_ROWS * SCREEN_COLS]; /* at SCREEN_TEXT_BASE */
static char          text_rows[SCREEN_ROWS * (SCREEN_COLS + 1) + 1];
static kernal_mouse_t mouse; /* where machine_set_mouse put the mouse */
static screen_cell_t  snapshot[SCREEN_ROWS * SCREEN_COLS]; /* text memory at the last snapshot */
static char           snapshots[SNAPSHOTS * (SCREEN_ROWS * (SCREEN_COLS + 1) + 1) + 1];
static uint32_t       snapshot_count;
static uint8_t     pixels[PIXELS * 4];
static gfx_surface_t bitmap; /* page 0, over pixels, once a size is set */
static uint32_t      pages, work_page, visible_page;
static bool          shown;  /* the bitmap is shown, not text */
static uint32_t      back;   /* the background colour, which CLS fills with */
static uint32_t      fore;   /* the text colour */
static screen_cell_t tint[SCREEN_ROWS][SCREEN_COLS]; /* the colours of grid's characters */
static uint32_t    palette[256];

/**
 * A pretend page as a surface: the pages lie one after another.
 *
 * @param page  which
 * @return      the surface; page 0's if there are fewer pages
 */
static gfx_surface_t page_surface(uint32_t page) {
    gfx_surface_t s = bitmap;
    if (page < pages && s.pixels) {
        s.pixels += (size_t)page * s.pitch * s.height;
    }
    return s;
}

/**
 * Blanks rows of the pretend screen, in the text colours.
 *
 * @param top    the first row
 * @param count  how many
 */
static void blank_rows(int top, int count) {
    memset(grid[top], ' ', (size_t)count * sizeof grid[0]);
    for (int r = top; r < top + count; r++) {
        for (int c = 0; c < SCREEN_COLS; c++) {
            tint[r][c] = (screen_cell_t){ .ch = ' ', .fg = fore, .bg = back };
        }
    }
}

/**
 * Empties the pretend screen's characters.
 */
static void clear_grid(void) {
    blank_rows(0, SCREEN_ROWS);
}

/**
 * Moves the cursor to the start of the next row, scrolling the view's rows
 * up on its bottom one (or on the screen's, below it), as the KERNAL's
 * console does.
 */
static void next_row(void) {
    col = 0;
    if (row != view_bottom && row + 1 < SCREEN_ROWS) {
        row++;
        return;
    }
    memmove(grid[view_top], grid[view_top + 1],
            (size_t)(view_bottom - view_top) * sizeof grid[0]);
    memmove(tint[view_top], tint[view_top + 1],
            (size_t)(view_bottom - view_top) * sizeof tint[0]);
    blank_rows(view_bottom, 1);
}

/**
 * Prints text on the pretend screen: it is recorded, and put on the
 * screen at the cursor, which wraps at the right edge to the next row.
 *
 * @param io      the machine
 * @param text    the text
 * @param length  its length
 */
static void io_write(basic_io_t *io, const char *text, uint32_t length) {
    (void)io;
    for (uint32_t i = 0; i < length && output_length < sizeof output - 1; i++) {
        output[output_length++] = text[i];
        if (text[i] == '\n') {
            next_row();
            continue;
        }
        grid[row][col] = text[i];
        tint[row][col] = (screen_cell_t){ .ch = (unsigned char)text[i], .fg = fore, .bg = back };
        if (++col == SCREEN_COLS) {
            next_row();
        }
    }
    output[output_length] = 0;
}

/**
 * Notes something on the screen that is not text, as <...>.
 *
 * @param format  printf's format
 * @param a       its first value
 * @param b       its second value
 * @param c       its third value
 */
static void note(const char *format, unsigned a, unsigned b, unsigned c) {
    char text[64];
    snprintf(text, sizeof text, format, a, b, c);
    io_write(&machine_io, text, (uint32_t)strlen(text));
}

/**
 * Types the next line the test gave, echoing it as the screen would; a
 * NULL line is STOP (CTRL+ESC) pressed instead.
 *
 * @param io    the machine
 * @param buf   receives the line
 * @param size  size of buf
 * @param stay  leave the cursor just after the text, not on the next row
 * @return      its length; 0 when there are no more; KERNAL_ERR_STOPPED
 *              for STOP
 */
static int io_read_line(basic_io_t *io, char *buf, int size, bool stay) {
    if (line_next >= line_count) {
        return 0;
    }
    if (!lines[line_next]) {
        line_next++;
        io_write(io, "\n", 1);
        return KERNAL_ERR_STOPPED;
    }
    int length = (int)strlen(lines[line_next]);
    length     = length < size ? length : size - 1;
    memcpy(buf, lines[line_next++], (size_t)length);
    io_write(io, buf, (uint32_t)length);
    if (!stay) {
        io_write(io, "\n", 1);
    }
    return length;
}

/**
 * Takes a snapshot of text memory: its cells, and its text after those of
 * the snapshots before.
 */
static void take_snapshot(void) {
    memcpy(snapshot, text_memory, sizeof snapshot);
    if (snapshot_count < SNAPSHOTS) {
        snapshot_count++;
        strcat(snapshots, machine_text());
        strcat(snapshots, "\n");
    }
}

/**
 * Whether a key is a pseudo-key (machine.h).
 *
 * @param key  the key
 * @return     true if it is
 */
static bool is_pseudo_key(int key) {
    return key == MACHINE_KEY_SNAPSHOT || key <= MACHINE_KEY_MOUSE(0, 0, 0);
}

/**
 * The next key the test gave, without waiting. A pseudo-key is done
 * instead of typed (machine.h): a snapshot is taken, or the mouse moved.
 * It waits until the program has waited twice (SLEEP, SCREENSYNC) since
 * the key before was taken: BASIC reads keys ahead as it looks for STOP,
 * so the key may still wait in its queue at the first; a program that
 * reads keys until there are none before it waits has dealt with it by
 * the second.
 *
 * @param io  the machine
 * @return    the key, or KEY_NONE
 */
static int io_try_key(basic_io_t *io) {
    (void)io;
    /* In a program that waits for its events, a key typed with SHIFT, or
     * the first without it after one, waits too: SHIFT is held for it
     * alone (io_key_down), not for keys before it that BASIC read ahead. */
    bool shift_changes = waited && key_next < key_count && !is_pseudo_key(keys[key_next])
                         && ((keys[key_next] & KEY_SHIFT_FLAG) != 0) != shifted;
    if (key_next < key_count && (is_pseudo_key(keys[key_next]) || shift_changes) && waits < 2) {
        return KEY_NONE;
    }
    int key = key_next < key_count ? keys[key_next++] : KEY_NONE;
    if (key != KEY_NONE) {
        waits   = 0;
        shifted = (key & KEY_SHIFT_FLAG) != 0;
    }
    if (key == MACHINE_KEY_SNAPSHOT) {
        take_snapshot();
        return KEY_NONE;
    }
    if (key <= MACHINE_KEY_MOUSE(0, 0, 0)) {
        int m = MACHINE_KEY_MOUSE(0, 0, 0) - key;
        machine_set_mouse(m & 0xFF, (m >> 8) & 0xFF, (m >> 16) & 0xFF);
        return KEY_NONE;
    }
    return key;
}

/**
 * The next key the test gave; with none left, STOP, so that a test cannot
 * wait for ever.
 *
 * @param io  the machine
 * @return    the key
 */
static int io_get_key(basic_io_t *io) {
    int key = io_try_key(io);
    return key == KEY_NONE ? KEY_STOP : key;
}

/**
 * Whether a key is held down: the space bar always is, and the left SHIFT
 * (scancode 0x2A) while the last key taken was typed with SHIFT.
 *
 * @param io        the machine
 * @param scancode  the key, in scancode set 1
 * @return          true if it is
 */
static bool io_key_down(basic_io_t *io, uint32_t scancode) {
    (void)io;
    return scancode == 0x39 || (scancode == 0x2A && shifted);
}

static bool mouse_gone; /* another screen has the mouse */

/**
 * Where the mouse is: at 10, 20 with two buttons down, unless the test put
 * it elsewhere (machine_set_mouse).
 *
 * @param io   the machine
 * @param out  receives it
 * @return     0, or an error
 */
static int64_t io_mouse_get(basic_io_t *io, kernal_mouse_t *out) {
    (void)io;
    *out = mouse;
    return mouse_gone ? KERNAL_ERR_NO_MOUSE : 0;
}

/**
 * Moves the mouse: noted as <MOUSE x y visible clip>; to -1 it goes to another screen.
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
    char text[64];
    snprintf(text, sizeof text, "<MOUSE %d %d %d %d>", x == KERNAL_MOUSE_KEEP ? 0 : x,
             y == KERNAL_MOUSE_KEEP ? 0 : y, visible, clip);
    io_write(io, text, (uint32_t)strlen(text));
    mouse_gone = x == -1;
    return 0;
}

/**
 * Takes the mouse pointer away: nothing to see.
 *
 * @param io  the machine
 */
static void io_mouse_end(basic_io_t *io) {
    (void)io;
    mouse_gone = false;
}

/**
 * Where the cursor is.
 *
 * @param io  the machine
 * @param c   receives the column
 * @param r   receives the row
 */
static void io_cursor_get(basic_io_t *io, int *c, int *r) {
    (void)io;
    *c = col;
    *r = row;
}

/**
 * Shows or hides the cursor: the machine only keeps whether it shows.
 *
 * @param io    the machine
 * @param show  1 to show it, 0 to hide it, -1 to leave it
 * @return      1 if it showed before, else 0
 */
static int io_cursor_show(basic_io_t *io, int show) {
    (void)io;
    int before = !hidden;
    if (show == 0 || show == 1) {
        hidden = show == 0;
    }
    return before;
}

/**
 * Moves the cursor.
 *
 * @param io  the machine
 * @param c   the column
 * @param r   the row
 * @return    0, or -1 off the screen
 */
static int io_cursor_set(basic_io_t *io, int c, int r) {
    (void)io;
    if (c >= SCREEN_COLS || r >= SCREEN_ROWS) {
        return -1;
    }
    col = c;
    row = r;
    return 0;
}

/**
 * Keeps text to some rows of the pretend screen.
 *
 * @param io      the machine
 * @param top     the first row, from 0
 * @param bottom  the last
 * @return        0, or KERNAL_ERR_BAD_ARGUMENT for rows there are not
 */
static int64_t io_text_view(basic_io_t *io, uint32_t top, uint32_t bottom) {
    (void)io;
    if (top > bottom || bottom >= SCREEN_ROWS) {
        return KERNAL_ERR_BAD_ARGUMENT;
    }
    view_top    = (int)top;
    view_bottom = (int)bottom;
    return 0;
}

/**
 * Clears some rows of the pretend screen, noted in the output as <CLS
 * top-bottom>; the cursor goes to the start of the first.
 *
 * @param io      the machine
 * @param top     the first row, from 0
 * @param bottom  the last
 * @return        0, or KERNAL_ERR_BAD_ARGUMENT for rows there are not
 */
static int64_t io_text_clear(basic_io_t *io, uint32_t top, uint32_t bottom) {
    (void)io;
    if (top > bottom || bottom >= SCREEN_ROWS) {
        return KERNAL_ERR_BAD_ARGUMENT;
    }
    /* The note is put on the first row, which is then cleared. */
    col = 0;
    row = (int)top;
    note("<CLS %u-%u>", top, bottom, 0);
    blank_rows((int)top, (int)(bottom - top + 1));
    col = 0;
    row = (int)top;
    return 0;
}

/**
 * The pretend screen's size.
 *
 * @param io  the machine
 * @param c   receives the columns
 * @param r   receives the rows
 */
static void io_screen_size(basic_io_t *io, int *c, int *r) {
    (void)io;
    *c = SCREEN_COLS;
    *r = SCREEN_ROWS;
}

/**
 * A cell of the pretend screen: a character printed there, in the colours
 * it was printed in.
 *
 * @param io    the machine
 * @param c     the column, from 0
 * @param r     the row, from 0
 * @param cell  receives the cell
 * @return      0, or KERNAL_ERR_BAD_ARGUMENT off the screen
 */
static int64_t io_text_get(basic_io_t *io, uint32_t c, uint32_t r, screen_cell_t *cell) {
    (void)io;
    if (c >= SCREEN_COLS || r >= SCREEN_ROWS) {
        return KERNAL_ERR_BAD_ARGUMENT;
    }
    *cell    = tint[r][c];
    cell->ch = (unsigned char)grid[r][c];
    return 0;
}

/**
 * Clears the screen, noted in the output as <CLS>; a bitmap shown is
 * filled with the background colour, as the KERNAL does.
 *
 * @param io  the machine
 */
static void io_clear(basic_io_t *io) {
    io_write(io, "<CLS>", 5);
    clear_grid();
    col = row = 0;
    if (shown && bitmap.pixels) {
        gfx_surface_t work = page_surface(work_page);
        gfx_clear(&work, back);
    }
}

/**
 * Sets the text colours, noted in the output.
 *
 * @param io  the machine
 * @param fg  the text colour
 * @param bg  the background colour
 */
static void io_colors(basic_io_t *io, uint32_t fg, uint32_t bg) {
    (void)io;
    fore = fg;
    back = bg;
    note("<%06X/%06X>", fg, bg, 0);
}

/**
 * Sets the border colour, noted in the output.
 *
 * @param io      the machine
 * @param colour  the colour
 */
static void io_border(basic_io_t *io, uint32_t colour) {
    (void)io;
    note("<B%06X>", colour, 0, 0);
}

/**
 * The tick counter, which moves on by one every time it is read.
 *
 * @param io  the machine
 * @return    the ticks
 */
static uint64_t io_ticks(basic_io_t *io) {
    (void)io;
    return tick++;
}

/**
 * The program starts to wait a while (SLEEP): counted for the pseudo-keys
 * (io_try_key).
 *
 * @param io  the machine
 */
static void io_waiting(basic_io_t *io) {
    (void)io;
    waits++;
    waited = true;
}

/**
 * The machine's clock: 5 December 2026, its time of day the ticks so far
 * (so a program's TIME starts at 00:00:00, as before there was a clock).
 *
 * @param io   the machine
 * @param now  filled in
 */
static void io_clock(basic_io_t *io, kernal_clock_t *now) {
    (void)io;
    uint64_t seconds = tick++ / 60;
    *now             = (kernal_clock_t){ .year   = 2026,
                                         .month  = 12,
                                         .day    = 5,
                                         .hour   = (uint8_t)(seconds / 3600 % 24),
                                         .minute = (uint8_t)(seconds / 60 % 60),
                                         .second = (uint8_t)(seconds % 60) };
}

/**
 * The memory PEEK and POKE may reach: 256 bytes at MACHINE_MEMORY, and
 * text memory at SCREEN_TEXT_BASE, as the KERNAL lays it out.
 *
 * @param io       the machine
 * @param address  the address
 * @param size     how many bytes
 * @return         a pointer to them, or NULL outside
 */
static uint8_t *io_memory(basic_io_t *io, uint64_t address, uint64_t size) {
    (void)io;
    if (address >= SCREEN_TEXT_BASE && address + size <= SCREEN_TEXT_BASE + sizeof text_memory) {
        return (uint8_t *)text_memory + (address - SCREEN_TEXT_BASE);
    }
    if (address < MACHINE_MEMORY || address + size > MACHINE_MEMORY + sizeof memory) {
        return NULL;
    }
    return &memory[address - MACHINE_MEMORY];
}

/**
 * Runs a native program: noted as <RUN name>; CRASH.PRG crashes, and
 * SPIN.PRG is stopped with STOP.
 *
 * @param io    the machine
 * @param path  its file
 * @param info  receives how it ended
 * @return      0, or KERNAL_ERR_NOT_FOUND
 */
static int64_t io_run(basic_io_t *io, const char *path, kernal_run_info_t *info) {
    if (!drive_has(path)) {
        return KERNAL_ERR_NOT_FOUND;
    }
    io_write(io, "<RUN ", 5);
    io_write(io, path, (uint32_t)strlen(path));
    io_write(io, ">", 1);
    bool crash = strcasecmp(path, "CRASH.PRG") == 0;
    *info      = (kernal_run_info_t){
             .crashed = crash,
             .vector  = crash ? 14 : 0,
             .address = 0x4001020,
             .stopped = strcasecmp(path, "SPIN.PRG") == 0,
    };
    return 0;
}

/* The pretend hardware: one drive, two PCI devices (the second of a class
 * without a name), one USB controller with one device. */
static const kernal_device_info_t disks[] = {
    { .size = 64000000, .type = "NVME", .table = "GPT", .devices = "8", .name = "QEMU nvme" },
};
static const kernal_device_info_t pci_devices[] = {
    { .bus = 0, .dev = 0x1F, .fn = 2, .vendor = 0x8086, .product = 0x2922,
      .type = "MASS STORAGE", .vendor_name = "INTEL" },
    { .bus = 1, .dev = 0, .fn = 0, .vendor = 0x1234, .product = 0x0001, .class_code = 0x12,
      .subclass = 0x34, .prog_if = 0x56 },
};
static const kernal_device_info_t usb_devices[] = {
    { .place = "1-1", .speed = "HIGH", .vendor = 0x0627, .product = 0x0001,
      .type = "HID", .name = "QEMU USB Tablet" },
};
static const kernal_device_info_t displays[] = {
    { .id = "PCI 00:02.0", .alias = "RUHS", .type = "BOCHSVBE", .size = 16 * 1024 * 1024,
      .name = "QEMU Standard VGA", .width = 1280, .height = 800, .depth = 32 },
};

/**
 * Describes the pretend hardware.
 *
 * @param io     the machine
 * @param kind   KERNAL_DEVICE_*
 * @param index  which device
 * @param info   receives the description
 * @return       the number of devices of that kind
 */
static int64_t io_device(basic_io_t *io, int kind, uint64_t index, kernal_device_info_t *info) {
    (void)io;
    const kernal_device_info_t *list[]  = { disks, pci_devices, usb_devices, NULL, displays };
    const uint64_t              count[] = { 1, 2, 1, 1, 1 };
    if (kind < 0 || kind > KERNAL_DEVICE_DISPLAY) {
        return KERNAL_ERR_BAD_ARGUMENT;
    }

    /* Past the last device, as with the KERNAL, info is only cleared. */
    memset(info, 0, sizeof *info);
    if (list[kind] && index < count[kind]) {
        *info = list[kind][index];
    }
    return (int64_t)count[kind];
}

/**
 * Describes the pretend display's modes: three named sizes, not in order
 * (SCREENLIST sorts them), the largest only in 8 bits, and any width in
 * steps of 8.
 *
 * @param io     the machine
 * @param index  which display
 * @param info   receives its modes
 * @return       the number of displays
 */
static int64_t io_display(basic_io_t *io, uint64_t index, kernal_display_info_t *info) {
    (void)io;
    memset(info, 0, sizeof *info);
    if (index == 0) {
        *info = (kernal_display_info_t){
            .largest    = { { 4096, 4096, 1, 0 }, { 4096, 4096, 2, 0 }, { 4096, 3840, 4, 0 } },
            .width_step = 8,
            .depths     = KERNAL_DEPTH_8 | KERNAL_DEPTH_16 | KERNAL_DEPTH_32,
            .mode_count = 3,
            .modes      = { { 640, 480, 7, 0 }, { 320, 200, 7, 0 }, { 2560, 1600, 1, 0 } },
        };
    }
    return 1;
}

/**
 * Gives the bitmap a new size, depth and number of pages, black: noted as
 * <GFX wxhxd>, and <PAGES n> for more than one.
 *
 * @param io  the machine
 * @param w   pixels across
 * @param h   pixels down
 * @param d   bits per pixel
 * @param n   how many pages
 * @return    0, or KERNAL_ERR_NO_MEMORY if they do not fit the test's
 */
static int64_t io_gfx_set(basic_io_t *io, uint32_t w, uint32_t h, uint32_t d, uint32_t n) {
    (void)io;
    if ((uint64_t)w * h * n > PIXELS) {
        return KERNAL_ERR_NO_MEMORY;
    }
    note("<GFX %ux%ux%u>", w, h, d);
    if (n > 1) {
        note("<PAGES %u>", n, 0, 0);
    }
    bitmap = (gfx_surface_t){ pixels, w, h, d, w * (d / 8) };
    pages  = n;
    work_page = visible_page = 0;
    memset(pixels, 0, sizeof pixels);
    return 0;
}

/**
 * Describes the pretend bitmap: its pages are one after another, with no
 * room between.
 *
 * @param io    the machine
 * @param info  receives the description
 * @return      0
 */
static int64_t io_gfx_info(basic_io_t *io, kernal_gfx_info_t *info) {
    (void)io;
    *info = (kernal_gfx_info_t){ .width     = bitmap.width,
                                 .height    = bitmap.height,
                                 .depth     = bitmap.depth,
                                 .pitch     = bitmap.pitch,
                                 .pages     = pages,
                                 .page_size = bitmap.pitch * bitmap.height };
    return 0;
}

/**
 * Names the work and the visible page: noted as <PAGE w v> when they
 * change.
 *
 * @param io       the machine
 * @param work     the work page
 * @param visible  the visible page
 */
static void io_gfx_page(basic_io_t *io, uint32_t work, uint32_t visible) {
    (void)io;
    if (work != work_page || visible != visible_page) {
        note("<PAGE %u %u>", work, visible, 0);
    }
    work_page    = work;
    visible_page = visible;
}

/**
 * Copies the text of a pretend page onto another: the pretend screen
 * keeps no text for each page, so it only checks the pages.
 *
 * @param io    the machine
 * @param from  the page copied
 * @param to    the page copied onto
 * @return      0, or KERNAL_ERR_BAD_ARGUMENT for a page there is not
 */
static int64_t io_text_copy(basic_io_t *io, uint32_t from, uint32_t to) {
    (void)io;
    return from < pages && to < pages ? 0 : KERNAL_ERR_BAD_ARGUMENT;
}

/**
 * Adds music to a track: noted as <track: wait message ...>.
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
    note("<%u:", track, 0, 0);
    for (uint64_t i = 0; i < count; i++) {
        const kernal_midi_t *e = &events[i];
        note(" %u %06X", e->wait, (unsigned)(e->status << 16 | e->data1 << 8 | e->data2), 0);
    }
    note(">", 0, 0, 0);
    return (int64_t)count;
}

/**
 * Plays a music or sound file: noted as <PLAYFILE path>; there is no NONE.MID.
 *
 * @param io    the machine
 * @param path  the file
 * @return      0
 */
static int64_t io_play_file(basic_io_t *io, const char *path) {
    if (strcmp(path, "NONE.MID") == 0) {
        return KERNAL_ERR_NOT_FOUND;
    }
    char text[KERNAL_NAME_MAX + 16];
    snprintf(text, sizeof text, "<PLAYFILE %s>", path);
    io_write(io, text, (uint32_t)strlen(text));
    return 0;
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
    return track == 1 ? 7 : 0;
}

/**
 * Ends all sound: nothing to see.
 *
 * @param io  the machine
 */
static void io_silence(basic_io_t *io) {
    (void)io;
}

/**
 * Plays a tone: noted as <SOUND hz ms>.
 *
 * @param io  the machine
 * @param hz  its pitch
 * @param ms  how long
 * @return    0
 */
static int64_t io_sound(basic_io_t *io, uint32_t hz, uint32_t ms) {
    (void)io;
    note("<SOUND %u %u>", hz, ms, 0);
    return 0;
}

/**
 * Waits for the next frame: noted as <SYNC>, and a tick goes by.
 *
 * @param io  the machine
 * @return    0
 */
static int64_t io_gfx_sync(basic_io_t *io) {
    (void)io;
    note("<SYNC>", 0, 0, 0);
    tick++;
    waits++;
    waited = true;
    return 0;
}

/**
 * Shows text or the bitmap: noted as <MODE n>.
 *
 * @param io    the machine
 * @param mode  SCREEN_MODE_*
 * @return      0
 */
static int64_t io_gfx_mode(basic_io_t *io, int mode) {
    (void)io;
    shown = mode == SCREEN_MODE_BITMAP;
    note("<MODE %u>", (unsigned)mode, 0, 0);
    return 0;
}

/**
 * Describes the pretend bitmap's work page, to draw into.
 *
 * @param io  the machine
 * @param s   receives the surface
 * @return    0
 */
static int64_t io_gfx_surface(basic_io_t *io, gfx_surface_t *s) {
    (void)io;
    *s = page_surface(work_page);
    return 0;
}

/**
 * A pixel's colour on the screen: in the visible page.
 *
 * @param x  column
 * @param y  row
 * @return   the colour, or -1 off the bitmap
 */
int64_t machine_pixel(int x, int y) {
    gfx_surface_t shown_page = page_surface(visible_page);
    return gfx_point(&shown_page, x, y);
}

/**
 * One colour of the palette.
 *
 * @param io     the machine
 * @param index  which
 * @return       the colour
 */
static uint32_t io_palette_get(basic_io_t *io, uint32_t index) {
    (void)io;
    return palette[index & 255];
}

/**
 * Changes one colour of the palette; a change to colour 1 is noted as
 * <P1=RRGGBB>.
 *
 * @param io      the machine
 * @param index   which
 * @param colour  the colour
 */
static void io_palette_set(basic_io_t *io, uint32_t index, uint32_t colour) {
    (void)io;
    if (index == 1 && palette[1] != colour) {
        note("<P1=%06X>", colour, 0, 0);
    }
    palette[index & 255] = colour;
}

basic_io_t machine_io = {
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
    .waiting     = io_waiting,
    .clock       = io_clock,
    .memory      = io_memory,
    .open        = drive_open,
    .read        = drive_read,
    .seek        = drive_seek,
    .write_file  = drive_write,
    .close       = drive_close,
    .stat        = drive_stat,
    .kill        = drive_kill,
    .rename      = drive_rename,
    .mkdir       = drive_mkdir,
    .rmdir       = drive_rmdir,
    .opendir     = drive_opendir,
    .readdir     = drive_readdir,
    .chdir       = drive_chdir,
    .getcwd      = drive_getcwd,
    .drive_get   = drive_get,
    .drive_set   = drive_select,
    .drive_info  = drive_info,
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
    .fg          = 0xFFFFFF,
    .bg          = 0x000000,
};

/**
 * Starts afresh: an empty screen, nothing to type, no files open, the top
 * directory, no bitmap, a grey-scale palette.
 */
void machine_reset(void) {
    machine_clear_output();
    fore = 0xFFFFFF;
    back = 0;
    clear_grid();
    col = row  = 0;
    view_top    = 0;
    view_bottom = SCREEN_ROWS - 1;
    line_count = line_next = 0;
    key_count = key_next = 0;
    drive_reset();
    bitmap = (gfx_surface_t){ 0 };
    pages = work_page = visible_page = 0;
    shown  = false;
    hidden = false;
    for (uint32_t i = 0; i < 256; i++) {
        palette[i] = i * 0x010101;
    }
    for (uint32_t i = 0; i < SCREEN_ROWS * SCREEN_COLS; i++) {
        text_memory[i] = (screen_cell_t){ .ch = ' ', .fg = 0xFFFFFF, .bg = 0 };
    }
    mouse = (kernal_mouse_t){ .x = 10, .y = 20, .wheel = -3, .buttons = 5, .clip = 1 };
    waits          = 0;
    shifted        = false;
    waited         = false;
    snapshot_count = 0;
    snapshots[0]   = 0;
    memset(snapshot, 0, sizeof snapshot);
}

/**
 * What was printed since the output was last cleared.
 *
 * @return  the text
 */
const char *machine_output(void) {
    return output;
}

/**
 * What the screen shows: its rows up to the last that is not empty, each
 * without the spaces at its end and with a line end after it.
 *
 * @return  the text
 */
const char *machine_screen(void) {
    uint32_t length = 0, last = 0;
    for (int r = 0; r < SCREEN_ROWS; r++) {
        int end = SCREEN_COLS;
        while (end > 0 && grid[r][end - 1] == ' ') {
            end--;
        }
        memcpy(screen + length, grid[r], (size_t)end);
        length += (uint32_t)end;
        screen[length++] = '\n';
        last             = end > 0 ? length : last;
    }
    screen[last] = 0;
    return screen;
}

/**
 * What text memory holds, written to through pointers (SCREEN_TEXT_BASE):
 * each row's characters, with a line end after each.
 *
 * @return  the text
 */
const char *machine_text(void) {
    uint32_t length = 0;
    for (int r = 0; r < SCREEN_ROWS; r++) {
        for (int c = 0; c < SCREEN_COLS; c++) {
            uint32_t ch         = text_memory[r * SCREEN_COLS + c].ch;
            text_rows[length++] = ch >= 0x20 && ch < 0x7F ? (char)ch : '#';
        }
        text_rows[length++] = '\n';
    }
    text_rows[length] = 0;
    return text_rows;
}

/**
 * A cell of text memory.
 *
 * @param c  its column
 * @param r  its row
 * @return   the cell
 */
screen_cell_t machine_text_cell(int c, int r) {
    return text_memory[r * SCREEN_COLS + c];
}

/**
 * The snapshots of text memory taken so far (MACHINE_KEY_SNAPSHOT): each
 * one's rows, and an empty line after it.
 *
 * @return  the text
 */
const char *machine_snapshots(void) {
    return snapshots;
}

/**
 * A cell of text memory at the last snapshot.
 *
 * @param c  its column
 * @param r  its row
 * @return   the cell
 */
screen_cell_t machine_snapshot_cell(int c, int r) {
    return snapshot[r * SCREEN_COLS + c];
}

/**
 * Puts the mouse somewhere, for the programs that read it.
 *
 * @param x        its column
 * @param y        its row
 * @param buttons  the buttons down
 */
void machine_set_mouse(int x, int y, int buttons) {
    mouse = (kernal_mouse_t){ .x = x, .y = y, .buttons = (uint32_t)buttons };
}

/**
 * Forgets what was printed.
 */
void machine_clear_output(void) {
    output_length = 0;
    output[0]     = 0;
}

/**
 * Adds a line for the keyboard to type when asked for one.
 *
 * @param line  the line, or NULL for STOP (CTRL+ESC) instead of a line
 */
void machine_add_line(const char *line) {
    if (line_count < LINES) {
        lines[line_count++] = line;
    }
}

/**
 * Adds a key to the keyboard's queue.
 *
 * @param key  the key
 */
void machine_add_key(int key) {
    if (key_count < KEYS) {
        keys[key_count++] = key;
    }
}

/**
 * How many files and directories are open, to find any left open.
 *
 * @return  the number
 */
uint32_t machine_open_handles(void) {
    return drive_open_handles();
}
