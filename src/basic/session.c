/*
 * A BASIC session (session.h).
 */
#include "basic/session.h"
#include "basic/parser.h"
#include "basic/semantic.h"
#include "lib/wildcard.h"

/* What a native program crashed on, by CPU exception, as the kernel's
 * RUN said it. */
static const struct {
    uint32_t    vector;
    const char *text;
} crashes[] = {
    { 0,  "DIVISION BY ZERO"    },
    { 6,  "ILLEGAL INSTRUCTION" },
    { 12, "ILLEGAL ADDRESS"     },
    { 13, "PROTECTION"          },
    { 14, "ILLEGAL ADDRESS"     },
};

/**
 * Prints text.
 *
 * @param s     the session
 * @param text  the text, NUL-terminated
 */
static void put(session_t *s, const char *text) {
    uint32_t length = 0;
    while (text[length]) {
        length++;
    }
    s->io->write(s->io, text, length);
}

/**
 * Prints a whole number in decimal, or in hexadecimal with at least a
 * number of digits.
 *
 * @param s       the session
 * @param value   the number
 * @param radix   10 or 16
 * @param digits  the least number of digits
 */
static void put_number(session_t *s, uint64_t value, uint32_t radix, uint32_t digits) {
    char     text[24];
    uint32_t i = sizeof text - 1;
    text[i]    = '\0';
    do {
        text[--i] = "0123456789ABCDEF"[value % radix];
        value /= radix;
    } while (value || sizeof text - 1 - i < digits);
    put(s, text + i);
}

/**
 * Prints an error, as ?DIVISION BY ZERO ERROR, and in a program where:
 * ?SYNTAX ERROR IN GUESS.BAS LINE 12. STOP (CTRL+ESC) prints ?BREAK.
 *
 * @param s        the session
 * @param program  the error is in the program, not a line typed
 */
static void report(session_t *s, bool program) {
    basic_error_code_t code = s->errors.code;
    uint32_t           line = s->errors.line;
    put(s, "?");
    put(s, basic_error_message(code));
    put(s, code == BASIC_ERR_BREAK ? "" : " ERROR");

    if (program && line != 0) {
        put(s, " IN ");
        for (const char *c = program_file_name(&s->program, line); *c; c++) {
            char upper = wildcard_upper(*c);
            s->io->write(s->io, &upper, 1);
        }
        put(s, " LINE ");
        put_number(s, BASIC_LINE_NUMBER(line), 10, 1);
    }
    put(s, "\n");
}

/**
 * Forgets the prompt's variables and symbols, and closes its files (CLR,
 * NEW).
 *
 * @param s  the session
 */
static void forget(session_t *s) {
    interp_clear(&s->interp);
    interp_close_files(&s->interp);
    ast_arena_init(&s->symbol_arena, s->symbol_area, s->sizes.symbols, &s->errors);
    symbols_init(&s->symbols, &s->symbol_arena);
}

/**
 * Sets up a session: the BASIC area divided up, no variables, no program.
 *
 * @param s      the session
 * @param io     the machine
 * @param area   the BASIC area, 16-byte aligned
 * @param size   its size; more than the sizes together
 * @param sizes  how much of it each part gets
 */
void session_init(session_t *s, basic_io_t *io, uint8_t *area, uint64_t size,
                  const session_sizes_t *sizes) {
    s->io           = io;
    s->sizes        = *sizes;
    s->symbol_area  = area;
    s->line_area    = s->symbol_area + sizes->symbols;
    s->program_area = s->line_area + sizes->line;

    /* The text after the program's tree, the heap after both. */
    uint8_t *text = s->program_area + sizes->program;
    uint8_t *heap = text + sizes->text;
    program_init(&s->program, io, (char *)text, sizes->text, &s->errors);
    heap_init(&s->heap, heap, (uint64_t)(area + size - heap), &s->errors);
    interp_init(&s->interp, &s->heap, io, &s->errors);
    forget(s);
}

/**
 * Parses, checks and runs one line. An error found before it runs
 * declares nothing; one while it runs keeps what was done until then.
 *
 * @param s       the session
 * @param line    the line
 * @param length  its length
 */
