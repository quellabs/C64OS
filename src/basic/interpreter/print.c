/*
 * PRINT, WRITE and INPUT (docs/basic.md, "The screen", "The keyboard" and
 * "Drives and files"): on the screen, and with #n to and from a file.
 * PRINT's commas, SPC and TAB move on as fbc's run-time library does
 * (rtlib io_printpad.c, io_spc.c), on the screen by the cursor, in a file
 * by its column; USING formats values (using.c).
 */
#include "basic/interpreter/number.h"
#include "basic/interpreter/using.h"
#include "basic/numeric.h"
#include "basic/interpreter/runtime.h"
#include "basic/visitors/visitors.h"

#define ZONE      14  /* PRINT's comma moves to the next multiple of this column, plus 1 */
#define INPUT_MAX 256 /* the longest line INPUT takes */
#define CHUNK     128 /* spaces and format text are put out this much at a time */

/* One value of a line typed for INPUT. */
typedef struct {
    const char *text;
    uint32_t    length;
} field_t;

/* Where PRINT and WRITE write: the screen, an open file, or nowhere: for
 * a number no file is open with, or a file open to read, every write
 * sets ERR instead, as in fbc (FB_RTERROR_ILLEGALFUNCTIONCALL, ..._FILEIO). */
typedef struct {
    basic_file_t *file;   /* NULL: the screen */
    int32_t       failed; /* not 0: the ERR every write sets */
    uint32_t      line;   /* the statement's line, for errors */
} target_t;

/* PRINT USING's format, from USING on: the format string is held until
 * the statement ends. */
typedef struct {
    bool            active; /* USING has come */
    basic_string_t *format; /* NULL also for "" */
    using_format_t  u;
    bool            ended; /* the last value has been formatted */
} using_state_t;

/**
 * Prints text at the cursor.
 *
 * @param in      the interpreter
 * @param text    the text
 * @param length  its length
 */
static void put(interp_t *in, const char *text, uint32_t length) {
    in->io->write(in->io, text, length);
}

/**
 * Works out where PRINT # or WRITE # writes: #0 is the screen, as in fbc.
 *
 * @param in    the interpreter
 * @param node  the PRINT; its file number is worked out once, here
 * @return      the target
 */
static target_t target_for(interp_t *in, const ast_node_t *node) {
    target_t t      = { NULL, 0, node->line };
    int64_t  number = node->c ? eval_integer(in, node->c) : 0;
    if (number != 0) {
        t.file = file_find(in, number);
        if (!t.file || !t.file->writable) {
            basic_error_code_t code = t.file ? BASIC_ERR_FILE_IO : BASIC_ERR_ILLEGAL_FUNCTION_CALL;
            t.failed                = (int32_t)basic_error_number(code);
        }
    }
    return t;
}

/**
 * Puts out text for PRINT or WRITE: on the screen, or into a file. As
 * FreeBASIC's device writes do, a write that works sets ERR to 0.
 *
 * @param in      the interpreter
 * @param t       where to
 * @param text    the text
 * @param length  its length
 */
static void out(interp_t *in, const target_t *t, const char *text, uint32_t length) {
    if (t->failed) {
        in->err = t->failed;
        return;
    }
    if (t->file) {
        file_write(in, t->file, text, length, t->line);
    } else {
        put(in, text, length);
    }
    in->err = 0;
}

/**
 * Puts out a string's text, and lets the string go.
 *
 * @param in  the interpreter
 * @param t   where to
 * @param s   the string
 */
static void out_string(interp_t *in, const target_t *t, basic_string_t *s) {
    out(in, t, string_text(s), string_length(s));
    string_release(in->heap, s);
}

/**
 * Puts out spaces.
 *
 * @param in     the interpreter
 * @param t      where to
 * @param count  how many
 */
static void spaces(interp_t *in, const target_t *t, int64_t count) {
    char blanks[CHUNK];
    for (uint32_t i = 0; i < CHUNK; i++) {
        blanks[i] = ' ';
    }
    for (; count > 0; count -= CHUNK) {
        out(in, t, blanks, count < CHUNK ? (uint32_t)count : CHUNK);
    }
}

/**
 * Prints one of PRINT's values: a string as it is, a number with a space
 * in front where the sign would go if it is not negative; an unsigned
 * number has no sign, so no space either, as in fbc, nor has a BOOLEAN
 * ("true", "false").
 *
 * @param in    the interpreter
 * @param t     where to
 * @param item  the expression
 */
