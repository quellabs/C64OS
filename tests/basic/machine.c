/*
 * The pretend machine BASIC's tests run on (machine.h).
 */
#include "machine.h"
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "shared/keys.h"

#define SCREEN_COLS 80
#define SCREEN_ROWS 25
#define HANDLES     8
#define LINES       8
#define KEYS        8
#define PIXELS      (1024 * 1024)

/* One file or directory of the pretend drive, by its path from the top. */
typedef struct {
    const char *path;
    const char *text; /* NULL for a directory */
    uint32_t    attributes;
} file_t;

static const file_t files[] = {
    { "README.TXT", "HELLO\nWORLD\n", 0 },
    { "SCORES.TXT", "ANN, 12\r\n\"BOB, JR\", 7\r\nCY,3", 0 },
    { "GUESS.BAS", "#INCLUDE \"UTILS.BAS\"\nDIM n AS DOUBLE = 3\ngreet n\nPRINT \"DONE\"\n", 0 },
    { "UTILS.BAS",
      "#INCLUDE ONCE \"UTILS.BAS\"\nSUB greet (times AS DOUBLE)\n    PRINT \"HI\"; times\n"
      "END SUB\n",
      0 },
    { "BAD.BAS", "PRINT \"START\"\nPRINT 1 +\n", 0 },
    { "ERRINC.BAS", "PRINT \"NOT RUN\"\n#INCLUDE \"BADINC.BAS\"\n", 0 },
    { "BADINC.BAS", "' A FILE WITH AN ERROR\n\nPRINT nope\n", 0 },
    { "LOOP.BAS", "PRINT 1\nDO\nLOOP\n", 0 },
    { "OPENS.BAS", "OPEN \"README.TXT\" FOR INPUT AS #1\nSCREEN 13\nPALETTE 1, 9, 9, 9\n", 0 },
    { "WAIT.BAS", "SLEEP\n", 0 },
    { "HELLO.PRG", "MZ", 0 },
    { "CRASH.PRG", "MZ", 0 },
    { "SPIN.PRG", "MZ", 0 },
    { "GAMES", NULL, KERNAL_ATTR_DIRECTORY },
    { "GAMES/MAZE.BAS", "DIM a(3) AS DOUBLE\nPRINT \"MAZE\"\na(5) = 1\n", 0 },
    { ".HIDDEN", "", KERNAL_ATTR_HIDDEN },
};

#define FILE_COUNT (sizeof files / sizeof files[0])

/* An open file (file >= 0) or directory (file < 0, listing prefix). */
typedef struct {
    bool     used;
    int      file;
    uint64_t position;
    char     prefix[KERNAL_NAME_MAX + 1];
} handle_t;

static char        output[16384];
static uint32_t    output_length;
static int         col, row;
static const char *lines[LINES];
static uint32_t    line_count, line_next;
static int         keys[KEYS];
static uint32_t    key_count, key_next;
static uint64_t    tick;
static uint8_t     memory[256];
static handle_t    handles[HANDLES];
static char        cwd[64]; /* without the leading slash */
static uint32_t    pixels[PIXELS];
static uint32_t    width, height, pen_colour;
static uint32_t    palette[256];

/**
 * Prints text on the pretend screen, keeping track of the cursor.
 *
 * @param io      the machine
 * @param text    the text
 * @param length  its length
 */
