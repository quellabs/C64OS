/*
 * DATA, READ and RESTORE (docs/basic.md, "Data in the program"). READ
 * takes the values of the program's DATA statements one after the other,
 * in the order they are written, wherever they are; RESTORE goes back to
 * the first, or to the first after a label.
 */
#include "basic/interpreter/runtime.h"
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
 * @param in    the interpreter
 * @param line  the program line, for the error
 * @return      the value, a NUMBER or STRING; raises OUT OF DATA after the
 *              last
 */
static const ast_node_t *next_value(interp_t *in, uint32_t line) {
    while (!in->data_item) {
        if (in->data_index >= in->data_count) {
            interp_raise(in, BASIC_ERR_OUT_OF_DATA, line);
        }
        data_seek(in, in->data_index + 1);
    }
    const ast_node_t *value = in->data_item;
    in->data_item           = value->next;
    return value;
}

/**
 * Runs READ: the next DATA values into the variables. A number read into
 * a string becomes its text; a string read into a number is a TYPE
 * MISMATCH.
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
        const ast_node_t *value = next_value(in, node->line);
        if (target->type == TYPE_DOUBLE && value->kind != AST_NUMBER) {
            interp_raise(in, BASIC_ERR_TYPE_MISMATCH, node->line);
        }

        cell_t v = eval(in, value);
        if (target->type == TYPE_STRING && value->kind == AST_NUMBER) {
            v = cell_string(number_text(in, v.number, node->line));
        }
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
