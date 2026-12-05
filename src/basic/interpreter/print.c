/*
 * PRINT, WRITE and INPUT (docs/basic.md, "The screen", "The keyboard" and
 * "Drives and files"): on the screen, and with #n to and from a file.
 */
#include "basic/interpreter/number.h"
#include "basic/numeric.h"
#include "basic/interpreter/runtime.h"
#include "basic/visitors/visitors.h"

#define ZONE      14  /* PRINT's comma moves to the next multiple of this column */
#define INPUT_MAX 256 /* the longest line INPUT takes */

/* One value of a line typed for INPUT. */
typedef struct {
    const char *text;
    uint32_t    length;
} field_t;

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
 * Puts out text for PRINT or WRITE: on the screen, or into a file. As
 * FreeBASIC's device writes do, a write that works sets ERR to 0.
 *
 * @param in      the interpreter
 * @param f       the file, or NULL for the screen
 * @param text    the text
 * @param length  its length
 * @param line    the program line, for errors
 */
static void out(interp_t *in, basic_file_t *f, const char *text, uint32_t length, uint32_t line) {
    if (f) {
        file_write(in, f, text, length, line);
    } else {
        put(in, text, length);
    }
    in->err = 0;
}

/**
 * Puts out a string's text, and lets the string go.
 *
 * @param in    the interpreter
 * @param f     the file, or NULL for the screen
 * @param s     the string
 * @param line  the program line, for errors
 */
static void out_string(interp_t *in, basic_file_t *f, basic_string_t *s, uint32_t line) {
    out(in, f, string_text(s), string_length(s), line);
    string_release(in->heap, s);
}

/**
 * Prints one of PRINT's values: a string as it is, a number with a space
 * in front where the sign would go if it is not negative; an unsigned
 * number has no sign, so no space either, as in fbc, nor has a BOOLEAN
 * ("true", "false").
 *
 * @param in    the interpreter
 * @param f     the file, or NULL for the screen
 * @param item  the expression
 */
static void print_value(interp_t *in, basic_file_t *f, const ast_node_t *item) {
    if (item->type == TYPE_STRING) {
        out_string(in, f, eval_string(in, item), item->line);
        return;
    }

    cell_t   x = eval(in, item);
    char     text[NUMBER_TEXT_MAX + 1];
    uint32_t length = numeric_format(&x, text + 1);
    text[0]         = ' ';
    bool bare       = text[1] == '-' || numeric_unsigned(x.kind) || x.kind == TOK_BOOLEAN;
    out(in, f, bare ? text + 1 : text, bare ? length : length + 1, item->line);
}

/**
 * Moves on to the next print zone, for PRINT's comma.
 *
 * @param in    the interpreter
 * @param f     the file, or NULL for the screen
 * @param line  the program line, for errors
 */
static void next_zone(interp_t *in, basic_file_t *f, uint32_t line) {
    int col = 0, row;
    if (f) {
        col = (int)f->column;
    } else {
        in->io->cursor_get(in->io, &col, &row);
    }
    for (int spaces = ZONE - col % ZONE; spaces > 0; spaces--) {
        out(in, f, " ", 1, line);
    }
}

/**
 * Runs WRITE: its values separated by commas, strings between quotes and
 * numbers without a space in front, then a line end, so that INPUT can
 * read them back.
 *
 * @param in    the interpreter
 * @param f     the file, or NULL for the screen
 * @param node  the PRINT, with AST_WRITE
 */
static void write_values(interp_t *in, basic_file_t *f, const ast_node_t *node) {
    for (const ast_node_t *item = node->a; item; item = item->next) {
        if (item != node->a) {
            out(in, f, ",", 1, node->line);
        }
        if (item->type == TYPE_STRING) {
            basic_string_t *text = eval_string(in, item); /* first: it may print */
            out(in, f, "\"", 1, node->line);
            out_string(in, f, text, node->line);
            out(in, f, "\"", 1, node->line);
        } else {
            cell_t   x = eval(in, item);
            char     text[NUMBER_TEXT_MAX];
            uint32_t length = numeric_format(&x, text);
            out(in, f, text, length, node->line);
        }
    }
    out(in, f, "\n", 1, node->line);
}

/**
 * Runs PRINT: its values in order, ; joining them and , moving to the next
 * zone; the line ends unless the last thing is a ; or ,. With #n it writes
 * to a file open for writing. WRITE runs here too.
 *
 * @param in    the interpreter
 * @param node  the PRINT
 */
void exec_print(interp_t *in, const ast_node_t *node) {
    basic_file_t *f = node->c ? file_for(in, node->c) : NULL;
    if (node->flags & AST_WRITE) {
        write_values(in, f, node);
        return;
    }

    /* An item's temporaries are destroyed once it is shown; the last
     * one's after the line ends. */
    const ast_node_t *last = NULL;
    uint32_t          mark = in->temporaries.count;
    for (const ast_node_t *item = node->a; item; item = item->next) {
        if (item->kind != AST_SEPARATOR) {
            temporaries_destroy(in, mark, node->line);
            print_value(in, f, item);
        } else if (item->op == TOK_COMMA) {
            next_zone(in, f, node->line);
        }
        last = item;
    }
    if (!last || last->kind != AST_SEPARATOR) {
        out(in, f, "\n", 1, node->line);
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