static void run_line(session_t *s, const char *line, uint32_t length) {
    static ast_arena_t    arena;
    static parser_t       p;
    static semantic_t     sem;
    static symbols_mark_t mark;
    static bool           running;

    mark    = symbols_mark(&s->symbols);
    running = false;
    if (basic_setjmp(&s->errors.jump) != 0) {
        /* An error the parser finds once told where to stop (semantic_cut). */
        if (s->errors.code == BASIC_ERR_REPARSE) {
            ast_arena_init(&arena, s->line_area, s->sizes.line, &s->errors);
            parser_init(&p, line, length, true, &arena, &s->errors);
            parser_parse(&p);
            basic_raise(&s->errors, BASIC_ERR_SYNTAX, s->errors.line);
        }
        s->errors.cut = NULL;
        if (!running) {
            symbols_rollback(&s->symbols, mark);
        } else {
            s->interp.err = basic_error_number(s->errors.code);
        }
        interp_recover(&s->interp);
        report(s, false);
        return;
    }

    ast_arena_init(&arena, s->line_area, s->sizes.line, &s->errors);
    parser_init(&p, line, length, true, &arena, &s->errors);
    semantic_init(&sem, &s->symbols, &arena, true, &s->errors);
    ast_node_t *tree = parser_parse(&p);
    semantic_analyze(&sem, tree);
    running = true;
    interp_run(&s->interp, tree, s->symbols.globals);
}

/**
 * Runs the loaded native program (.PRG) and says how it crashed, if it
 * did: "?ILLEGAL ADDRESS ERROR AT 04001020".
 *
 * @param s  the session
 */
static void run_native(session_t *s) {
    kernal_run_info_t info;
    int64_t           r = s->io->run(s->io, s->program.files[0].name, &info);
    if (r < 0) {
        s->errors.code = basic_kernal_error(r);
        report(s, false);
        return;
    }
    /* Ended, or stopped with STOP: either way it just stops, silently. */
    if (!info.crashed) {
        return;
    }

    const char *what = "PROGRAM CRASHED";
    for (uint32_t i = 0; i < sizeof crashes / sizeof crashes[0]; i++) {
        what = crashes[i].vector == info.vector ? crashes[i].text : what;
    }
    put(s, "?");
    put(s, what);
    put(s, " ERROR AT ");
    put_number(s, info.address, 16, info.address >> 32 ? 16 : 8);
    if (info.vector == 14) {
        put(s, " (ADDRESS ");
        put_number(s, info.fault_address, 16, info.fault_address >> 32 ? 16 : 8);
        put(s, ")");
    }
    put(s, "\n");
}

/**
 * RUN: checks the whole loaded program, then runs it from the start with
 * variables of its own; the prompt's are as they were afterwards.
 *
 * @param s  the session
 */
static void run_program(session_t *s) {
    static ast_arena_t arena;
    static symbols_t   symbols;
    static semantic_t  sem;
    static bool        running;

    running = false;
    if (basic_setjmp(&s->errors.jump) != 0) {
        /* An error the parser finds once told where to stop (semantic_cut). */
        if (s->errors.code == BASIC_ERR_REPARSE) {
            ast_arena_init(&arena, s->program_area, s->sizes.program, &s->errors);
            program_parse(&s->program, &arena);
            basic_raise(&s->errors, BASIC_ERR_SYNTAX, s->errors.line);
        }
        s->errors.cut = NULL;
        if (running) {
            interp_recover(&s->interp);
            interp_leave_program(&s->interp);
            s->interp.err = basic_error_number(s->errors.code);
        }
        report(s, true);
        return;
    }

    /* Checked before the first line runs. */
    ast_arena_init(&arena, s->program_area, s->sizes.program, &s->errors);
    ast_node_t *tree = program_parse(&s->program, &arena);
    symbols_init(&symbols, &arena);
    semantic_init(&sem, &symbols, &arena, false, &s->errors);
    semantic_analyze(&sem, tree);

    interp_enter_program(&s->interp);
    running = true;
    interp_run(&s->interp, tree, symbols.globals);
    running = false;
    interp_leave_program(&s->interp);
}

/**
 * Loads a program, saying why if it cannot.
 *
 * @param s  the session
 */
static void load(session_t *s) {
    if (basic_setjmp(&s->errors.jump) != 0) {
        report(s, false);
        return;
    }
    program_load(&s->program, s->interp.request_name);
}

/**
 * Does what a line asked for once it stopped: LOAD, RUN, CLR or NEW.
 *
 * @param s        the session
 * @param request  what it asked for
 */
static void handle(session_t *s, interp_request_t request) {
    switch (request) {
    case REQUEST_LOAD:
        load(s);
        break;
    case REQUEST_RUN:
        if (!s->program.loaded) {
            s->errors.code = BASIC_ERR_NO_PROGRAM;
            report(s, false);
        } else if (s->program.native) {
            run_native(s);
        } else {
            run_program(s);
        }
        break;
    case REQUEST_NEW:
        program_clear(&s->program);
        forget(s);
        break;
    case REQUEST_CLR:
        forget(s);
        break;
    default:
        break;
    }
}

/**
 * Runs a line typed at READY., and what it asks for.
 *
 * @param s       the session
 * @param line    the line
 * @param length  its length
 */
void session_line(session_t *s, const char *line, uint32_t length) {
    s->interp.request = REQUEST_NONE;
    run_line(s, line, length);
    interp_request_t request = s->interp.request;
    s->interp.request        = REQUEST_NONE;
    handle(s, request);
}
