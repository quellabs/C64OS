/*
 * The command statements (docs/basic.md, the tables of statements): the
 * screen's colours and cursor, waiting, memory, random numbers, and the
 * prompt's own CLR, NEW and HELP. Arguments left out (COLOR , 2) are
 * OMITTED nodes and keep what was there.
 */
#include "basic/interpreter/runtime.h"

/* FreeBASIC's 16 text colours (the EGA's), for COLOR 0 to 15. */
static const uint32_t text_colors[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
};

static const char help_text[] =
    "STATEMENTS: PRINT INPUT LINE INPUT DIM VAR CONST REDIM IF SELECT FOR\n"
    "DO WHILE GOTO EXIT CONTINUE END SUB FUNCTION RETURN DATA READ RESTORE\n"
    "CLS COLOR LOCATE BORDER SLEEP RANDOMIZE POKE POKE32 CLR NEW HELP\n"
    "FUNCTIONS: ABS SGN INT FIX SQR SIN COS TAN ATN EXP LOG RND LEN LEFT\n"
    "RIGHT MID INSTR UCASE LCASE LTRIM RTRIM TRIM SPACE STRING STR VAL CHR\n"
    "ASC HEX OCT BIN LBOUND UBOUND CSRLIN POS RGB PEEK PEEK32 FRE INKEY\n"
    "TIME TIMER\n";

/**
 * A command's argument.
 *
 * @param node  the COMMAND
 * @param i     which one, from 0
 * @return      the argument, or NULL if it was left out or not given
 */
static const ast_node_t *arg(const ast_node_t *node, uint32_t i) {
    const ast_node_t *a = node->a;
    while (a && i--) {
        a = a->next;
    }
    return a && a->kind != AST_OMITTED ? a : NULL;
}

/**
 * An argument that must be there (the semantic analysis made sure).
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 * @param i     which one, from 0
 * @return      the argument; raises SYNTAX if it is missing
 */
static const ast_node_t *need(interp_t *in, const ast_node_t *node, uint32_t i) {
    const ast_node_t *a = arg(node, i);
    if (!a) {
        interp_raise(in, BASIC_ERR_SYNTAX, node->line);
    }
    return a;
}

/**
 * A colour as COLOR and BORDER take it: 0 to 15 FreeBASIC's text colours,
 * anything above an RGB colour.
 *
 * @param in    the interpreter
 * @param node  the colour's expression
 * @return      the colour, 0x00RRGGBB; raises ILLEGAL FUNCTION CALL if
 *              negative or above &HFFFFFF
 */
static uint32_t colour(interp_t *in, const ast_node_t *node) {
    int64_t n = eval_integer(in, node);
    if (n < 0 || n > 0xFFFFFF) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
    return n < 16 ? text_colors[n] : (uint32_t)n;
}

/**
 * COLOR fg, bg: the text colours; one left out stays as it is.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void color(interp_t *in, const ast_node_t *node) {
    if (arg(node, 0)) {
        in->fg = colour(in, arg(node, 0));
    }
    if (arg(node, 1)) {
        in->bg = colour(in, arg(node, 1));
    }
    in->io->colors(in->io, in->fg, in->bg);
}

/**
 * LOCATE row, col: moves the cursor, counting from 1; one left out stays
 * as it is. A third value (FreeBASIC's cursor on or off) is ignored.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void locate(interp_t *in, const ast_node_t *node) {
    int col, row;
    in->io->cursor_get(in->io, &col, &row);
    int64_t r = arg(node, 0) ? eval_integer(in, arg(node, 0)) - 1 : row;
    int64_t c = arg(node, 1) ? eval_integer(in, arg(node, 1)) - 1 : col;
    if (arg(node, 2)) {
        eval_number(in, arg(node, 2));
    }

    bool fits = r >= 0 && c >= 0 && r < 0x10000 && c < 0x10000;
    if (!fits || in->io->cursor_set(in->io, (int)c, (int)r) < 0) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
}

/**
 * POKE and POKE32: writes a byte, or 32 bits, to the memory BASIC may
 * reach.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void poke(interp_t *in, const ast_node_t *node) {
    int64_t  address = eval_integer(in, need(in, node, 0));
    int64_t  value   = eval_integer(in, need(in, node, 1));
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
 * Stops the line, and asks its caller to forget the variables (CLR) or
 * the program too (NEW): they cannot go while the line still runs.
 *
 * @param in       the interpreter
 * @param request  what to ask for
 */
__attribute__((noreturn)) static void stop_for(interp_t *in, interp_request_t request) {
    in->request = request;
    basic_longjmp(&in->end, 1);
}

/**
 * Runs a command statement.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
void exec_command(interp_t *in, const ast_node_t *node) {
    switch (node->op) {
    case TOK_CLS:
        in->io->clear(in->io);
        break;
    case TOK_COLOR:
        color(in, node);
        break;
    case TOK_LOCATE:
        locate(in, node);
        break;
    case TOK_BORDER:
        in->io->border(in->io, colour(in, need(in, node, 0)));
        break;
    case TOK_RANDOMIZE:
        random_seed(in,
                    arg(node, 0) ? eval_number(in, arg(node, 0)) : (double)in->io->ticks(in->io));
        break;
    case TOK_SLEEP:
        interp_sleep(in, arg(node, 0) ? eval_integer(in, arg(node, 0)) : -1, node->line);
        break;
    case TOK_POKE:
    case TOK_POKE32:
        poke(in, node);
        break;
    case TOK_HELP:
        in->io->write(in->io, help_text, sizeof help_text - 1);
        break;
    case TOK_CLR:
        stop_for(in, REQUEST_CLR);
    case TOK_NEW:
        stop_for(in, REQUEST_NEW);
    default: /* drives, files, programs and graphics: not yet */
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
}
