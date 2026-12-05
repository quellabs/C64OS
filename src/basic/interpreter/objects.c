/*
 * Objects (runtime.h): records of a TYPE with a destructor to run, its
 * own or a field's, and when they are destroyed, as FreeBASIC does it.
 *
 * A variable is destroyed when the block it was made in ends, however it
 * ends (EXIT, RETURN, GOTO out of it): exec_block keeps the list of them,
 * and destroys those made in it in reverse order. A procedure's BYVAL
 * record parameters are destroyed when it returns, after its variables.
 * The program's own variables are destroyed when it ends, then its STATIC
 * ones, but not by END or an error.
 *
 * A temporary, a record that is no variable's (a FUNCTION's result, one
 * made on the spot) used where it is not kept, lives in a box on a list
 * of its own until its statement ends, and the temporaries made since the
 * statement started are destroyed then, newest first. PRINT destroys an
 * item's temporaries once it is shown; a condition's go before its block
 * runs.
 *
 * Destroying a record runs its TYPE's destructor, then destroys its
 * fields in reverse order. An array of records is destroyed element by
 * element, the last first.
 */
#include "basic/interpreter/runtime.h"

/**
 * Adds a cell to a list, growing it if it is full.
 *
 * @param in    the interpreter
 * @param list  the list
 * @param cell  the cell
 * @param line  the program line, for OUT OF MEMORY
 */
static void list_add(interp_t *in, cell_list_t *list, cell_t *cell, uint32_t line) {
    if (list->count == list->room) {
        uint32_t bigger = list->room ? list->room * 2 : 32;
        cell_t **grown  = heap_alloc(in->heap, bigger * sizeof(cell_t *), line);
        for (uint32_t i = 0; i < list->count; i++) {
            grown[i] = list->cells[i];
        }
        heap_free(in->heap, list->cells);
        list->cells = grown;
        list->room  = bigger;
    }
    list->cells[list->count++] = cell;
}

/**
 * Gives back the lists' memory once a run is over; nothing is left on
 * them to destroy.
 *
 * @param in  the interpreter
 */
void lists_free(interp_t *in) {
    heap_free(in->heap, in->objects.cells);
    heap_free(in->heap, in->temporaries.cells);
    heap_free(in->heap, in->statics.cells);
    in->objects     = (cell_list_t){ 0 };
    in->temporaries = (cell_list_t){ 0 };
    in->statics     = (cell_list_t){ 0 };
}

/**
 * Whether a variable's records have a destructor to run.
 *
 * @param sym  the variable, array or parameter
 * @return     true if they do
 */
static bool destructs(const symbol_t *sym) {
    return sym->record && (sym->record->flags & SYM_DESTRUCTS);
}

/**
 * Whether a cell holds a record with a destructor to run, or an array of
 * such records.
 *
 * @param cell  the cell
 * @return      true if it does
 */
static bool has_destructor(const cell_t *cell) {
    if (cell->tag == CELL_RECORD) {
        return cell->record->type && (cell->record->type->flags & SYM_DESTRUCTS);
    }
    return cell->tag == CELL_ARRAY && cell->array && cell->array->count > 0
           && has_destructor(&cell->array->cells[0]);
}

/**
 * Destroys a record: its TYPE's destructor runs, then its fields are
 * destroyed, the last declared first; then its base's part the same way,
 * the record of the base's TYPE by then (VIRTUAL procedures are its).
 *
 * @param in    the interpreter
 * @param cell  the cell that holds the record
 * @param line  the program line, for errors
 */
static void destroy_record(interp_t *in, cell_t *cell, uint32_t line) {
    for (const symbol_t *type = cell->record->type; type; type = type->base) {
        cell->record->type = type;
        if (type->destructor) {
            cell_t result = call_procedure(in, type->destructor, cell, NULL, line);
            cell_clear(in->heap, &result);
        }

        /* A TYPE's fields are listed the last declared first (symbols_add). */
        for (const symbol_t *f = type->fields; f; f = f->next) {
            destroy_cell(in, &cell->record->cells[f->slot], line);
        }
    }
}

/**
 * Destroys what a cell holds: a record with a destructor to run, or the
 * records of an array, the last element first. Anything else is left.
 *
 * @param in    the interpreter
 * @param cell  the cell
 * @param line  the program line, for errors
 */
