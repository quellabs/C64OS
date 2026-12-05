/*
 * DATA, READ and RESTORE (docs/basic.md, "Data in the program"). READ
 * takes the values of the program's DATA statements one after the other,
 * in the order they are written, wherever they are; RESTORE goes back to
 * the first, or to the first after a label.
 */
#include "basic/interpreter/number.h"
#include "basic/interpreter/runtime.h"
#include "basic/numeric.h"
#include "basic/visitors/visitors.h"

/* The pass that finds the DATA statements: counting them, then, with a
 * list to fill, listing them. */
typedef struct {
    ast_visitor_t      base;
    const ast_node_t **list;
    uint32_t           count;
} data_finder_t;

/**
 * Notes a DATA statement.
 *
 * @param v     the pass
 * @param node  the node
 * @return      true: go on into its parts
 */
static bool enter(ast_visitor_t *v, ast_node_t *node) {
    data_finder_t *f = (data_finder_t *)v;
    if (node->kind == AST_DATA) {
        if (f->list) {
            f->list[f->count] = node;
        }
        f->count++;
    }
    return true;
}

/**
 * Sets READ at the start of a DATA statement.
 *
 * @param in     the interpreter
 * @param index  which one; the count for past the last
 */
static void data_seek(interp_t *in, uint32_t index) {
    in->data_index = index;
    in->data_item  = index < in->data_count ? in->data[index]->a : NULL;
}

/**
 * Walks a program for its DATA statements.
 *
 * @param program  the program
 * @param list     receives them, in order; NULL to count them only
 * @return         how many there are
 */
static uint32_t find_data(ast_node_t *program, const ast_node_t **list) {
    data_finder_t f = {
        { enter, NULL, NULL, NULL },
        list, 0
    };
    ast_walk(&f.base, program);
    return f.count;
}

/**
 * Lists a program's DATA statements, in order, and sets READ at the
 * first.
 *
 * @param in       the interpreter
 * @param program  the program
 */
void data_init(interp_t *in, ast_node_t *program) {
    in->data       = NULL;
    in->data_count = find_data(program, NULL);
    if (in->data_count > 0) {
        in->data = heap_alloc(in->heap, in->data_count * sizeof(ast_node_t *), 0);
        find_data(program, in->data);
    }
    data_seek(in, 0);
}

/**
 * The next DATA value.
 *
 * @param in  the interpreter
 * @return    the value; NULL after the last
 */
static const ast_node_t *next_value(interp_t *in) {
    while (!in->data_item) {
        if (in->data_index >= in->data_count) {
            return NULL;
        }
        data_seek(in, in->data_index + 1);
    }
    const ast_node_t *value = in->data_item;
    in->data_item           = value->next;
    return value;
}

/**
 * The text of a DATA value, as fbc keeps every value (astConstFlushToStr):
 * a string as it is, a number as STR writes it, of its type. Its CONSTs
 * are worked out from their values, as fbc knows them before the program
 * runs.
 *
 * @param in     the interpreter
 * @param value  the value
 * @param line   the program line, for errors
 * @return       its text (NULL for ""), which the caller owns
 */
static basic_string_t *value_text(interp_t *in, const ast_node_t *value, uint32_t line) {
    bool constants = in->constants;
    in->constants  = true;
    cell_t v       = eval(in, value);
    in->constants  = constants;
    if (v.tag == CELL_STRING) {
        return v.string;
    }
    return number_text(in, v, line);
}

/**
 * Reads a DATA value's text into a number of a type, as fbc's run-time
 * library does (fb_DataRead*): a BYTE, SHORT or LONG as VALINT, an
 * unsigned one as VALUINT, the 64-bit ones as VALLNG and VALULNG, SINGLE
 * and DOUBLE as VAL.
 *
 * @param type    the number's type
 * @param text    the text
 * @param length  its length
 * @return        the number
 */
static cell_t read_number(token_type_t type, const char *text, uint32_t length) {
    if (!numeric_whole(type)) {
        return cell_number(number_val(text, length));
    }
    if (numeric_bits(type) == 64) {
        return cell_whole(type, (int64_t)number_val_longint(text, length));
    }
    if (numeric_unsigned(type)) {
        return cell_whole(TOK_ULONG, number_val_ulong(text, length));
    }
    return cell_whole(TOK_LONG, number_val_long(text, length));
}

/**
 * Runs READ: the next DATA values into the variables, each read from its
 * text as its type reads it (read_number). Past the last value a number
 * gets 0 and a string "", as in fbc.
 *
 * @param in    the interpreter
 * @param node  the READ
 */
void exec_read(interp_t *in, const ast_node_t *node) {
    for (const ast_node_t *target = node->a; target; target = target->next) {
        if (target->type == TYPE_RECORD) {
            continue; /* fbc reads nothing into a record */
        }
        unfilled(in, target);
        const ast_node_t *value = next_value(in);
        basic_string_t   *text  = value ? value_text(in, value, node->line) : NULL;

        /* A string takes the text itself. */
        if (target->type == TYPE_STRING) {
            fill(in, target, cell_string(text));
            continue;
        }
        cell_t v = read_number(numeric_keyword(target), string_text(text), string_length(text));
        string_release(in->heap, text);
        fill(in, target, v);
    }
}

/**
 * Runs RESTORE: READ goes back to the first DATA statement, or to the
 * first one after the label.
 *
 * @param in    the interpreter
 * @param node  the RESTORE
 */
void exec_restore(interp_t *in, const ast_node_t *node) {
    uint32_t index = 0;
    if (node->symbol) {
        uint32_t line = node->symbol->node->line;
        while (index < in->data_count && in->data[index]->line < line) {
            index++;
        }
    }
    data_seek(in, index);
}
