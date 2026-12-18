/*
 * The platform for programs on SIXTYFOUR OS (sdk/sixtyfour.h): the heap,
 * the keys, the mouse in text mode, the 60 Hz ticks, and text memory as the
 * screen. The program gets the screen in text mode; the text and cursor it
 * found are put back when it ends, so BASIC goes on where it left off.
 * The host tests use a platform of their own instead of this one.
 */
#include "tvision/tvision.h"
#include "sdk/sixtyfour.h"

#define MAX_CELLS (SCREEN_TEXT_ROOM / sizeof(screen_cell_t))

static screen_cell_t *saved; /* the screen as the program found it */
static int            saved_col, saved_row, saved_cursor;
static uint32_t       cols, rows;

/**
 * More memory, from the program's heap.
 *
 * @param bytes  how many
 * @return       the memory, or NULL
 */
static void *grow(size_t bytes) {
    return k_mem_grow((int64_t)bytes);
}

/**
 * The next key, without waiting.
 *
 * @return  the key, or KEY_NONE
 */
static int get_key(void) {
    return k_trykey();
}

/**
 * Where the mouse is, in columns and rows, and its buttons.
 *
 * @param where    receives its cell
 * @param buttons  receives TV_MB_LEFT and TV_MB_RIGHT
 * @return         false if there is no mouse
 */
static bool get_mouse(tv_point_t *where, uint8_t *buttons) {
    kernal_mouse_t m;
    if (k_mouse_get(&m) < 0) {
        return false;
    }
    *where   = tv_point(m.x, m.y);
    *buttons = (uint8_t)(m.buttons & (TV_MB_LEFT | TV_MB_RIGHT));
    return true;
}

/**
 * The 60 Hz tick counter.
 *
 * @return  ticks
 */
static uint64_t ticks(void) {
    return k_ticks();
}

/**
 * Copies a part of the screen buffer into text memory, where it shows
 * within a frame, and puts the cursor.
 *
 * @param cells      the cells, row by row
 * @param w          columns
 * @param h          rows
 * @param area       the part that was drawn: only its cells are copied
 * @param cursor     the cursor's cell
 * @param cursor_on  whether it shows
 */
static void show(const tv_cell_t *cells, int w, int h, tv_rect_t area, tv_point_t cursor,
                 bool cursor_on) {
    (void)h;
    for (int y = area.a.y; y < area.b.y; y++) {
        for (int x = area.a.x; x < area.b.x; x++) {
            size_t i = (size_t)y * (size_t)w + (size_t)x;
            if (i >= MAX_CELLS) {
                break;
            }
            K_SCREEN_TEXT[i].ch = cells[i].ch;
            K_SCREEN_TEXT[i].fg = cells[i].fg;
            K_SCREEN_TEXT[i].bg = cells[i].bg;
        }
    }
    if (cursor_on) {
        k_cursor_set(cursor.x, cursor.y);
    }
    k_cursor_show(cursor_on);
}

/**
 * Waits for the next frame: nothing happened.
 */
static void wait_frame(void) {
    k_gfx_sync();
}

/**
 * Takes the screen in text mode and puts its text and cursor aside.
 *
 * @param w  receives the columns
 * @param h  receives the rows
 */
static void begin(int *w, int *h) {
    k_gfx_mode(SCREEN_MODE_TEXT);
    k_cursor_get(&saved_col, &saved_row);
    saved_cursor = k_cursor_show(-1);
    cols         = K_SCREEN_REGS->cols;
    rows         = K_SCREEN_REGS->rows;
    *w           = (int)cols;
    *h           = (int)rows;

    saved = tv_alloc((size_t)cols * rows * sizeof *saved);
    for (size_t i = 0; saved && i < (size_t)cols * rows && i < MAX_CELLS; i++) {
        saved[i].ch = K_SCREEN_TEXT[i].ch;
        saved[i].fg = K_SCREEN_TEXT[i].fg;
        saved[i].bg = K_SCREEN_TEXT[i].bg;
    }
}

/**
 * Puts back the screen and the cursor as the program found them, and takes
 * the mouse pointer away.
 */
static void end(void) {
    k_mouse_end();
    for (size_t i = 0; saved && i < (size_t)cols * rows && i < MAX_CELLS; i++) {
        K_SCREEN_TEXT[i].ch = saved[i].ch;
        K_SCREEN_TEXT[i].fg = saved[i].fg;
        K_SCREEN_TEXT[i].bg = saved[i].bg;
    }
    k_cursor_set(saved_col, saved_row);
    k_cursor_show(saved_cursor);
}

/**
 * The platform of SIXTYFOUR OS.
 *
 * @return  it
 */
const tv_platform_t *tv_sixtyfour(void) {
    static const tv_platform_t platform = {
        .grow      = grow,
        .get_key   = get_key,
        .get_mouse = get_mouse,
        .ticks     = ticks,
        .show      = show,
        .wait      = wait_frame,
        .begin     = begin,
        .end       = end,
    };
    return &platform;
}
