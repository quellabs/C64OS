/*
 * The command statements (docs/basic.md, the tables of statements): the
 * screen's colours and cursor, waiting, memory, random numbers, and the
 * prompt's own LOAD, RUN, CLR, NEW and HELP; the drive and graphics
 * commands are handed on to drives.c and graphics.c. Arguments left out
 * (COLOR , 2) are OMITTED nodes and keep what was there.
 */
#include "basic/builtins.h"
#include "basic/interpreter/runtime.h"

/* BEEP's tone, as FreeBASIC's on Windows, and how long BEEP waits for it. */
#define BEEP_HZ    1000
#define BEEP_MS    250
#define BEEP_TICKS 16

#define CLS_DEFAULT INT64_MIN /* CLS without a mode */

static const char help_text[] =
    "STATEMENTS: PRINT INPUT LINE INPUT DIM VAR CONST REDIM ERASE SWAP TYPE DECLARE\n"
    "WITH SCOPE IF SELECT FOR DO WHILE GOTO ON EXIT CONTINUE END SUB FUNCTION\n"
    "CONSTRUCTOR DESTRUCTOR PROPERTY OPERATOR RETURN ON ERROR ERROR DATA READ\n"
    "RESTORE CLS COLOR LOCATE BORDER\n"
    "BEEP SOUND PLAY PLAYFILE INSTRUMENT SILENCE\n"
    "SLEEP RANDOMIZE POKE POKE32 SCREEN SCREENRES PALETTE SCREENINFO PSET LINE OPEN\n"
    "CLOSE WRITE CHDIR MKDIR RMDIR KILL NAME FILECOPY LOAD RUN CLR NEW SHOW HELP\n"
    "#INCLUDE\n"
    "DISK: @ @$ @#9 @CD @S @R @C @MD @RD @T /NAME ^NAME\n"
    "FUNCTIONS: ABS SGN INT FIX FRAC SQR SIN COS TAN ASIN ACOS ATN EXP LOG RND\n"
    "LEN LEFT RIGHT MID INSTR UCASE LCASE LTRIM RTRIM TRIM SPACE STRING STR VAL\n"
    "VALINT VALLNG VALUINT VALULNG CBYTE CUBYTE CSHORT CUSHORT CINT CUINT CLNG\n"
    "CULNG CLNGINT CULNGINT CSNG CDBL CSIGN CUNSG CAST IIF INSTRREV\n"
    "CHR ASC HEX OCT BIN LBOUND UBOUND CSRLIN POS RGB POINT PEEK PEEK32 FRE\n"
    "INKEY TIME TIMER ERR ERL EOF LOF FREEFILE DIR CURDIR COMMAND FILEEXISTS\n"
    "MKDIR RMDIR KILL NAME FILECOPY\n";

/**
 * COLOR fg, bg: the text colours; one left out stays as it is.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void color(interp_t *in, const ast_node_t *node) {
    if (argument(node, 0)) {
        in->fg = colour_value(in, argument(node, 0));
    }
    if (argument(node, 1)) {
        in->bg = colour_value(in, argument(node, 1));
    }
    graphics_colors(in);
}

/**
 * The value of one of LOCATE's numbers, or a default if it is left out.
 *
 * @param in        the interpreter
 * @param node      the COMMAND or BUILTIN
 * @param index     the number's place, from 0
 * @param fallback  the default
 * @return          the value
 */
static int64_t locate_value(interp_t *in, const ast_node_t *node, uint32_t index,
                            int64_t fallback) {
    const ast_node_t *arg = argument(node, index);
    return arg ? eval_integer(in, arg) : fallback;
}

/**
 * LOCATE row, col, cursor, start, stop, as a statement and as a function:
 * moves the cursor, counting from 1 (one left out, or 0, stays as it is),
 * and turns the cursor on (1) or off (0) in text mode. As fbc's
 * fb_Locate, a row or column off the screen, or a row outside VIEW
 * PRINT's, moves nothing and is no
 * error; ERR is 0 either way (it locates again with nothing to change,
 * which clears the error). start and stop, the cursor's shape on a PC's
 * text screen, change nothing, as on fbc's own console.
 *
 * @param in    the interpreter
 * @param node  the COMMAND or BUILTIN
 * @return      where the cursor is: column + row * 256, in text mode
 *              + &H10000 if the cursor showed before
 */
