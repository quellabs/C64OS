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
 * element, the last first. What a record holds in the heap is given back
 * apart from this, with the memory it lives in (memory_release).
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
void list_add(interp_t *in, cell_list_t *list, cell_t *cell, uint32_t line) {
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
 * Adds a place to a list, growing it if it is full.
 *
 * @param in    the interpreter
 * @param list  the list
 * @param p     the place
 * @param line  the program line, for OUT OF MEMORY
 */
static void place_add(interp_t *in, place_list_t *list, place_t p, uint32_t line) {
    if (list->count == list->room) {
        uint32_t bigger = list->room ? list->room * 2 : 32;
        place_t *grown  = heap_alloc(in->heap, bigger * sizeof(place_t), line);
        for (uint32_t i = 0; i < list->count; i++) {
            grown[i] = list->places[i];
        }
        heap_free(in->heap, list->places);
        list->places = grown;
        list->room   = bigger;
    }
    list->places[list->count++] = p;
}

/**
 * Gives back the lists' memory once a run is over; nothing is left on
 * them to destroy.
 *
 * @param in  the interpreter
 */
void lists_free(interp_t *in) {
    heap_free(in->heap, in->objects.places);
    heap_free(in->heap, in->temporaries.cells);
    heap_free(in->heap, in->statics.places);
    in->objects     = (place_list_t){ 0 };
    in->temporaries = (cell_list_t){ 0 };
    in->statics     = (place_list_t){ 0 };
}

/**
 * Whether the records a place holds have a destructor to run.
 *
 * @param sym  the place's variable, array, field or TYPE
 * @return     true if they do
 */
static bool destructs(const symbol_t *sym) {
    const symbol_t *type = place_record(sym);
    return type && (type->flags & SYM_DESTRUCTS);
}

/**
 * Destroys a record: its TYPE's destructor runs, then its fields are
 * destroyed, the last declared first; then its base's part the same way,
 * the record naming the base's TYPE by then (VIRTUAL procedures are its).
 *
 * @param in     the interpreter
 * @param bytes  the record
 * @param type   the TYPE of the place it is in
 * @param line   the program line, for errors
 */
static void destroy_record(interp_t *in, uint8_t *bytes, const symbol_t *type, uint32_t line) {
    for (const symbol_t *t = record_type(bytes, type); t; t = t->base) {
        record_name_type(bytes, t);
        if (t->destructor) {
            cell_t result = call_procedure(in, t->destructor, bytes, NULL, line);
            cell_clear(in->heap, &result);
        }

        /* A TYPE's fields are listed the last declared first (symbols_add). */
        for (const symbol_t *f = t->fields; f; f = f->next) {
            place_t field = place_at(bytes + f->offset, f);
            field.array   = f->kind == SYM_ARRAY;
            destroy_place(in, field, line);
        }
    }
}

/**
 * Destroys what a place holds: a record with a destructor to run, or the
 * records of an array, the last element first. Anything else is left.
 *
 * @param in    the interpreter
 * @param p     the place
 * @param line  the program line, for errors
 */
void destroy_place(interp_t *in, place_t p, uint32_t line) {
    if (!destructs(p.sym)) {
        return;
    }
    if (!p.array) {
        destroy_record(in, p.at, place_record(p.sym), line);
        return;
    }
    _Alignas(8) uint8_t room[ARRAY_VIEW_ROOM];
    const fb_array_t   *a = array_view(in->heap, p, (fb_array_t *)room);
    for (uint64_t i = array_count(a); i-- > 0;) {
        uint8_t *element = a->ptr + i * (uint64_t)a->element_len;
        destroy_record(in, element, place_record(p.sym), line);
    }
}

/**
 * The TYPE a record is destroyed as, by DELETE or by name: its own, if a
 * VIRTUAL destructor says so (a pointer to a base may point to it); else
 * the TYPE it is used as, as fbc calls that TYPE's destructor.
 *
 * @param at    the record
 * @param type  the TYPE it is used as
 * @return      the TYPE
 */
static const symbol_t *destroyed_type(const uint8_t *at, const symbol_t *type) {
    for (const symbol_t *t = type; t; t = t->base) {
        if (t->destructor && (t->destructor->flags & SYM_VIRTUAL)) {
            return record_type(at, type);
        }
    }
    return type;
}

/**
 * Destroys a record where it stays, as DELETE and v.Destructor() do: its
 * destructors run (destroy_place), then its strings and arrays go,
 * leaving zeros.
 *
 * @param in    the interpreter
 * @param at    the record
 * @param type  the TYPE it is used as
 * @param line  the program line, for errors
 */
void destroy_object(interp_t *in, uint8_t *at, const symbol_t *type, uint32_t line) {
    const symbol_t *record = destroyed_type(at, type);
    record_name_type(at, record);
    destroy_place(in, place_at(at, record), line);
    memory_release(in->heap, at, record, false);
}

/**
 * Notes a variable's or parameter's place to destroy when its block or
 * procedure ends, if what it holds has a destructor. A place noted
 * already (DIM run again after a GOTO) is not noted twice.
 *
 * @param in    the interpreter
 * @param p     the place
 * @param line  the program line, for OUT OF MEMORY
 */
void objects_add(interp_t *in, place_t p, uint32_t line) {
    if (!destructs(p.sym)) {
        return;
    }
    for (uint32_t i = 0; i < in->objects.count; i++) {
        if (in->objects.places[i].at == p.at) {
            return;
        }
    }
    place_add(in, &in->objects, p, line);
}

/**
 * Destroys the places noted since a mark, the newest first.
 *
 * @param in    the interpreter
 * @param mark  how many there were at the mark
 */
void objects_destroy(interp_t *in, uint32_t mark) {
    while (in->objects.count > mark) {
        place_t p = in->objects.places[--in->objects.count];
        destroy_place(in, p, 0);
    }
}

/**
 * Notes a STATIC variable's place, made the first time its STATIC runs,
 * to destroy when the program ends, if what it holds has a destructor.
 *
 * @param in    the interpreter
 * @param p     the place
 * @param line  the program line, for OUT OF MEMORY
 */
void statics_add(interp_t *in, place_t p, uint32_t line) {
    if (destructs(p.sym)) {
        place_add(in, &in->statics, p, line);
    }
}

/**
 * Destroys the STATIC variables as the program ends, the last made first.
 *
 * @param in  the interpreter
 */
void statics_destroy(interp_t *in) {
    while (in->statics.count > 0) {
        place_t p = in->statics.places[--in->statics.count];
        destroy_place(in, p, 0);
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
 * Destroys a value in a box: a record with a destructor to run.
 *
 * @param in    the interpreter
 * @param box   the box
 * @param line  the program line, for errors
 */
static void destroy_value(interp_t *in, const cell_t *box, uint32_t line) {
    if (box->tag == CELL_RECORD) {
        destroy_place(in, place_at(box->record->bytes, box->record->type), line);
    }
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
        destroy_value(in, box, line);
        cell_clear(in->heap, box);
        heap_free(in->heap, box);
    }
}

/**
 * Whether a value is a record with a destructor to run.
 *
 * @param value  the value
 * @return       true if it is
 */
static bool has_destructor(const cell_t *value) {
    return value->tag == CELL_RECORD && destructs(value->record->type);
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
