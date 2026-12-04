/*
 * Records (value.h): the cells of their fields, and of whatever else a
 * value can be put into.
 *
 * A record variable, element or field starts as a cell of zeros: an empty
 * record. Using one of its fields, to read it or to put a value into it,
 * makes the record, every field 0, "" or an empty record in turn, and
 * every array field an array of the bounds its TYPE gives.
 */
#include "basic/interpreter/runtime.h"

/**
 * The record a cell holds, made first if the cell holds an empty one.
 *
 * @param in    the interpreter
 * @param cell  the cell: a record variable's, element's or field's
 * @param type  the record's TYPE
 * @param line  the program line, for errors
 * @return      the record
 */
static basic_record_t *open_record(interp_t *in, cell_t *cell, const symbol_t *type,
                                   uint32_t line) {
    if (cell->tag == CELL_RECORD) {
        return cell->record;
    }
    basic_record_t *r = record_new(in->heap, type->frame, line);
    cell->tag         = CELL_RECORD;
    cell->record      = r;

    /* Array fields get their elements now; their bounds name only CONSTs
     * (resolve_symbols), so they are the same wherever this happens. */
    for (const symbol_t *f = type->fields; f; f = f->next) {
        if (f->kind != SYM_ARRAY) {
            continue;
        }
        basic_array_t shape;
        array_shape(in, f->node->a, &shape, line);
        r->cells[f->slot].array =
            array_new(in->heap, shape.dimensions, shape.lower, shape.upper, line);
        r->cells[f->slot].tag = CELL_ARRAY;
    }
    return r;
}

/**
 * The cell of a record's field, or of an element of an array field.
 *
 * @param in    the interpreter
 * @param node  the MEMBER
 * @return      the cell
 */
static cell_t *member_cell(interp_t *in, const ast_node_t *node) {
    /* The field's indexes first, as for an array element (element_cell). */
    int64_t  index[ARRAY_DIMENSIONS_MAX];
    uint32_t count = eval_indexes(in, node->a, index, node->line);

    /* The record, made if it is empty, and the field in it. */
    const ast_node_t *base = node->b;
    basic_record_t   *r = open_record(in, target_cell(in, base), base->symbol->record, node->line);
    cell_t           *cell = &r->cells[node->symbol->slot];
    if (node->symbol->kind == SYM_ARRAY) {
        return index_array(in, cell->array, index, count, node->line);
    }
    return cell;
}

/**
 * The cell a target names: a variable, an array element, or a record's
 * field.
 *
 * @param in    the interpreter
 * @param node  the NAME or MEMBER
 * @return      its cell
 */
cell_t *target_cell(interp_t *in, const ast_node_t *node) {
    if (node->kind == AST_MEMBER) {
        return member_cell(in, node);
    }
    return node->symbol->kind == SYM_ARRAY ? element_cell(in, node)
                                           : variable_cell(in, node->symbol);
}