static void print_value(interp_t *in, const target_t *t, const ast_node_t *item) {
    if (item->type == TYPE_STRING) {
        out_string(in, t, eval_string(in, item));
        return;
    }

    cell_t   x = eval(in, item);
    char     text[NUMBER_TEXT_MAX + 1];
    uint32_t length = numeric_format(&x, text + 1);
    text[0]         = ' ';
    bool bare       = text[1] == '-' || numeric_unsigned(x.kind) || x.kind == TOK_BOOLEAN;
    out(in, t, bare ? text + 1 : text, bare ? length : length + 1);
}

/**
 * The column the next character goes in, from 1, and the width lines
 * have: on the screen the cursor's column and the screen's; in a file its
 * column and its WIDTH (0: none); nowhere 1 and 0.
 *
 * @param in     the interpreter
 * @param t      where
 * @param width  receives the width
 * @return       the column
 */
static int64_t column(interp_t *in, const target_t *t, int *width) {
    int col = 0, row, rows;
    *width  = 0;
    if (t->failed) {
        return 1;
    }
    if (t->file) {
        *width = t->file->width;
        return (int64_t)t->file->column + 1;
    }
    in->io->cursor_get(in->io, &col, &row);
    in->io->screen_size(in->io, width, &rows);
    return col + 1;
}

/**
 * Moves on to the next print zone, for PRINT's comma: to the next column
 * 14n + 1 by spaces, or to the next line if that is past the line's
 * width or not past the cursor (fb_PrintPadEx).
 *
 * @param in  the interpreter
 * @param t   where
 */
static void next_zone(interp_t *in, const target_t *t) {
    int     width;
    int64_t from = column(in, t, &width);
    int64_t to   = (from + ZONE - 1) / ZONE * ZONE + 1;
    if (width != 0 && to > width) {
        to = 1;
    }
    if (to <= from) {
        out(in, t, "\n", 1);
    } else {
        spaces(in, t, to - from);
    }
}

/**
 * Moves the cursor to a column of its row, as fbc's LOCATE , col: 0 or a
 * column off the screen leaves it. ERR becomes 0 either way.
 *
 * @param in    the interpreter
 * @param want  the column, from 1
 */
static void locate_column(interp_t *in, int64_t want) {
    int col, row, cols, rows;
    in->io->cursor_get(in->io, &col, &row);
    in->io->screen_size(in->io, &cols, &rows);
    if (want >= 1 && want <= cols) {
        in->io->cursor_set(in->io, (int)want - 1, row);
    }
    in->err = 0;
}

/**
 * Runs SPC(n): on the screen the cursor moves n columns on, past the end
 * of a row onto the next (fb_PrintSPC); elsewhere n spaces are written.
 * 0 does nothing.
 *
 * @param in  the interpreter
 * @param t   where
 * @param n   how far
 */
static void print_spc(interp_t *in, const target_t *t, int64_t n) {
    if (n == 0) {
        return;
    }
    if (t->file || t->failed) {
        spaces(in, t, n);
        out(in, t, "", 0);
        return;
    }

    /* More new rows than twice the screen has leave it as blank as any
     * more would. */
    int     cols, rows;
    int64_t col = column(in, t, &cols), lines = 0;
    in->io->screen_size(in->io, &cols, &rows);
    for (col += n; col > cols; col -= cols) {
        if (lines++ < 2 * (int64_t)rows) {
            put(in, "\n", 1);
        }
    }
    locate_column(in, col);
}

/**
 * Runs TAB(n): moves on to column n, onto the next line if it is behind
 * (fb_PrintTab). On the screen the cursor moves there, n counting round
 * the screen's width; elsewhere spaces are written.
 *
 * @param in  the interpreter
 * @param t   where
 * @param n   the column, from 1
 */
static void print_tab(interp_t *in, const target_t *t, int64_t n) {
    int     width;
    int64_t col = column(in, t, &width);
    if (t->file || t->failed) {
        if (n >= 0 && n >= col) {
            spaces(in, t, n - col);
            out(in, t, "", 0);
            return;
        }
        out(in, t, "\n", 1);
        spaces(in, t, n - 1);
        return;
    }

    n = n > width ? n % width : n;
    if (col > n) {
        put(in, "\n", 1);
        in->err = 0;
    }
    locate_column(in, n);
}

/**
 * Puts out the text of a USING format up to its next field.
 *
 * @param in  the interpreter
 * @param t   where to
 * @param u   the format
 */
