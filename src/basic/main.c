/*
 * BASIC.PRG: C64OS BASIC at READY. Each line typed is parsed, checked and
 * run at once (docs/basic.md, "The prompt and programs"), and variables
 * are kept from line to line. LOAD and RUN of program files come next.
 * Until BASIC replaces the kernel's own READY., an empty line goes back
 * to it.
 *
 * BASIC divides the BASIC area up itself (docs/memory-map.md): the
 * prompt's symbols, the syntax tree of the line being run, and the heap
 * for strings, arrays and the frames of calls.
 */
#include "sdk/c64os.h"
#include "basic/interpreter/interpreter.h"
#include "basic/parser.h"
#include "basic/semantic.h"

#define LINE_MAX 256

#define BASIC_AREA   0x01000000ULL
#define BASIC_SIZE   0x01000000ULL /* 16 MiB */
#define SYMBOLS_SIZE 0x00080000ULL /* the prompt's symbols, kept between lines */
#define TREE_SIZE    0x00400000ULL /* the syntax tree of one line */
#define HEAP_BASE    (BASIC_AREA + SYMBOLS_SIZE + TREE_SIZE)

static basic_error_t errors;
static ast_arena_t   symbol_arena;
static symbols_t     symbols;
static heap_t        heap;
static interp_t      interp;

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
 * @return      its length
 */
static int io_read_line(basic_io_t *io, char *buf, int size) {
    (void)io;
    return k_readline(buf, size);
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

static basic_io_t machine = {
    io_write,  io_read_line, io_get_key, io_try_key, io_cursor_get, io_cursor_set, io_clear,
    io_colors, io_border,    io_ticks,   io_memory,  K_WHITE,       K_BLACK,
};

/**
 * Prints an error, as ?DIVISION BY ZERO ERROR; at READY. there is no
 * line to name. ESC prints ?BREAK.
 *
 * @param code  the error
 */
static void report(basic_error_code_t code) {
    k_puts("?");
    k_puts(basic_error_message(code));
    k_puts(code == BASIC_ERR_BREAK ? "\n" : " ERROR\n");
}

/**
 * Forgets the prompt's variables and symbols (CLR, NEW).
 */
static void forget(void) {
    interp_clear(&interp);
    interp.request = REQUEST_NONE;
    ast_arena_init(&symbol_arena, (void *)(uintptr_t)BASIC_AREA, SYMBOLS_SIZE, &errors);
    symbols_init(&symbols, &symbol_arena);
}

/**
 * Parses, checks and runs one line. An error found before it runs
 * declares nothing; one while it runs keeps what was done until then.
 *
 * @param line    the line
 * @param length  its length
 */
static void run_line(const char *line, uint32_t length) {
    static ast_arena_t    arena;
    static parser_t       p;
    static semantic_t     s;
    static symbols_mark_t mark;
    static bool           running;

    mark    = symbols_mark(&symbols);
    running = false;
    if (basic_setjmp(&errors.jump) != 0) {
        if (!running) {
            symbols_rollback(&symbols, mark);
        }
        interp_recover(&interp);
        report(errors.code);
        return;
    }

    ast_arena_init(&arena, (void *)(uintptr_t)(BASIC_AREA + SYMBOLS_SIZE), TREE_SIZE, &errors);
    parser_init(&p, line, length, true, &arena, &errors);
    semantic_init(&s, &symbols, &arena, true, &errors);
    ast_node_t *program = parser_parse(&p);
    semantic_analyze(&s, program);
    running = true;
    interp_run(&interp, program, symbols.globals);
}

/**
 * Takes the colours BASIC starts with from the cell under the cursor: the
 * KERNAL has no call to read them.
 */
static void take_colours(void) {
    int col, row;
    k_cursor_get(&col, &row);
    const volatile screen_cell_t *cell = &K_SCREEN_TEXT[row * K_SCREEN_REGS->cols + col];
    machine.fg                         = cell->fg;
    machine.bg                         = cell->bg;
}

/**
 * Runs lines until an empty one.
 *
 * @return  0
 */
int main(void) {
    char line[LINE_MAX];

    take_colours();
    heap_init(&heap, (void *)(uintptr_t)HEAP_BASE, BASIC_AREA + BASIC_SIZE - HEAP_BASE, &errors);
    interp_init(&interp, &heap, &machine, &errors);
    forget();
    k_puts("C64OS BASIC. AN EMPTY LINE GOES BACK TO THE KERNEL.\nREADY.\n");

    for (;;) {
        int length = k_readline(line, LINE_MAX);
        if (length <= 0) {
            return 0;
        }
        run_line(line, (uint32_t)length);
        if (interp.request != REQUEST_NONE) {
            forget();
        }
        k_puts("READY.\n");
    }
}