void destroy_cell(interp_t *in, cell_t *cell, uint32_t line) {
    if (!has_destructor(cell)) {
        return;
    }
    if (cell->tag == CELL_RECORD) {
        destroy_record(in, cell, line);
        return;
    }
    for (uint64_t i = cell->array->count; i-- > 0;) {
        destroy_cell(in, &cell->array->cells[i], line);
    }
}

/**
 * Notes a variable's or parameter's cell to destroy when its block or
 * procedure ends, if what it holds has a destructor. A cell noted already
 * (DIM run again after a GOTO) is not noted twice.
 *
 * @param in    the interpreter
 * @param cell  the cell
 * @param sym   the variable or array, for its TYPE
 * @param line  the program line, for OUT OF MEMORY
 */
void objects_add(interp_t *in, cell_t *cell, const symbol_t *sym, uint32_t line) {
    if (!destructs(sym)) {
        return;
    }
    for (uint32_t i = 0; i < in->objects.count; i++) {
        if (in->objects.cells[i] == cell) {
            return;
        }
    }
    list_add(in, &in->objects, cell, line);
}

/**
 * Destroys the cells noted since a mark, the newest first.
 *
 * @param in    the interpreter
 * @param mark  how many there were at the mark
 */
void objects_destroy(interp_t *in, uint32_t mark) {
    while (in->objects.count > mark) {
        cell_t *cell = in->objects.cells[--in->objects.count];
        destroy_cell(in, cell, 0);
    }
}

/**
 * Notes a STATIC variable's cell, made the first time its STATIC runs,
 * to destroy when the program ends, if what it holds has a destructor.
 *
 * @param in    the interpreter
 * @param cell  the cell
 * @param sym   the variable or array, for its TYPE
 * @param line  the program line, for OUT OF MEMORY
 */
void statics_add(interp_t *in, cell_t *cell, const symbol_t *sym, uint32_t line) {
    if (destructs(sym)) {
        list_add(in, &in->statics, cell, line);
    }
}

/**
 * Destroys the STATIC variables as the program ends, the last made first.
 *
 * @param in  the interpreter
 */
void statics_destroy(interp_t *in) {
    while (in->statics.count > 0) {
        cell_t *cell = in->statics.cells[--in->statics.count];
        destroy_cell(in, cell, 0);
    }
}

/**
 * Keeps a value until its statement ends, in a box of its own; a record
 * with a destructor is destroyed then (temporaries_destroy).
 *
 * @param in     the interpreter
 * @param value  the value, which the box now owns
 * @param line   the program line, for OUT OF MEMORY
 * @return       the box
 */
cell_t *temporary(interp_t *in, cell_t value, uint32_t line) {
    cell_t *box = heap_alloc(in->heap, sizeof(cell_t), line);
    *box        = value;
    list_add(in, &in->temporaries, box, line);
    return box;
}

/**
 * Destroys the temporaries kept since a mark, the newest first, and gives
 * back their boxes.
 *
 * @param in    the interpreter
 * @param mark  how many there were at the mark
 * @param line  the program line, for errors
 */
void temporaries_destroy(interp_t *in, uint32_t mark, uint32_t line) {
    while (in->temporaries.count > mark) {
        cell_t *box = in->temporaries.cells[--in->temporaries.count];
        destroy_cell(in, box, line);
        cell_clear(in->heap, box);
        heap_free(in->heap, box);
    }
}

/**
 * The value an assignment puts, given the value worked out: a record with
 * a destructor that is no variable's (a FUNCTION's result, one made on
 * the spot) is copied, and destroyed when the statement ends, as
 * FreeBASIC copies such a temporary field by field.
 *
 * @param in     the interpreter
 * @param from   the expression the value came from
 * @param value  the value
 * @return       the value to put
 */
cell_t settle(interp_t *in, const ast_node_t *from, cell_t value) {
    if (!has_destructor(&value) || symbols_is_place(from)) {
        return value;
    }
    const cell_t *box = temporary(in, value, from->line);
    return cell_clone(in->heap, box, from->line);
}

/**
 * The value a new variable, parameter or result starts with, given the
 * value worked out: a record made on the spot is the new one itself;
 * any other that is no variable's (a FUNCTION's result) is copied and
 * destroyed when the statement ends (settle).
 *
 * @param in     the interpreter
 * @param from   the expression the value came from
 * @param value  the value
 * @return       the value to start with
 */
cell_t settle_start(interp_t *in, const ast_node_t *from, cell_t value) {
    if (from->kind == AST_CONSTRUCT || from->kind == AST_RECORD) {
        return value;
    }
    return settle(in, from, value);
}
