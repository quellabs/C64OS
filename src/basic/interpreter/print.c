/*
 * PRINT and INPUT (docs/basic.md, "The screen", "The keyboard" and "Drives
 * and files"): on the screen, and INPUT # and LINE INPUT # from a file.
 * Files only open FOR INPUT, so PRINT # finds no file it can write to.
 */
#include "basic/interpreter/number.h"
#include "basic/interpreter/runtime.h"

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
 * Prints one of PRINT's values: a string as it is, a number with a space
 * in front where the sign would go if it is not negative.
 *
 * @param in    the interpreter
 * @param item  the expression
 */
static void print_value(interp_t *in, const ast_node_t *item) {
    if (item->type == TYPE_STRING) {
        basic_string_t *s = eval_string(in, item);
        put(in, string_text(s), string_length(s));
        string_release(in->heap, s);
        return;
    }

    double   x = eval_number(in, item);
    char     text[NUMBER_TEXT_MAX + 1];
    uint32_t length = number_format(x, text + 1);
    text[0]         = ' ';
    put(in, text[1] == '-' ? text + 1 : text, text[1] == '-' ? length : length + 1);
}

/**
 * Moves on to the next print zone, for PRINT's comma.
 *
 * @param in  the interpreter
 */
static void next_zone(interp_t *in) {
    int col, row;
    in->io->cursor_get(in->io, &col, &row);
    for (int spaces = ZONE - col % ZONE; spaces > 0; spaces--) {
        put(in, " ", 1);
    }
}

/**
 * Runs PRINT: its values in order, ; joining them and , moving to the next
 * zone; the line ends unless the last thing is a ; or ,.
 *
 * @param in    the interpreter
 * @param node  the PRINT
 */
void exec_print(interp_t *in, const ast_node_t *node) {
    /* No file is open for writing yet. */
    if (node->c) {
        file_for(in, node->c);
        interp_raise(in, BASIC_ERR_BAD_FILE_NUMBER, node->line);
    }

    const ast_node_t *last = NULL;
    for (const ast_node_t *item = node->a; item; item = item->next) {
        if (item->kind != AST_SEPARATOR) {
            print_value(in, item);
        } else if (item->op == TOK_COMMA) {
            next_zone(in);
        }
        last = item;
    }
    if (!last || last->kind != AST_SEPARATOR) {
        put(in, "\n", 1);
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
 * Prints INPUT's prompt: its text, then "? " after a ; or without a text.
 * LINE INPUT adds no "? ".
 *
 * @param in    the interpreter
 * @param node  the INPUT
 */
static void prompt(interp_t *in, const ast_node_t *node) {
    if (node->a) {
        basic_string_t *s = eval_string(in, node->a);
        put(in, string_text(s), string_length(s));
        string_release(in->heap, s);
    }
    bool line_input = node->flags & AST_LINE_INPUT;
    if (!line_input && (!node->a || node->op == TOK_SEMICOLON)) {
        put(in, "? ", 2);
    }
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
        assign(in, node->b, cell_string(file_read_line(in, f, node->line)));
        return;
    }

    /* A number's text is let go once it is read. */
    for (const ast_node_t *target = node->b; target; target = target->next) {
        basic_string_t *text = file_read_field(in, f, node->line);
        if (target->type == TYPE_STRING) {
            assign(in, target, cell_string(text));
            continue;
        }
        double x = number_parse(string_text(text), string_length(text), in->errors, node->line);
        string_release(in->heap, text);
        assign(in, target, cell_number(x));
    }
}

/**
 * Runs INPUT or LINE INPUT: the prompt, then a line typed with the screen
 * editor, its values put into the variables. LINE INPUT takes the whole
 * line; INPUT values separated by commas, numbers read as VAL reads them,
 * and 0 or "" for values not typed.
 *
 * @param in    the interpreter
 * @param node  the INPUT
 */
void exec_input(interp_t *in, const ast_node_t *node) {
    if (node->c) {
        input_file(in, node);
        return;
    }
    prompt(in, node);
    char     line[INPUT_MAX];
    int      got    = in->io->read_line(in->io, line, INPUT_MAX);
    uint32_t length = got > 0 ? (uint32_t)got : 0;

    if (node->flags & AST_LINE_INPUT) {
        assign(in, node->b, cell_string(string_new(in->heap, line, length, node->line)));
        return;
    }

    uint32_t pos = 0;
    for (const ast_node_t *target = node->b; target; target = target->next) {
        field_t f = take_field(line, length, &pos);
        cell_t  value;
        if (target->type == TYPE_STRING) {
            value = cell_string(string_new(in->heap, f.text, f.length, node->line));
        } else {
            value = cell_number(number_parse(f.text, f.length, in->errors, node->line));
        }
        assign(in, target, value);
    }
}