static void using_text(interp_t *in, const target_t *t, using_format_t *u) {
    char     text[CHUNK];
    uint32_t length;
    do {
        length = using_literal(u, text, CHUNK);
        if (length > 0) {
            out(in, t, text, length);
        }
    } while (length == CHUNK);
}

/**
 * Puts out text with its 0 characters shown as spaces, as a \  \ field
 * shows them.
 *
 * @param in      the interpreter
 * @param t       where to
 * @param text    the text
 * @param length  its length
 */
static void out_blanked(interp_t *in, const target_t *t, const char *text, uint32_t length) {
    char chunk[CHUNK];
    for (uint32_t done = 0; done < length; done += CHUNK) {
        uint32_t n = length - done < CHUNK ? length - done : CHUNK;
        for (uint32_t i = 0; i < n; i++) {
            chunk[i] = text[done + i] != 0 ? text[done + i] : ' ';
        }
        out(in, t, chunk, n);
    }
}

/**
 * Puts out a string by a USING field: ! its first character (a space for
 * ""), & all of it, \  \ as many characters as the field is wide, padded
 * with spaces; with no string field next, nothing.
 *
 * @param in  the interpreter
 * @param t   where to
 * @param u   the format
 * @param s   the string; let go here
 */
static void using_string_out(interp_t *in, const target_t *t, using_format_t *u,
                             basic_string_t *s) {
    uint32_t       width = 0, length = string_length(s);
    const char    *text  = string_text(s);
    using_string_t field = using_string(u, &width);
    if (field == USING_FIRST) {
        out(in, t, length > 0 ? text : " ", 1);
    } else if (field == USING_ALL) {
        out(in, t, text, length);
    } else if (field == USING_FIELD) {
        out_blanked(in, t, text, length < width ? length : width);
        spaces(in, t, length < width ? width - length : 0);
    }
    string_release(in->heap, s);
}

/**
 * A number as USING formats it: by its type, as fbc's rtlPrintUsing calls
 * the run-time library.
 *
 * @param x  the number
 * @return   it, for using_number
 */
static using_value_t using_value(cell_t x) {
    if (x.kind == TOK_BOOLEAN) {
        return using_boolean(x.whole != 0);
    }
    if (numeric_whole(x.kind)) {
        return using_whole(x.whole, numeric_unsigned(x.kind));
    }
    return using_double(x.number, x.kind == TOK_SINGLE);
}

/**
 * Formats one of PRINT's values after USING: the format from its start
 * again if it is used up, its text up to the next field, the value by
 * that field, and its text up to the field after. After the last value
 * of the statement the line ends.
 *
 * @param in    the interpreter
 * @param t     where to
 * @param us    the format
 * @param item  the value
 */
static void print_using(interp_t *in, const target_t *t, using_state_t *us,
                        const ast_node_t *item) {
    bool            text_value = item->type == TYPE_STRING;
    basic_string_t *s          = NULL; /* NULL is also "" */
    cell_t          x          = { 0 };
    if (text_value) {
        s = eval_string(in, item);
    } else {
        x = eval(in, item);
    }
    if (us->u.pos == us->u.length) {
        us->u.pos = 0;
    }
    using_text(in, t, &us->u);
    if (text_value) {
        using_string_out(in, t, &us->u, s);
    } else {
        char     text[USING_NUMBER_MAX];
        uint32_t length = using_number(&us->u, using_value(x), text);
        out(in, t, text, length);
    }
    using_text(in, t, &us->u);

    if (!item->next) {
        out(in, t, "\n", 1);
        us->ended = true;
    }
    in->err = 0;
}

/**
 * Starts USING: its format, read from the start.
 *
 * @param in    the interpreter
 * @param us    the format's state
 * @param item  the USING
 */
static void start_using(interp_t *in, using_state_t *us, const ast_node_t *item) {
    us->active = true;
    us->format = eval_string(in, item->a);
    us->u      = (using_format_t){ string_text(us->format), string_length(us->format), 0 };
    in->err    = 0;
}

/**
 * Ends USING: the format's text up to its next field, unless the last
 * value has been formatted; then the format is let go.
 *
 * @param in  the interpreter
 * @param t   where to
 * @param us  the format
 */
static void end_using(interp_t *in, const target_t *t, using_state_t *us) {
    if (!us->ended) {
        using_text(in, t, &us->u);
    }
    string_release(in->heap, us->format);
    in->err = 0;
}

