/*
 * A BASIC session (session.h).
 */
#include "basic/session.h"
#include "basic/parser.h"
#include "basic/semantic.h"
#include "basic/wedge.h"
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
void session_put(session_t *s, const char *text) {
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
    session_put(s, text + i);
}

/**
 * Prints text in capitals.
 *
 * @param s       the session
 * @param text    the text
 * @param length  its length
 */
static void put_upper(session_t *s, const char *text, uint32_t length) {
    for (uint32_t i = 0; i < length; i++) {
        char upper = wildcard_upper(text[i]);
        s->io->write(s->io, &upper, 1);
    }
}

/**
 * Prints an error, as ?DIVISION BY ZERO ERROR, and in a program where:
 * ?SYNTAX ERROR IN GUESS.BAS LINE 12. STOP (CTRL+ESC) prints ?BREAK, and
 * ERROR n for a number no error has ?ERROR n.
 *
 * @param s        the session
 * @param program  the error is in the program, not a line typed
 */
static void report(session_t *s, bool program) {
    basic_error_code_t code = s->errors.code;
    uint32_t           line = s->errors.line;
    if (code == BASIC_ERR_NUMBERED) {
        int32_t number = s->errors.number;
        session_put(s, number < 0 ? "?ERROR -" : "?ERROR ");
        put_number(s, number < 0 ? -(uint64_t)number : (uint64_t)number, 10, 1);
    } else if (code == BASIC_ERR_USER_ERROR) {
        session_put(s, "?");
        put_upper(s, s->errors.text, s->errors.text_length);
        session_put(s, s->errors.text_length > 0 ? " ERROR" : "ERROR");
    } else {
        session_put(s, "?");
        session_put(s, basic_error_message(code));
        session_put(s, code == BASIC_ERR_BREAK ? "" : " ERROR");
    }

    if (program && line != 0) {
        const char *name   = program_file_name(&s->program, line);
        uint32_t    length = 0;
        while (name[length]) {
            length++;
        }
        session_put(s, " IN ");
        put_upper(s, name, length);
        session_put(s, " LINE ");
        put_number(s, BASIC_LINE_NUMBER(line), 10, 1);
    }
    session_put(s, "\n");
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
    s->interp.program = &s->program;
    wedge_reset(s);
    forget(s);
}

/**
 * Parses and analyses a line typed at READY. After REPARSE it is only
 * parsed, to the cut, which the parser then finds the error at.
 *
 * @param s       the session
 * @param line    the line
 * @param length  its length
 * @param arena   where its tree goes
 * @param p       the parser to use
 * @param sem     the analysis to use
 * @return        its tree
 */
static ast_node_t *check_line(session_t *s, const char *line, uint32_t length, ast_arena_t *arena,
                              parser_t *p, semantic_t *sem) {
    s->errors.position = NULL;
    ast_arena_init(arena, s->line_area, s->sizes.line, &s->errors);
    parser_init(p, line, length, true, arena, &s->errors);
    semantic_init(sem, &s->symbols, arena, true, &s->errors);
    ast_node_t *tree   = parser_parse(p);
    s->errors.position = NULL;
    if (s->errors.cut) {
        basic_raise(&s->errors, BASIC_ERR_SYNTAX, s->errors.line);
    }
    semantic_analyze(sem, tree);
    return tree;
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
        /* Some errors are checked again, to find the one fbc reports. */
        if (!running && semantic_again(&s->errors)) {
            symbols_rollback(&s->symbols, mark);
            check_line(s, line, length, &arena, &p, &sem);
        }
        semantic_done(&s->errors);
        if (!running) {
            symbols_rollback(&s->symbols, mark);
        } else {
            s->interp.err = basic_error_value(&s->errors);
        }
        interp_recover(&s->interp);
        if (s->errors.code == BASIC_ERR_BREAK) {
            interp_silence(&s->interp);
        }
        report(s, false);
        return;
    }

    ast_node_t *tree = check_line(s, line, length, &arena, &p, &sem);
    running          = true;
    interp_run(&s->interp, tree, &s->symbols);
}

/**
 * Selects a device again after a while on another: the one selected
 * before, if there was one and it was another.
 *
 * @param s         the session
 * @param selected  the device selected before, or a KERNAL_ERR_* code
 * @param device    the device used for the while
 */
static void select_again(session_t *s, int64_t selected, int64_t device) {
    if (selected >= 0 && selected != device) {
        s->io->drive_set(s->io, (int)selected);
    }
}

/**
 * Runs the loaded native program (.PRG) and says how it crashed, if it
 * did: "?ILLEGAL ADDRESS ERROR AT 04001020".
 *
 * @param s  the session
 */