double interp_locate(interp_t *in, const ast_node_t *node) {
    int col, row, cols, rows;
    in->io->cursor_get(in->io, &col, &row);
    in->io->screen_size(in->io, &cols, &rows);
    int64_t r      = locate_value(in, node, 0, 0);
    int64_t c      = locate_value(in, node, 1, 0);
    int64_t cursor = locate_value(in, node, 2, -1);
    locate_value(in, node, 3, 0);
    locate_value(in, node, 4, 0);

    /* Off the screen, or outside VIEW PRINT's rows, the cursor stays. */
    int64_t top, bottom;
    view_print_rows(in, &top, &bottom);
    in->err = 0;
    if ((r == 0 || (r >= top && r <= bottom)) && (c == 0 || (c >= 1 && c <= cols))) {
        col = c ? (int)c - 1 : col;
        row = r ? (int)r - 1 : row;
        in->io->cursor_set(in->io, col, row);
    }

    /* fbc's graphics screens have no cursor to turn on or off. */
    double place = (col + 1) + (row + 1) * 256.0;
    if (in->graphics.shown) {
        return place;
    }
    bool showed = in->io->cursor_show(in->io, cursor >= 0 ? cursor != 0 : -1);
    return place + (showed ? 0x10000 : 0);
}

/**
 * POKE and POKE32: writes a byte, or 32 bits, to the memory BASIC may
 * reach. POKE's value becomes a UBYTE as fbc converts it (300 is 44);
 * POKE32's must fit 32 bits.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void poke(interp_t *in, const ast_node_t *node) {
    int64_t  address = eval_integer(in, required(in, node, 0));
    int64_t  value   = eval_integer(in, required(in, node, 1));
    uint32_t size    = node->op == TOK_POKE ? 1 : 4;
    bool     fits    = size == 1 || (value >= -2147483648LL && value <= 4294967295LL);
    uint8_t *p       = address < 0 ? NULL : pointer_peeked(in, (uint64_t)address, size);
    if (!fits || !p) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }

    for (uint32_t i = 0; i < size; i++) {
        p[i] = (uint8_t)((uint64_t)value >> (8 * i));
    }
}

/**
 * LOAD's device: LOAD "GUESS.BAS",9 loads from device 9.
 *
 * @param in    the interpreter
 * @param node  the LOAD
 * @return      the device number
 */
static int load_device(interp_t *in, const ast_node_t *node) {
    int64_t device = eval_integer(in, argument(node, 1));
    if (device < 1 || device > 255) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
    return (int)device;
}

/**
 * Stops the line, and asks its caller to forget the variables (CLR), the
 * program too (NEW), to load a program (LOAD) or run it (RUN): they cannot
 * be done while the line still runs. A program cannot ask for them.
 *
 * @param in       the interpreter
 * @param node     the COMMAND
 * @param request  what to ask for
 */
__attribute__((noreturn)) static void stop_for(interp_t *in, const ast_node_t *node,
                                               interp_request_t request) {
    if (in->in_program) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
    if (request == REQUEST_LOAD) {
        eval_path(in, required(in, node, 0), in->request_name);
        in->request_device = argument(node, 1) ? load_device(in, node) : 0;
    }
    in->request = request;
    basic_longjmp(&in->end, 1);
}

/**
 * Runs RANDOMIZE [seed] [, algorithm], as FreeBASIC does: without a seed
 * (or with -1) one from the timer; the algorithm 0 (the Mersenne Twister)
 * unless given.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void randomize(interp_t *in, const ast_node_t *node) {
    double  seed      = argument(node, 0) ? eval_number(in, argument(node, 0)) : -1.0;
    int64_t algorithm = argument(node, 1) ? eval_integer(in, argument(node, 1)) : RANDOM_AUTO;
    random_randomize(&in->random, seed, (int32_t)algorithm, interp_timer(in));
}

/**
 * Runs SLEEP [ms] [, flag], as FreeBASIC does: until a key is pressed, or
 * for ms milliseconds or until a key; with flag 1, for all of ms whatever
 * keys are pressed (they stay for INKEY).
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void sleep_command(interp_t *in, const ast_node_t *node) {
    int64_t ms   = argument(node, 0) ? eval_integer(in, argument(node, 0)) : -1;
    int64_t flag = argument(node, 1) ? eval_integer(in, argument(node, 1)) : 0;
    if (flag == 1 && ms >= 0) {
        interp_wait(in, (uint64_t)ms * 60 / 1000, node->line);
        return;
    }
    interp_sleep(in, ms, node->line);
}

/**
 * Runs STOP or SYSTEM, which end the program as END does (fbc calls
 * fb_End for all three): the exit code is worked out, of no use here.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
__attribute__((noreturn)) static void stop_program(interp_t *in, const ast_node_t *node) {
    if (argument(node, 0)) {
        cell_t code = eval(in, argument(node, 0));
        cell_clear(in->heap, &code);
    }
    basic_longjmp(&in->end, 1);
}

/**
 * Clears VIEW PRINT's rows, or the whole screen when they are all of it,
 * and moves the cursor to the start of the first.
 *
 * @param in  the interpreter
 */