/**
 * Runs WRITE: its values separated by commas, strings between quotes and
 * numbers without a space in front, then a line end, so that INPUT can
 * read them back. As fbc's fb_WriteVoid, a value left out before a comma
 * writes a tab; values that end with a comma, no line end.
 *
 * @param in    the interpreter
 * @param t     where to
 * @param node  the PRINT, with AST_WRITE
 */
static void write_values(interp_t *in, const target_t *t, const ast_node_t *node) {
    for (const ast_node_t *item = node->a; item; item = item->next) {
        if (item->kind == AST_SEPARATOR) {
            out(in, t, "\t", 1);
            continue;
        }
        if (item->type == TYPE_STRING) {
            basic_string_t *text = eval_string(in, item); /* first: it may print */
            out(in, t, "\"", 1);
            out_string(in, t, text);
            out(in, t, "\"", 1);
        } else {
            cell_t   x = eval(in, item);
            char     text[NUMBER_TEXT_MAX];
            uint32_t length = numeric_format(&x, text);
            out(in, t, text, length);
        }

        /* The comma goes with its value, as fbc writes them. */
        if (item->next || (node->flags & AST_STAY)) {
            out(in, t, ",", 1);
        }
    }
    if (!(node->flags & AST_STAY)) {
        out(in, t, "\n", 1);
    }
}

/**
 * Runs one of PRINT's separators: a comma moves to the next zone, SPC and
 * TAB move on, USING starts formatting.
 *
 * @param in    the interpreter
 * @param t     where to
 * @param us    USING's format
 * @param item  the SEPARATOR
 */
static void print_separator(interp_t *in, const target_t *t, using_state_t *us,
                            const ast_node_t *item) {
    switch (item->op) {
    case TOK_COMMA:
        next_zone(in, t);
        break;
    case TOK_SPC:
        print_spc(in, t, eval_integer(in, item->a));
        break;
    case TOK_TAB:
        print_tab(in, t, eval_integer(in, item->a));
        break;
    case TOK_USING:
        start_using(in, us, item);
        break;
    default:
        break;
    }
}

/**
 * Runs PRINT: its items in order; the line ends unless the last thing is
 * a separator, or USING formatted the values. With #n it writes to a file
 * open for writing. WRITE runs here too.
 *
 * @param in    the interpreter
 * @param node  the PRINT
 */
void exec_print(interp_t *in, const ast_node_t *node) {
    target_t t = target_for(in, node);
    if (node->flags & AST_WRITE) {
        write_values(in, &t, node);
        return;
    }

    /* An item's temporaries are destroyed once it is shown; the last
     * one's after the line ends. */
    using_state_t     us   = { 0 };
    const ast_node_t *last = NULL;
    uint32_t          mark = in->temporaries.count;
    for (const ast_node_t *item = node->a; item; item = item->next) {
        if (item->kind == AST_SEPARATOR) {
            print_separator(in, &t, &us, item);
        } else {
            temporaries_destroy(in, mark, node->line);
            if (us.active) {
                print_using(in, &t, &us, item);
            } else {
                print_value(in, &t, item);
            }
        }
        last = item;
    }
    if (us.active) {
        end_using(in, &t, &us);
    } else if (!last || last->kind != AST_SEPARATOR) {
        out(in, &t, "\n", 1);
    }
}

/**
 * Takes the next value from a line typed for INPUT: up to a comma, with
 * blanks around it dropped, or between quotes, commas included.
 *
 * @param line    the line
 * @param length  its length
 * @param pos     where the value starts; moved past it and its comma
 * @return        the value
 */
static field_t take_field(const char *line, uint32_t length, uint32_t *pos) {
    uint32_t i = *pos;
    while (i < length && line[i] == ' ') {
        i++;
    }

    /* Between quotes, or up to the comma without the blanks before it. */
    field_t f;
    if (i < length && line[i] == '"') {
        uint32_t start = ++i;
        while (i < length && line[i] != '"') {
            i++;
        }
        f = (field_t){ line + start, i - start };
    } else {
        uint32_t start = i;
        while (i < length && line[i] != ',') {
            i++;
        }
        uint32_t end = i;
        while (end > start && line[end - 1] == ' ') {
            end--;
        }
        f = (field_t){ line + start, end - start };
    }

    /* Past whatever is left up to the comma, and the comma. */
    while (i < length && line[i] != ',') {
        i++;
    }
    *pos = i < length ? i + 1 : i;
    return f;
}

/**
 * Prints INPUT's prompt: its text, then "? " after a ";", and for INPUT
 * also without a prompt (fbc's addquestion).
 *
 * @param in    the interpreter
 * @param node  the INPUT
 * @param text  the prompt's text, worked out before; let go here
 */
