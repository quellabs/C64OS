/*
 * The command statements (docs/basic.md, the tables of statements): the
 * screen's colours and cursor, waiting, memory, random numbers, and the
 * prompt's own LOAD, RUN, CLR, NEW and HELP; the drive and graphics
 * commands are handed on to drives.c and graphics.c. Arguments left out
 * (COLOR , 2) are OMITTED nodes and keep what was there.
 */
#include "basic/builtins.h"
#include "basic/interpreter/runtime.h"

static const char help_text[] =
    "STATEMENTS: PRINT INPUT LINE INPUT DIM VAR CONST REDIM ERASE SWAP TYPE DECLARE\n"
    "WITH SCOPE IF SELECT FOR DO WHILE GOTO ON EXIT CONTINUE END SUB FUNCTION\n"
    "CONSTRUCTOR DESTRUCTOR PROPERTY OPERATOR RETURN ON ERROR ERROR DATA READ\n"
    "RESTORE CLS COLOR LOCATE BORDER\n"
    "SLEEP RANDOMIZE POKE POKE32 SCREEN SCREENRES PALETTE SCREENINFO PSET LINE OPEN\n"
    "CLOSE WRITE DIR CD CHDIR DRIVE MKDIR RMDIR KILL NAME FILECOPY LOAD RUN CLR NEW\n"
    "SHOW HELP #INCLUDE\n"
    "FUNCTIONS: ABS SGN INT FIX FRAC SQR SIN COS TAN ASIN ACOS ATN EXP LOG RND\n"
    "LEN LEFT RIGHT MID INSTR UCASE LCASE LTRIM RTRIM TRIM SPACE STRING STR VAL\n"
    "VALINT VALLNG VALUINT VALULNG CBYTE CUBYTE CSHORT CUSHORT CINT CUINT CLNG\n"
    "CULNG CLNGINT CULNGINT CSNG CDBL CSIGN CUNSG CAST IIF\n"
    "CHR ASC HEX OCT BIN LBOUND UBOUND CSRLIN POS RGB POINT PEEK PEEK32 FRE\n"
    "INKEY TIME TIMER ERR ERL EOF LOF FREEFILE DIR CURDIR FILEEXISTS MKDIR\n"
    "RMDIR KILL NAME FILECOPY\n";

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
 * fb_Locate, a row or column off the screen moves nothing and is no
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

    /* Off the screen, the cursor stays where it is. */
    in->err = 0;
    if ((r == 0 || (r >= 1 && r <= rows)) && (c == 0 || (c >= 1 && c <= cols))) {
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
 * reach.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void poke(interp_t *in, const ast_node_t *node) {
    int64_t  address = eval_integer(in, required(in, node, 0));
    int64_t  value   = eval_integer(in, required(in, node, 1));
    uint32_t size    = node->op == TOK_POKE ? 1 : 4;
    bool     fits =
        size == 1 ? value >= 0 && value <= 255 : value >= -2147483648LL && value <= 4294967295LL;
    uint8_t *p = address < 0 ? NULL : in->io->memory(in->io, (uint64_t)address, size);
    if (!fits || !p) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }

    for (uint32_t i = 0; i < size; i++) {
        p[i] = (uint8_t)((uint64_t)value >> (8 * i));
    }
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
 * Runs CLS [mode]: clears the screen. In a graphics mode, as in
 * FreeBASIC, mode 0 clears it all, 2 the text (FreeBASIC's text
 * viewport: the whole screen), and any other only the view's pixels,
 * which CLS without a mode does too where VIEW set a view. Unless the
 * mode is 2 the last point moves to the view's middle.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void cls(interp_t *in, const ast_node_t *node) {
    const ast_node_t *mode = argument(node, 0);
    int64_t           n    = mode ? eval_integer(in, mode) : 0;
    bool              view = mode ? n != 0 && n != 2 : in->graphics.view_set;
    if (in->graphics.shown && view) {
        view_fill(in, in->bg);
        return;
    }
    in->io->clear(in->io);
    if (n != 2) {
        view_centre(in);
    }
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
    case TOK_BORDER:
        in->io->border(in->io, rgb_value(in, required(in, node, 0)));
        break;
    case TOK_RANDOMIZE:
        randomize(in, node);
        break;
    case TOK_SLEEP:
        interp_sleep(in, argument(node, 0) ? eval_integer(in, argument(node, 0)) : -1, node->line);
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
    default: /* DIR, CD, CHDIR, DRIVE */
        exec_drive_command(in, node);
        break;
    }
}