static void io_write(basic_io_t *io, const char *text, uint32_t length) {
    (void)io;
    for (uint32_t i = 0; i < length && output_length < sizeof output - 1; i++) {
        output[output_length++] = text[i];
        col                     = text[i] == '\n' ? 0 : col + 1;
        row += text[i] == '\n';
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
 * Types the next line the test gave, echoing it as the screen would.
 *
 * @param io    the machine
 * @param buf   receives the line
 * @param size  size of buf
 * @return      its length; 0 when there are no more
 */
static int io_read_line(basic_io_t *io, char *buf, int size) {
    if (line_next >= line_count) {
        return 0;
    }
    int length = (int)strlen(lines[line_next]);
    length     = length < size ? length : size - 1;
    memcpy(buf, lines[line_next++], (size_t)length);
    io_write(io, buf, (uint32_t)length);
    io_write(io, "\n", 1);
    return length;
}

/**
 * The next key the test gave, without waiting.
 *
 * @param io  the machine
 * @return    the key, or KEY_NONE
 */
static int io_try_key(basic_io_t *io) {
    (void)io;
    return key_next < key_count ? keys[key_next++] : KEY_NONE;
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
 * Clears the screen, noted in the output as <CLS>.
 *
 * @param io  the machine
 */
static void io_clear(basic_io_t *io) {
    io_write(io, "<CLS>", 5);
    col = row = 0;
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
 * The memory PEEK and POKE may reach: 256 bytes at MACHINE_MEMORY.
 *
 * @param io       the machine
 * @param address  the address
 * @param size     how many bytes
 * @return         a pointer to them, or NULL outside
 */
static uint8_t *io_memory(basic_io_t *io, uint64_t address, uint64_t size) {
    (void)io;
    if (address < MACHINE_MEMORY || address + size > MACHINE_MEMORY + sizeof memory) {
        return NULL;
    }
    return &memory[address - MACHINE_MEMORY];
}

/**
 * Works out a path from the top of the drive: from the current directory
 * unless it starts with '/', without a '/' at either end.
 *
 * @param path  the path
 * @param out   receives it (KERNAL_NAME_MAX + 1 bytes)
 */
static void resolve(const char *path, char *out) {
    if (path[0] == '/') {
        snprintf(out, KERNAL_NAME_MAX + 1, "%s", path + 1);
    } else if (cwd[0] && path[0]) {
        snprintf(out, KERNAL_NAME_MAX + 1, "%s/%s", cwd, path);
    } else {
        snprintf(out, KERNAL_NAME_MAX + 1, "%s", cwd[0] ? cwd : path);
    }
    size_t length = strlen(out);
    if (length > 0 && out[length - 1] == '/') {
        out[length - 1] = '\0';
    }
}

/**
 * The file or directory at a path.
 *
 * @param path  the path
 * @return      its place in files, -1 for the top directory, or -2 if
 *              there is none
 */
static int find(const char *path) {
    char full[KERNAL_NAME_MAX + 1];
    resolve(path, full);
    if (full[0] == '\0') {
        return -1;
    }
    for (int i = 0; i < (int)FILE_COUNT; i++) {
        if (strcasecmp(files[i].path, full) == 0) {
            return i;
        }
    }
    return -2;
}

/**
 * Describes a file of the drive.
 *
 * @param i     its place in files
 * @param info  receives its size, attributes and name (the last part)
 */
static void describe(int i, kernal_file_info_t *info) {
    const char *slash = strrchr(files[i].path, '/');
    info->size        = files[i].text ? strlen(files[i].text) : 0;
    info->attributes  = files[i].attributes;
    snprintf(info->name, sizeof info->name, "%s", slash ? slash + 1 : files[i].path);
}

/**
 * Takes a free handle.
 *
 * @return  its number (1 and up), or KERNAL_ERR_TOO_MANY_FILES
 */
static int64_t new_handle(void) {
    for (int64_t h = 0; h < HANDLES; h++) {
        if (!handles[h].used) {
            handles[h] = (handle_t){ .used = true };
            return h + 1;
        }
    }
    return KERNAL_ERR_TOO_MANY_FILES;
}

/**
 * An open handle.
 *
 * @param handle  its number
 * @param file    true for a file, false for a directory
 * @return        it, or NULL if it is not open as that
 */
static handle_t *get_handle(int64_t handle, bool file) {
    if (handle < 1 || handle > HANDLES || !handles[handle - 1].used) {
        return NULL;
    }
    handle_t *h = &handles[handle - 1];
    return (h->file >= 0) == file ? h : NULL;
}

/**
 * Opens a file.
 *
 * @param io    the machine
 * @param path  its path
 * @return      a handle, or a KERNAL_ERR_* code
 */
static int64_t io_open(basic_io_t *io, const char *path) {
    (void)io;
    int i = find(path);
    if (i == -2) {
        return KERNAL_ERR_NOT_FOUND;
    }
    if (i == -1 || !files[i].text) {
        return KERNAL_ERR_IS_DIRECTORY;
    }
    int64_t handle = new_handle();
    if (handle > 0) {
        handles[handle - 1].file = i;
    }
    return handle;
}

/**
 * Reads from a file.
 *
 * @param io      the machine
 * @param handle  the file
 * @param buf     receives the bytes
 * @param size    how many at most
 * @return        bytes read, or KERNAL_ERR_BAD_HANDLE
 */
static int64_t io_read(basic_io_t *io, int64_t handle, void *buf, uint64_t size) {
    (void)io;
    handle_t *h = get_handle(handle, true);
    if (!h) {
        return KERNAL_ERR_BAD_HANDLE;
    }
    const char *text = files[h->file].text;
    uint64_t    left = strlen(text) - h->position;
    uint64_t    n    = size < left ? size : left;
    memcpy(buf, text + h->position, n);
    h->position += n;
    return (int64_t)n;
}

/**
 * Closes a file or directory.
 *
 * @param io      the machine
 * @param handle  the handle
 * @return        0, or KERNAL_ERR_BAD_HANDLE
 */
static int64_t io_close(basic_io_t *io, int64_t handle) {
    (void)io;
    if (handle < 1 || handle > HANDLES || !handles[handle - 1].used) {
        return KERNAL_ERR_BAD_HANDLE;
    }
    handles[handle - 1].used = false;
    return 0;
}

/**
 * Describes a file or directory.
 *
 * @param io    the machine
 * @param path  its path
 * @param info  receives the description
 * @return      0, or KERNAL_ERR_NOT_FOUND
 */
static int64_t io_stat(basic_io_t *io, const char *path, kernal_file_info_t *info) {
    (void)io;
    int i = find(path);
    if (i == -2) {
        return KERNAL_ERR_NOT_FOUND;
    }
    if (i == -1) {
        *info = (kernal_file_info_t){ .attributes = KERNAL_ATTR_DIRECTORY };
        return 0;
    }
    describe(i, info);
    return 0;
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
    int i = find(path);
    if (i == -2) {
        return KERNAL_ERR_NOT_FOUND;
    }
    if (i >= 0 && files[i].text) {
        return KERNAL_ERR_NOT_DIRECTORY;
    }
    int64_t handle = new_handle();
    if (handle > 0) {
        handles[handle - 1].file = -1;
        resolve(path, handles[handle - 1].prefix);
    }
    return handle;
}

/**
 * Whether a file of the drive is directly in a directory.
 *
 * @param i       its place in files
 * @param prefix  the directory's path from the top ("" for the top)
 * @return        true if it is
 */
static bool in_directory(int i, const char *prefix) {
    const char *path   = files[i].path;
    size_t      length = strlen(prefix);
    if (length > 0) {
        if (strncasecmp(path, prefix, length) != 0 || path[length] != '/') {
            return false;
        }
        path += length + 1;
    }
    return strchr(path, '/') == NULL;
}

/**
 * The next entry of a directory.
 *
 * @param io      the machine
 * @param handle  the directory
 * @param info    receives the entry
 * @return        1, 0 after the last, or KERNAL_ERR_BAD_HANDLE
 */
static int64_t io_readdir(basic_io_t *io, int64_t handle, kernal_file_info_t *info) {
    (void)io;
    handle_t *h = get_handle(handle, false);
    if (!h) {
        return KERNAL_ERR_BAD_HANDLE;
    }
    while (h->position < FILE_COUNT) {
        int i = (int)h->position++;
        if (in_directory(i, h->prefix)) {
            describe(i, info);
            return 1;
        }
    }
    return 0;
}

/**
 * Changes the current directory.
 *
 * @param io    the machine
 * @param path  the new one; ".." goes up
 * @return      0, or a KERNAL_ERR_* code
 */
static int64_t io_chdir(basic_io_t *io, const char *path) {
    (void)io;
    if (strcmp(path, "..") == 0) {
        char *slash = strrchr(cwd, '/');
        *(slash ? slash : cwd) = '\0';
        return 0;
    }
    int i = find(path);
    if (i == -2) {
        return KERNAL_ERR_NOT_FOUND;
    }
    if (i >= 0 && files[i].text) {
        return KERNAL_ERR_NOT_DIRECTORY;
    }
    char full[KERNAL_NAME_MAX + 1];
    resolve(path, full);
    size_t length = strlen(full) < sizeof cwd ? strlen(full) : sizeof cwd - 1;
    memcpy(cwd, full, length);
    cwd[length] = '\0';
    return 0;
}

/**
 * The current directory.
 *
 * @param io    the machine
 * @param buf   receives its path
 * @param size  size of buf
 * @return      the path's length
 */
static int64_t io_getcwd(basic_io_t *io, char *buf, uint64_t size) {
    (void)io;
    return snprintf(buf, size, "/%s", cwd);
}

/**
 * The selected drive: always A.
 *
 * @param io  the machine
 * @return    'A'
 */
static int64_t io_drive_get(basic_io_t *io) {
    (void)io;
    return 'A';
}

/**
 * Selects a drive: only A exists.
 *
 * @param io      the machine
 * @param letter  its letter
 * @return        0, or KERNAL_ERR_NO_DRIVE
 */
static int64_t io_drive_set(basic_io_t *io, int letter) {
    (void)io;
    return letter == 'A' ? 0 : KERNAL_ERR_NO_DRIVE;
}

/**
 * Describes a drive: A "SIXTYFOUR", 64 MB free.
 *
 * @param io      the machine
 * @param letter  its letter
 * @param info    receives the description
 * @return        0, or KERNAL_ERR_NO_DRIVE
 */
static int64_t io_drive_info(basic_io_t *io, int letter, kernal_drive_info_t *info) {
    (void)io;
    if (letter != 'A') {
        return KERNAL_ERR_NO_DRIVE;
    }
    *info = (kernal_drive_info_t){ 67108864, 64000000, 'A', "SIXTYFOUR" };
    return 0;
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
    if (find(path) < 0) {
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

/**
 * Lists hardware: noted as <SHOW what>.
 *
 * @param io    the machine
 * @param what  KERNAL_SHOW_*
 * @return      0
 */
static int64_t io_show(basic_io_t *io, int what) {
    (void)io;
    note("<SHOW %u>", (unsigned)what, 0, 0);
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
    note("<MODE %u>", (unsigned)mode, 0, 0);
    return 0;
}

/**
 * Gives the bitmap a new size and depth, black: noted as <GFX wxhxd>.
 *
 * @param io  the machine
 * @param w   pixels across
 * @param h   pixels down
 * @param d   bits per pixel
 * @return    0, or KERNAL_ERR_NO_MEMORY if it does not fit the test's
 */
static int64_t io_gfx_set(basic_io_t *io, uint32_t w, uint32_t h, uint32_t d) {
    (void)io;
    if ((uint64_t)w * h > PIXELS) {
        return KERNAL_ERR_NO_MEMORY;
    }
    note("<GFX %ux%ux%u>", w, h, d);
    width  = w;
    height = h;
    memset(pixels, 0, sizeof pixels);
    return 0;
}

/**
 * Describes the screen: only the bitmap's size is used.
 *
 * @param io    the machine
 * @param info  receives the description
 * @return      0
 */
static int64_t io_gfx_info(basic_io_t *io, kernal_gfx_info_t *info) {
    (void)io;
    *info = (kernal_gfx_info_t){ .width = width, .height = height };
    return 0;
}

/**
 * Sets the drawing colour.
 *
 * @param io      the machine
 * @param colour  the colour
 */
static void io_gfx_pen(basic_io_t *io, uint32_t colour) {
    (void)io;
    pen_colour = colour;
}

/**
 * Sets a pixel, if it is on the bitmap.
 *
 * @param io  the machine
 * @param x   column
 * @param y   row
 */
static void io_gfx_plot(basic_io_t *io, int x, int y) {
    (void)io;
    if (x >= 0 && y >= 0 && (uint32_t)x < width && (uint32_t)y < height) {
        pixels[(uint32_t)y * width + (uint32_t)x] = pen_colour;
    }
}

/**
 * Draws a line, Bresenham's way.
 *
 * @param io  the machine
 * @param x0  start column
 * @param y0  start row
 * @param x1  end column
 * @param y1  end row
 * @return    0
 */
static int64_t io_gfx_line(basic_io_t *io, int x0, int y0, int x1, int y1) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        io_gfx_plot(io, x0, y0);
        if (x0 == x1 && y0 == y1) {
            return 0;
        }
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

/**
 * A pixel's colour.
 *
 * @param x  column
 * @param y  row
 * @return   the colour, or KERNAL_ERR_BAD_ARGUMENT off the bitmap
 */
int64_t machine_pixel(int x, int y) {
    if (x < 0 || y < 0 || (uint32_t)x >= width || (uint32_t)y >= height) {
        return KERNAL_ERR_BAD_ARGUMENT;
    }
    return pixels[(uint32_t)y * width + (uint32_t)x];
}

/**
 * A pixel's colour, for POINT.
 *
 * @param io  the machine
 * @param x   column
 * @param y   row
 * @return    the colour, or KERNAL_ERR_BAD_ARGUMENT off the bitmap
 */
static int64_t io_gfx_pixel(basic_io_t *io, int x, int y) {
    (void)io;
    return machine_pixel(x, y);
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
    .cursor_get  = io_cursor_get,
    .cursor_set  = io_cursor_set,
    .clear       = io_clear,
    .colors      = io_colors,
    .border      = io_border,
    .ticks       = io_ticks,
    .memory      = io_memory,
    .open        = io_open,
    .read        = io_read,
    .close       = io_close,
    .stat        = io_stat,
    .opendir     = io_opendir,
    .readdir     = io_readdir,
    .chdir       = io_chdir,
    .getcwd      = io_getcwd,
    .drive_get   = io_drive_get,
    .drive_set   = io_drive_set,
    .drive_info  = io_drive_info,
    .run         = io_run,
    .show        = io_show,
    .gfx_mode    = io_gfx_mode,
    .gfx_set     = io_gfx_set,
    .gfx_info    = io_gfx_info,
    .gfx_pen     = io_gfx_pen,
    .gfx_plot    = io_gfx_plot,
    .gfx_line    = io_gfx_line,
    .gfx_pixel   = io_gfx_pixel,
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
    col = row  = 0;
    line_count = line_next = 0;
    key_count = key_next = 0;
    memset(handles, 0, sizeof handles);
    cwd[0] = '\0';
    width = height = 0;
    for (uint32_t i = 0; i < 256; i++) {
        palette[i] = i * 0x010101;
    }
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
 * Forgets what was printed.
 */
void machine_clear_output(void) {
    output_length = 0;
    output[0]     = 0;
}

/**
 * Adds a line for the keyboard to type when asked for one.
 *
 * @param line  the line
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
    uint32_t n = 0;
    for (uint32_t h = 0; h < HANDLES; h++) {
        n += handles[h].used;
    }
    return n;
}