static void prompt(interp_t *in, const ast_node_t *node, basic_string_t *text) {
    if (text) {
        put(in, string_text(text), string_length(text));
        string_release(in->heap, text);
    }
    bool line_input = node->flags & AST_LINE_INPUT;
    if (node->op == TOK_SEMICOLON || (!line_input && !node->a)) {
        put(in, "? ", 2);
    }
}

/**
 * Reads one of INPUT's values into a number: a BOOLEAN as fbc reads one
 * (fb_InputBool: "true", "false" or a number), any other number as INPUT
 * reads it (numeric_parse).
 *
 * @param in      the interpreter
 * @param target  the variable it goes into
 * @param text    the value's text
 * @param length  its length
 * @param line    the program line, for errors
 * @return        the number
 */
static cell_t number_field(interp_t *in, const ast_node_t *target, const char *text,
                           uint32_t length, uint32_t line) {
    if (numeric_keyword(target) == TOK_BOOLEAN) {
        return text_number(TOK_BOOLEAN, text, length);
    }
    return numeric_parse(in, text, length, line);
}

/**
 * Runs INPUT # or LINE INPUT # : values, or a whole line, from a file.
 * INPUT # reads values separated by commas or line ends, numbers as VAL
 * reads them.
 *
 * @param in    the interpreter
 * @param node  the INPUT
 */
static void input_file(interp_t *in, const ast_node_t *node) {
    basic_file_t *f = file_for(in, node->c);
    if (node->flags & AST_LINE_INPUT) {
        unfilled(in, node->b);
        fill(in, node->b, cell_string(file_read_line(in, f, node->line)));
        return;
    }

    /* A number's text is let go once it is read. */
    for (const ast_node_t *target = node->b; target; target = target->next) {
        unfilled(in, target);
        basic_string_t *text = file_read_field(in, f, node->line);
        if (target->type == TYPE_STRING) {
            fill(in, target, cell_string(text));
            continue;
        }
        cell_t x = number_field(in, target, string_text(text), string_length(text), node->line);
        string_release(in->heap, text);
        fill(in, target, x);
    }
}

/**
 * Lets the user type a line with the screen editor, for INPUT. The cursor
 * then goes to the next row, or for INPUT; stays after the text. STOP
 * (CTRL+ESC) while typing is BREAK.
 *
 * @param in    the interpreter
 * @param node  the INPUT
 * @param line  receives the line, INPUT_MAX bytes
 * @return      its length; 0 for any other failure, as a line left empty
 */
static uint32_t type_line(interp_t *in, const ast_node_t *node, char *line) {
    int got = in->io->read_line(in->io, line, INPUT_MAX, (node->flags & AST_STAY) != 0);
    if (got == KERNAL_ERR_STOPPED) {
        /* STOP while typing stops the program, as it does anywhere else,
         * and drops keys waiting for INKEY, as take_key does. */
        in->key_count = 0;
        interp_raise(in, BASIC_ERR_BREAK, node->line);
    }
    return got > 0 ? (uint32_t)got : 0;
}

/**
 * Runs INPUT or LINE INPUT: the prompt, then a line typed with the screen
 * editor, its values put into what is filled. LINE INPUT takes the whole
 * line, its prompt and string worked out first (as fbc's arguments are);
 * INPUT values separated by commas, numbers read as VAL reads them, and 0
 * or "" for values not typed.
 *
 * @param in    the interpreter
 * @param node  the INPUT
 */
void exec_input(interp_t *in, const ast_node_t *node) {
    if (node->c) {
        input_file(in, node);
        return;
    }
    bool            whole_line = node->flags & AST_LINE_INPUT;
    basic_string_t *text       = node->a ? eval_string(in, node->a) : NULL;
    if (whole_line) {
        unfilled(in, node->b);
    }
    prompt(in, node, text);
    char     line[INPUT_MAX];
    uint32_t length = type_line(in, node, line);
    if (whole_line) {
        fill(in, node->b, cell_string(string_new(in->heap, line, length, node->line)));
        return;
    }

    uint32_t pos = 0;
    for (const ast_node_t *target = node->b; target; target = target->next) {
        unfilled(in, target);
        field_t f = take_field(line, length, &pos);
        cell_t  value;
        if (target->type == TYPE_STRING) {
            value = cell_string(string_new(in->heap, f.text, f.length, node->line));
        } else {
            value = number_field(in, target, f.text, f.length, node->line);
        }
        fill(in, target, value);
    }
}
