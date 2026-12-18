/*
 * The tests' platform (fake.h) and the test runner.
 */
#include <stdlib.h>
#include <string.h>
#include "fake.h"

#define ARENA  (16 * 1024 * 1024)
#define SCRIPT 256

int        checks, failures;
tv_cell_t  fake_screen[FAKE_ROWS][FAKE_COLS];
tv_point_t fake_cursor;
bool       fake_cursor_on;
bool       fake_ended;

/* One step of the script: a key, or the mouse at a cell with buttons. */
typedef struct {
    bool       is_mouse;
    int        key;
    tv_point_t where;
    uint8_t    buttons;
} step_t;

static step_t     script[SCRIPT];
static size_t     script_len, script_at;
static uint64_t   now;
static tv_point_t mouse_where;
static uint8_t    mouse_buttons;
static uint8_t   *arena;
static size_t     arena_used;

/**
 * Records one check; prints it if it failed.
 *
 * @param ok    whether it passed
 * @param file  the test's file
 * @param line  its line
 */
void check(bool ok, const char *file, int line) {
    checks++;
    if (!ok) {
        failures++;
        printf("FAIL %s:%d\n", file, line);
    }
}

/**
 * More memory, from the arena.
 *
 * @param bytes  how many
 * @return       the memory, or NULL when the arena is used up
 */
static void *grow(size_t bytes) {
    if (arena_used + bytes > ARENA) {
        return NULL;
    }
    void *p = arena + arena_used;
    arena_used += bytes;
    return p;
}

/**
 * The next scripted key, if the next step is one.
 *
 * @return  the key, or KEY_NONE
 */
static int get_key(void) {
    if (script_at < script_len && !script[script_at].is_mouse) {
        return script[script_at++].key;
    }
    return KEY_NONE;
}

/**
 * The mouse: a scripted step moves it or changes its buttons.
 *
 * @param where    receives its cell
 * @param buttons  receives its buttons
 * @return         true: there is a mouse
 */
static bool get_mouse(tv_point_t *where, uint8_t *buttons) {
    if (script_at < script_len && script[script_at].is_mouse) {
        mouse_where   = script[script_at].where;
        mouse_buttons = script[script_at].buttons;
        script_at++;
    }
    *where   = mouse_where;
    *buttons = mouse_buttons;
    return true;
}

/**
 * The ticks: they move on when the program waits.
 *
 * @return  ticks
 */
static uint64_t ticks(void) {
    return now;
}

/**
 * Keeps what the program shows: only the part drawn changes, as on the
 * real screen.
 *
 * @param cells      the cells
 * @param w          columns
 * @param h          rows
 * @param area       the part drawn
 * @param cursor     the cursor
 * @param cursor_on  whether it shows
 */
static void show(const tv_cell_t *cells, int w, int h, tv_rect_t area, tv_point_t cursor,
                 bool cursor_on) {
    (void)h;
    for (int y = area.a.y; y < area.b.y; y++) {
        memcpy(&fake_screen[y][area.a.x], &cells[y * w + area.a.x],
               (size_t)(area.b.x - area.a.x) * sizeof(tv_cell_t));
    }
    fake_cursor    = cursor;
    fake_cursor_on = cursor_on;
}

/**
 * Waits: time moves on; with the script used up, a modal view is
 * cancelled and the program told to quit, so no test hangs.
 */
static void wait_frame(void) {
    now += 1;
    if (script_at >= script_len) {
        tv_event_t e      = { .what = TV_EV_COMMAND };
        e.message.command = tv_the_top_view ? TV_CM_CANCEL : TV_CM_QUIT;
        tv_program_put_event(&e);
    }
}

/**
 * Gives the screen's size.
 *
 * @param w  receives the columns
 * @param h  receives the rows
 */
static void begin(int *w, int *h) {
    *w = FAKE_COLS;
    *h = FAKE_ROWS;
}

/**
 * Notes that the program ended.
 */
static void end(void) {
    fake_ended = true;
}

/**
 * The tests' platform.
 *
 * @return  it
 */
const tv_platform_t *fake_platform(void) {
    static const tv_platform_t platform = {
        .grow = grow, .get_key = get_key, .get_mouse = get_mouse, .ticks = ticks,
        .show = show, .wait = wait_frame, .begin = begin, .end = end,
    };
    return &platform;
}

/**
 * Starts a test afresh: an empty script, the mouse at (0, 0) without
 * buttons, a new arena.
 */
void fake_reset(void) {
    script_len = script_at = 0;
    mouse_where            = tv_point(0, 0);
    mouse_buttons          = 0;
    now                    = 1000;
    arena_used             = 0;
    fake_ended             = false;
    memset(fake_screen, 0, sizeof fake_screen);
}

/**
 * Adds a key to the script.
 *
 * @param key  the key
 */
void fake_key(int key) {
    script[script_len++] = (step_t){ .key = key };
}

/**
 * Adds keys for the characters of a text to the script.
 *
 * @param s  the text
 */
void fake_keys(const char *s) {
    for (; *s; s++) {
        fake_key((unsigned char)*s);
    }
}

/**
 * Adds a mouse step to the script.
 *
 * @param x        its column
 * @param y        its row
 * @param buttons  the buttons down
 */
void fake_mouse(int x, int y, uint8_t buttons) {
    script[script_len++] = (step_t){ .is_mouse = true, .where = { x, y }, .buttons = buttons };
}

/**
 * Starts a program on the fake platform.
 *
 * @param app  the program
 * @return     true if it started
 */
bool fake_start(tv_program_t *app) {
    fake_reset();
    return tv_program_init(app, fake_platform());
}

/**
 * The character shown in a cell.
 *
 * @param x  column
 * @param y  row
 * @return   the character
 */
char fake_char(int x, int y) {
    return (char)fake_screen[y][x].ch;
}

/**
 * Whether a text is shown at a place.
 *
 * @param x  its first column
 * @param y  its row
 * @param s  the text
 * @return   true if it is
 */
bool fake_text(int x, int y, const char *s) {
    for (int i = 0; s[i]; i++) {
        if (x + i >= FAKE_COLS || fake_char(x + i, y) != s[i]) {
            return false;
        }
    }
    return true;
}

/**
 * Runs the tests.
 *
 * @return  0 if all passed, else 1
 */
int main(void) {
    arena = malloc(ARENA);
    test_core();
    test_program();
    test_window();
    test_menu();
    test_controls();
    test_filedlg();
    test_editor();
    printf("tvision: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
