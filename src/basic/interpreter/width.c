/*
 * WIDTH (docs/basic.md, "The screen" and "Drives and files"), as
 * FreeBASIC's run-time library has it (hook_width.c, io_widthfile.c,
 * io_widthdev.c):
 *   WIDTH cols, rows     the screen's size; SIXTYFOUR OS's screen keeps
 *                        the size its hardware gives, as a console window
 *                        that cannot take the size asked for does
 *   WIDTH #n, width      a file's line width: PRINT #'s commas and TAB
 *                        count columns round within it
 *   WIDTH "dev", width   a device's width ("SCRN:" is the screen's;
 *                        LPRINT stands for "LPT1:")
 * As a function, without a width, it gives the width: the screen's columns
 * plus its rows times 65536; a file's or device's width. With one it sets
 * it and gives 0, or a file not open gives ILLEGAL FUNCTION CALL's number;
 * the statement stops the program for that.
 */
#include "basic/interpreter/runtime.h"

#define PRINTER_WIDTH 80 /* a printer's width until one is set (dev_lpt.c) */
#define ASKED         -1 /* the width when none is given: it is asked for */

/**
 * The screen's size, or a change to it: the screen keeps its size, but as
 * in fbc (fb_Width) VIEW PRINT is undone and the cursor goes to the top
 * left corner.
 *
 * @param in    the interpreter
 * @param cols  the columns wanted, below 1 for none
 * @param rows  the rows wanted, below 1 for none
 * @return      with neither, the columns plus the rows times 65536; else 0
 */
static int32_t screen_width(interp_t *in, int64_t cols, int64_t rows) {
    int c, r;
    in->io->screen_size(in->io, &c, &r);
    if (cols > 0 || rows > 0) {
        view_print_reset(in);
        in->io->cursor_set(in->io, 0, 0);
        in->err = 0;
        return 0;
    }
    return (int32_t)(c | r << 16);
}

/**
 * A file's width, or a change to it; #0 is the screen.
 *
 * @param in      the interpreter
 * @param number  the file number
 * @param width   the width wanted, or ASKED
 * @param failed  set if no file is open with that number; may be NULL
 * @return        the width when asked, else 0; ILLEGAL FUNCTION CALL's
 *                number if no file is open with that number
 */
static int32_t file_width(interp_t *in, int64_t number, int64_t width, bool *failed) {
    int cols, rows;
    if (number == 0) {
        in->io->screen_size(in->io, &cols, &rows);
        return width == ASKED ? cols : screen_width(in, width, ASKED);
    }

    basic_file_t *f = file_find(in, number);
    if (!f) {
        in->err = (int32_t)basic_error_number(BASIC_ERR_ILLEGAL_FUNCTION_CALL);
        if (failed) {
            *failed = true;
        }
        return in->err;
    }
    if (width == ASKED) {
        return f->width;
    }
    f->width = (int32_t)width;
    in->err  = 0;
    return 0;
}

/**
 * Whether a device's name starts with a word, letters in any case.
 *
 * @param name    the name, in capitals
 * @param length  its length
 * @param word    the word, in capitals
 * @return        true if it does
 */
static bool starts(const char *name, uint32_t length, const char *word) {
    uint32_t i = 0;
    for (; word[i]; i++) {
        if (i >= length || name[i] != word[i]) {
            return false;
        }
    }
    return true;
}

/**
 * The width a device has until one is set: a printer's (PRN: or
 * LPTn:...) is 80, a serial port's (SER:, COMn:, or any other name with
 * ":" of 4 characters or more) 0, as fbc's device tests have it
 * (dev_lpt_test.c, dev_com_test.c); for any other none (-1).
 *
 * @param name    the name, in capitals
 * @param length  its length
 * @return        the width
 */
static int32_t device_default(const char *name, uint32_t length) {
    bool colon = false;
    for (uint32_t i = 0; i < length; i++) {
        colon = colon || name[i] == ':';
    }
    if ((length == 4 && starts(name, length, "PRN:")) || (starts(name, length, "LPT") && colon)) {
        return PRINTER_WIDTH;
    }
    if (starts(name, length, "SER:")) {
        return 0;
    }
    if (length < 4 || !starts(name, length, "COM")) {
        return length >= 4 && colon ? 0 : ASKED;
    }
    uint32_t i = 3;
    while (i < length && name[i] >= '0' && name[i] <= '9') {
        i++;
    }
    return i < length && name[i] == ':' ? 0 : ASKED;
}