static void clear_text_rows(interp_t *in) {
    int64_t top, bottom;
    if (!view_print_set(in)) {
        in->io->clear(in->io);
        return;
    }
    view_print_rows(in, &top, &bottom);
    in->io->text_clear(in->io, (uint32_t)top - 1, (uint32_t)bottom - 1);
}

/**
 * CLS [mode] in text mode, as fbc's console: 1 does nothing, 2 (and CLS
 * alone) clears VIEW PRINT's rows, any other the whole screen.
 *
 * @param in    the interpreter
 * @param mode  the mode, or CLS_DEFAULT when it is left out
 */
static void cls_text(interp_t *in, int64_t mode) {
    if (mode == 1) {
        return;
    }
    if (mode == 2 || mode == CLS_DEFAULT) {
        clear_text_rows(in);
    } else {
        in->io->clear(in->io);
    }
}

/**
 * Runs CLS [mode]: clears the screen. In a graphics mode, as in
 * FreeBASIC, mode 0 clears it all, 2 VIEW PRINT's rows (all of them
 * without one), and any other only the view's pixels. CLS without a mode
 * is 1 where VIEW set a view, else 2 where VIEW PRINT did, else 0. The
 * cursor goes to the start of VIEW PRINT's top row, and unless the mode
 * is 2 the last point moves to the view's middle.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void cls(interp_t *in, const ast_node_t *node) {
    const ast_node_t *mode = argument(node, 0);
    int64_t           n    = mode ? eval_integer(in, mode) : CLS_DEFAULT;
    if (!in->graphics.shown) {
        cls_text(in, n);
        return;
    }

    n = n != CLS_DEFAULT ? n : in->graphics.view_set ? 1 : view_print_set(in) ? 2 : 0;
    if (n == 2) {
        clear_text_rows(in);
        return;
    }
    if (n != 0) {
        view_fill(in, in->bg);
        return;
    }
    int64_t top, bottom;
    view_print_rows(in, &top, &bottom);
    in->io->clear(in->io);
    in->io->cursor_set(in->io, 0, (int)top - 1);
    view_centre(in);
}

/**
 * Runs a command statement.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
void exec_command(interp_t *in, const ast_node_t *node) {
    if ((node->flags & AST_DISCARD) || !builtin_command(node->op)) {
        cell_t value = call_builtin(in, node); /* left("A", 1): its value is not used */
        cell_clear(in->heap, &value);
        return;
    }
    switch (node->op) {
    case TOK_CLS:
        cls(in, node);
        break;
    case TOK_COLOR:
        color(in, node);
        break;
    case TOK_LOCATE:
        interp_locate(in, node);
        break;
    case TOK_BEEP:
        in->io->sound(in->io, BEEP_HZ, BEEP_MS);
        interp_wait(in, BEEP_TICKS, node->line);
        break;
    case TOK_INSTRUMENT:
    case TOK_PLAY:
    case TOK_PLAYFILE:
    case TOK_SILENCE:
    case TOK_SOUND:
        exec_music(in, node);
        break;
    case TOK_BORDER:
        in->io->border(in->io, rgb_value(in, required(in, node, 0)));
        break;
    case TOK_RANDOMIZE:
        randomize(in, node);
        break;
    case TOK_SLEEP:
        sleep_command(in, node);
        break;
    case TOK_POKE:
    case TOK_POKE32:
        poke(in, node);
        break;
    case TOK_DEALLOCATE:
        allocate_free(in, node);
        break;
    case TOK_IMAGEDESTROY:
        image_destroy(in, node);
        break;
    case TOK_IMAGEINFO:
        image_info(in, node); /* the LONG it gives is let go */
        break;
    case TOK_HELP:
        in->io->write(in->io, help_text, sizeof help_text - 1);
        break;
    case TOK_STOP:
    case TOK_SYSTEM:
        stop_program(in, node);
    case TOK_CLR:
        stop_for(in, node, REQUEST_CLR);
    case TOK_NEW:
        stop_for(in, node, REQUEST_NEW);
    case TOK_LOAD:
        stop_for(in, node, REQUEST_LOAD);
    case TOK_RUN:
        stop_for(in, node, REQUEST_RUN);
    case TOK_SCREEN:
    case TOK_SCREENRES:
    case TOK_PALETTE:
    case TOK_SCREENINFO:
        exec_graphics_command(in, node);
        break;
    case TOK_SCREENLOCK:
    case TOK_SCREENUNLOCK:
        break; /* the screen shows the bitmap as it is: nothing to hold back */
    case TOK_KILL:
    case TOK_NAME:
    case TOK_MKDIR:
    case TOK_RMDIR:
    case TOK_FILECOPY:
        exec_manage_command(in, node);
        break;
    default: /* SixtyFour.Dir, CHDIR, SixtyFour.Device */
        exec_drive_command(in, node);
        break;
    }
}