static void run_native(session_t *s) {
    kernal_run_info_t info;
    int64_t           selected = s->io->drive_get(s->io);
    int64_t           device   = s->program.device > 0 ? s->program.device : selected;

    /* From the device it was loaded from; the one selected is selected
     * again after. */
    int64_t r = device != selected ? s->io->drive_set(s->io, (int)device) : 0;
    r         = r < 0 ? r : s->io->run(s->io, s->program.files[0].name, &info);
    select_again(s, selected, device);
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
    session_put(s, "?");
    session_put(s, what);
    session_put(s, " ERROR AT ");
    put_number(s, info.address, 16, info.address >> 32 ? 16 : 8);
    if (info.vector == 14) {
        session_put(s, " (ADDRESS ");
        put_number(s, info.fault_address, 16, info.fault_address >> 32 ? 16 : 8);
        session_put(s, ")");
    }
    session_put(s, "\n");
}

/**
 * Parses and analyses the loaded program, as check_line does a line.
 *
 * @param s        the session
 * @param arena    where its tree goes
 * @param symbols  its symbols, made anew
 * @param sem      the analysis to use
 * @return         its tree
 */
static ast_node_t *check_program(session_t *s, ast_arena_t *arena, symbols_t *symbols,
                                 semantic_t *sem) {
    s->errors.position = NULL;
    ast_arena_init(arena, s->program_area, s->sizes.program, &s->errors);
    ast_node_t *tree   = program_parse(&s->program, arena);
    s->errors.position = NULL;
    if (s->errors.cut) {
        basic_raise(&s->errors, BASIC_ERR_SYNTAX, s->errors.line);
    }
    symbols_init(symbols, arena);
    semantic_init(sem, symbols, arena, false, &s->errors);
    semantic_analyze(sem, tree);
    return tree;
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
        /* Some errors are checked again, to find the one fbc reports. */
        if (!running && semantic_again(&s->errors)) {
            check_program(s, &arena, &symbols, &sem);
        }
        semantic_done(&s->errors);
        if (running) {
            interp_recover(&s->interp);
            interp_leave_program(&s->interp);
            interp_silence(&s->interp);
            s->interp.err = basic_error_value(&s->errors);
        }
        report(s, true);
        return;
    }

    /* Checked before the first line runs. */
    ast_node_t *tree = check_program(s, &arena, &symbols, &sem);

    interp_silence(&s->interp);
    interp_enter_program(&s->interp);
    running = true;
    interp_run(&s->interp, tree, &symbols);
    running = false;
    interp_leave_program(&s->interp);
}

/**
 * Loads a program, saying why if it cannot: from the device LOAD named
 * (LOAD "X",9), which stays selected only while it loads, as on the C64.
 *
 * @param s  the session
 * @return   true if it was loaded
 */
static bool load(session_t *s) {
    static int64_t selected, device;
    selected = s->io->drive_get(s->io);
    device   = s->interp.request_device > 0 ? s->interp.request_device : selected;
    if (basic_setjmp(&s->errors.jump) != 0) {
        select_again(s, selected, device);
        report(s, false);
        return false;
    }

    /* Not there: no program is left, as after any LOAD that failed. */
    int64_t r = device != selected ? s->io->drive_set(s->io, (int)device) : 0;
    if (r < 0) {
        program_clear(&s->program);
        basic_raise(&s->errors, basic_kernal_error(r), 0);
    }
    program_load(&s->program, s->interp.request_name);
    s->program.device = device > 0 ? (int)device : 0;
    select_again(s, selected, device);
    return true;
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
        interp_silence(&s->interp);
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
 * Runs a wedge command: a drive's error shows as its status, others as
 * BASIC's errors (?BREAK). / and ^ load a program; ^ runs it too.
 *
 * @param s       the session
 * @param line    the line
 * @param length  its length
 */
static void wedge(session_t *s, const char *line, uint32_t length) {
    if (basic_setjmp(&s->errors.jump) != 0) {
        interp_recover(&s->interp);
        if (!wedge_failed(s, s->errors.code)) {
            report(s, false);
        }
        return;
    }

    wedge_result_t result = wedge_run(s, line, length);
    if (result != WEDGE_DONE && load(s) && result == WEDGE_LOAD_RUN) {
        handle(s, REQUEST_RUN);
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
    if (wedge_is(line, length)) {
        wedge(s, line, length);
        s->io->cursor_show(s->io, 1);
        return;
    }

    s->interp.request = REQUEST_NONE;
    run_line(s, line, length);
    interp_request_t request = s->interp.request;
    s->interp.request        = REQUEST_NONE;
    handle(s, request);

    /* LOCATE , , 0 hid the cursor for the program, not for READY. */
    s->io->cursor_show(s->io, 1);
}