/**
 * The entry of a device in the table of widths set, made if asked for.
 *
 * @param in    the interpreter
 * @param name  the name, in capitals
 * @param make  whether to make it if it is not there
 * @param line  the program line, for errors
 * @return      the entry, or NULL; OUT OF MEMORY if the table is full
 */
static device_width_t *device_entry(interp_t *in, basic_string_t *name, bool make, uint32_t line) {
    for (uint32_t i = 0; i < in->device_count; i++) {
        if (string_compare(in->devices[i].name, name) == 0) {
            return &in->devices[i];
        }
    }
    if (!make) {
        return NULL;
    }
    if (in->device_count == DEVICES_MAX) {
        interp_raise(in, BASIC_ERR_OUT_OF_MEMORY, line);
    }
    device_width_t *d = &in->devices[in->device_count++];
    d->name           = string_retain(name);
    return d;
}

/**
 * A device's width, or a change to it, as fb_WidthDev keeps them: by its
 * name in capitals, "SCRN:" being the screen.
 *
 * @param in     the interpreter
 * @param name   the name; let go here
 * @param width  the width wanted, or ASKED
 * @param line   the program line, for errors
 * @return       the width when asked, else 0
 */
static int32_t device_width(interp_t *in, basic_string_t *name, int64_t width, uint32_t line) {
    basic_string_t *upper = string_new(in->heap, string_text(name), string_length(name), line);
    string_release(in->heap, name);
    uint32_t    length = string_length(upper); /* "" is NULL */
    const char *text   = string_text(upper);
    for (uint32_t i = 0; i < length; i++) {
        char c         = upper->text[i];
        upper->text[i] = c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
    }

    /* The width set for it, or set now; else its kind's. */
    device_width_t *d   = device_entry(in, upper, width != ASKED, line);
    int32_t         cur = width != ASKED ? (int32_t)width : d ? d->width : ASKED;
    if (d) {
        d->width = cur;
    }
    if (length == 5 && starts(text, 5, "SCRN:")) {
        cur = file_width(in, 0, width, NULL);
    } else if (cur == ASKED) {
        cur = device_default(text, length);
    }
    string_release(in->heap, upper);
    in->err = width != ASKED ? 0 : in->err;
    return width != ASKED ? 0 : cur;
}

/**
 * Works out WIDTH by its form, its operands from the last to the first,
 * as fbc passes a run-time procedure's arguments.
 *
 * @param in      the interpreter
 * @param node    the WIDTH
 * @param failed  set if no file is open with WIDTH #'s number
 * @return        what the function gives
 */
static int32_t width_of(interp_t *in, const ast_node_t *node, bool *failed) {
    int64_t width = node->b ? eval_integer(in, node->b) : ASKED;
    switch (node->op) {
    case TOK_HASH:
        return file_width(in, eval_integer(in, node->a), width, failed);
    case TOK_LPRINT:
        return device_width(in, string_new(in->heap, "LPT1:", 5, node->line), width, node->line);
    default:
        break;
    }
    if (node->a && node->a->type == TYPE_STRING) {
        return device_width(in, eval_string(in, node->a), width, node->line);
    }
    return screen_width(in, node->a ? eval_integer(in, node->a) : ASKED, width);
}

/**
 * WIDTH as a function.
 *
 * @param in    the interpreter
 * @param node  the WIDTH
 * @return      its value, a LONG
 */
cell_t eval_width(interp_t *in, const ast_node_t *node) {
    bool failed = false;
    return cell_whole(TOK_LONG, width_of(in, node, &failed));
}

/**
 * Runs the WIDTH statement: a file not open stops the program with
 * ILLEGAL FUNCTION CALL. (fbc takes the width a statement without one
 * gives as an error number too, and stops: not copied.)
 *
 * @param in    the interpreter
 * @param node  the WIDTH
 */
void exec_width(interp_t *in, const ast_node_t *node) {
    bool failed = false;
    width_of(in, node, &failed);
    if (failed) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
}

/**
 * Forgets the widths given devices, as a program starts.
 *
 * @param in  the interpreter
 */
void width_forget(interp_t *in) {
    for (uint32_t i = 0; i < in->device_count; i++) {
        string_release(in->heap, in->devices[i].name);
    }
    in->device_count = 0;
}
