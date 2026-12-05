/*
 * Records (value.h): the cells of their fields, and of whatever else a
 * value can be put into.
 *
 * A record is made whole, as FreeBASIC makes it: by DIM, for every element
 * of an array, and for a FUNCTION's result. Every field gets its starting
 * value: the one its TYPE gives, else 0, "" or a new record; an array
 * field gets its elements.
 *
 * A record of a TYPE that extends another is made a part at a time, as
 * FreeBASIC does: the base's part first (its constructor, which makes its
 * own base's part first), then the TYPE's own fields, then the body of
 * the TYPE's constructor. While a part is made the record is of that
 * part's TYPE, so a VIRTUAL procedure called runs the part's own.
 */
#include "basic/interpreter/runtime.h"

/**
 * Puts the starting values of one dimension of an array into it.
 *
 * @param in    the interpreter
 * @param a     the array
 * @param list  the values, a LIST (LISTs again for the next dimension)
 * @param sym   the array or array field, for the values' type
 * @param d     the dimension
 * @param at    where the elements of this list start, in elements of
 *              this dimension
 */
static void fill_dimension(interp_t *in, basic_array_t *a, const ast_node_t *list,
                           const symbol_t *sym, uint32_t d, uint64_t at) {
    uint64_t extent = (uint64_t)(a->upper[d] - a->lower[d] + 1);
    uint64_t i      = 0;
    for (const ast_node_t *value = list->a; value; value = value->next, i++) {
        uint64_t here = at * extent + i;
        if (d + 1 < a->dimensions) {
            fill_dimension(in, a, value, sym, d + 1, here);
        } else {
            store(in, sym, &a->cells[here], eval(in, value), value->line);
        }
    }
}

/**
 * Puts an array's starting values, {...}, into it, the first dimension
 * outermost, as index_array lays them out. Elements left out keep theirs.
 * The array is new, so no FUNCTION a value calls can reach it.
 *
 * @param in    the interpreter
 * @param a     the array
 * @param list  the values, a LIST
 * @param sym   the array or array field, for the values' type
 */
void fill_array(interp_t *in, basic_array_t *a, const ast_node_t *list, const symbol_t *sym) {
    fill_dimension(in, a, list, sym, 0, 0);
}

/**
 * Makes an array field's array: of the bounds its TYPE gives (a REDIM
 * field's first ones), or none yet for a field sized later (ANY).
 *
 * @param in     the interpreter
 * @param field  the field
 * @param line   the program line, for errors
 * @return       the cell for the field
 */
static cell_t field_array(interp_t *in, const symbol_t *field, uint32_t line) {
    cell_t value = { .tag = CELL_ARRAY, .array = NULL };
    bool   sized = !(field->flags & SYM_DYNAMIC) || field->node->a->b; /* REDIM a(1 TO 3) */
    if (sized) {
        basic_array_t shape;
        array_shape(in, field->node->a, &shape, line);
        value.array        = array_make(in, &shape, field->record, line);
        value.array->fixed = !(field->flags & SYM_DYNAMIC);
        if (field->node->b) {
            fill_array(in, value.array, field->node->b, field);
        }
    }
    return value;
}

/**
 * Gives a new record's fields their starting values, in the order they
 * are declared: the TYPE lists them the last first (symbols_add).
 *
 * @param in      the interpreter
 * @param record  the record
 * @param f       the last field still to make, and those before it
 * @param line    the program line, for errors
 */
static void make_fields(interp_t *in, basic_record_t *record, const symbol_t *f, uint32_t line) {
    if (!f) {
        return;
    }
    make_fields(in, record, f->next, line);
    cell_t *cell = &record->cells[f->slot];
    if (f->kind == SYM_ARRAY) {
        *cell = field_array(in, f, line);
    } else if (f->node->b) {
        store(in, f, cell, eval(in, f->node->b), line);
    } else if (f->record) {
        *cell = record_make(in, f->record, line);
    }
}

/**
 * The field of a TYPE that has a given place in its records: its own, or
 * one of its base's, whose fields come first.
 *
 * @param type  the TYPE
 * @param slot  the place
 * @return      the field
 */
static const symbol_t *record_field(const symbol_t *type, uint32_t slot) {
    while (type->base && slot < type->base->frame) {
        type = type->base;
    }
    const symbol_t *field = type->fields;
    while (field->slot != slot) {
        field = field->next;
    }
    return field;
}

/**
 * Puts a value given for a field into a record: an array field's values
 * into its elements.
 *
 * @param in      the interpreter
 * @param record  the record
 * @param field   the field
 * @param value   the value's expression, a LIST for an array field
 */
static void put_field(interp_t *in, basic_record_t *record, const symbol_t *field,
                      const ast_node_t *value) {
    cell_t *cell = &record->cells[field->slot];
    if (field->kind == SYM_ARRAY) {
        fill_array(in, cell->array, value, field);
    } else {
        store(in, field, cell, eval(in, value), value->line);
    }
}

/**
 * Makes room for a record of a TYPE, its fields and its bases' not made
 * yet.
 *
 * @param in    the interpreter
 * @param type  the TYPE
 * @param line  the program line, for errors
 * @return      the record, which the caller owns
 */
static cell_t record_alloc(interp_t *in, const symbol_t *type, uint32_t line) {
    cell_t value       = { .tag = CELL_RECORD, .record = record_new(in->heap, type->frame, line) };
    value.record->type = type;
    return value;
}

/**
 * Makes a record of a TYPE, every field at its starting value, its bases'
 * first, but no constructor run: RETURN puts the record. The record is
 * new, so no FUNCTION that a starting value calls can reach it.
 *
 * @param in    the interpreter
 * @param type  the TYPE
 * @param line  the program line, for errors
 * @return      the record, which the caller owns
 */
cell_t record_fields(interp_t *in, const symbol_t *type, uint32_t line) {
    cell_t value = record_alloc(in, type, line);
    for (const symbol_t *t = type; t; t = t->base) {
        make_fields(in, value.record, t->fields, line);
    }
    return value;
}

/**
 * Makes the part of a record that a TYPE's own fields are, once its
 * base's part is made: the record is of that TYPE from then on, so its
 * VIRTUAL procedures are the TYPE's (a base's constructor calls its own).
 *
 * @param in    the interpreter
 * @param self  the cell that holds the record
 * @param type  the TYPE
 * @param line  the program line, for errors
 */
static void make_own(interp_t *in, cell_t *self, const symbol_t *type, uint32_t line) {
    self->record->type = type;
    make_fields(in, self->record, type->fields, line);
}

/**
 * Makes the part of a record that a TYPE and its bases are, as that
 * TYPE's constructor without arguments does; without one, the base's part
 * first, then the TYPE's own fields.
 *
 * @param in    the interpreter
 * @param self  the cell that holds the record, room made for it
 * @param type  the TYPE
 * @param line  the program line, for errors
 */
static void record_build(interp_t *in, cell_t *self, const symbol_t *type, uint32_t line) {
    const symbol_t *ctor = symbols_default_constructor(type);
    if (ctor) {
        cell_t result = call_procedure(in, ctor, self, NULL, line);
        cell_clear(in->heap, &result);
        return;
    }
    if (type->base) {
        record_build(in, self, type->base, line);
    }
    make_own(in, self, type, line);
}

/**
 * Makes the base's part of a record by a constructor's BASE(arguments):
 * the base's constructor they fit, or for a base without constructors
 * its part made, then the values put into its fields in order.
 *
 * @param in    the interpreter
 * @param self  the cell that holds the record
 * @param base  the base TYPE
 * @param node  the BASE_INIT
 */
static void base_init(interp_t *in, cell_t *self, const symbol_t *base, const ast_node_t *node) {
    if (node->symbol) {
        cell_t result = call_procedure(in, node->symbol, self, node->a, node->line);
        cell_clear(in->heap, &result);
        return;
    }
    record_build(in, self, base, node->line);
    uint32_t slot = 0;
    for (const ast_node_t *arg = node->a; arg; arg = arg->next, slot++) {
        put_field(in, self->record, record_field(base, slot), arg);
    }
}

/**
 * Starts a constructor's run, its arguments passed: the base's part of
 * the record first, by BASE(arguments) if the body starts with it (after
 * labels and DIMs, check_types made sure) or as the base's constructor
 * without arguments makes it; then the TYPE's own fields.
 *
 * @param in    the interpreter
 * @param self  the cell that holds the record, THIS
 * @param ctor  the constructor
 * @param line  the program line, for errors
 */
void record_prologue(interp_t *in, cell_t *self, const symbol_t *ctor, uint32_t line) {
    const symbol_t   *type  = ctor->owner;
    const ast_node_t *first = ctor->node->body;
    while (first
           && (first->kind == AST_LABEL || first->kind == AST_DATA || first->kind == AST_DIM)) {
        first = first->next;
    }
    if (first && first->kind == AST_BASE_INIT) {
        base_init(in, self, type->base, first);
    } else if (type->base) {
        record_build(in, self, type->base, line);
    }
    make_own(in, self, type, line);
}

/**
 * Makes a record of a TYPE: its base's part, then its fields at their
 * starting values, by the TYPE's constructor without arguments if it has
 * one.
 *
 * @param in    the interpreter
 * @param type  the TYPE
 * @param line  the program line, for errors
 * @return      the record, which the caller owns
 */
cell_t record_make(interp_t *in, const symbol_t *type, uint32_t line) {
    cell_t value = record_alloc(in, type, line);
    record_build(in, &value, type, line);
    return value;
}

/**
 * Makes a record by one of its TYPE's constructors, with THIS the record:
 * it makes the base's part and the fields first (record_prologue).
 *
 * @param in    the interpreter
 * @param node  the CONSTRUCT
 * @return      the record, which the caller owns
 */
cell_t eval_construct(interp_t *in, const ast_node_t *node) {
    const symbol_t *ctor   = node->symbol;
    cell_t          value  = record_alloc(in, ctor->record, node->line);
    cell_t          result = call_procedure(in, ctor, &value, node->a, node->line);
    cell_clear(in->heap, &result);
    return value;
}

/**
 * Makes the records of an array of them, from an element on.
 *
 * @param in      the interpreter
 * @param a       the array
 * @param from    the first element to make
 * @param record  the elements' TYPE; NULL for an array of no records
 * @param line    the program line, for errors
 */
void make_elements(interp_t *in, basic_array_t *a, uint64_t from, const symbol_t *record,
                   uint32_t line) {
    for (uint64_t i = from; record && i < a->count; i++) {
        a->cells[i] = record_make(in, record, line);
    }
}

/**
 * Makes an array, every element 0, "" or a new record.
 *
 * @param in      the interpreter
 * @param shape   its dimensions and bounds
 * @param record  the elements' TYPE; NULL for an array of no records
 * @param line    the program line, for errors
 * @return        the array
 */
basic_array_t *array_make(interp_t *in, const basic_array_t *shape, const symbol_t *record,
                          uint32_t line) {
    basic_array_t *a = array_new(in->heap, shape->dimensions, shape->lower, shape->upper, line);
    make_elements(in, a, 0, record, line);
    return a;
}

/**
 * The record a cell holds, made first if the cell holds none (a variable
 * a GOTO went past the DIM of).
 *
 * @param in    the interpreter
 * @param cell  the cell: a record variable's, element's or field's
 * @param type  the record's TYPE
 * @param line  the program line, for errors
 * @return      the record
 */
static basic_record_t *open_record(interp_t *in, cell_t *cell, const symbol_t *type,
                                   uint32_t line) {
    if (cell->tag != CELL_RECORD) {
        cell_move(in->heap, cell, record_make(in, type, line));
    }
    return cell->record;
}

/**
 * The cell of a record's field, of an element of an array field, or of
 * the whole array field when the MEMBER has no indexes. A
 * record that is no variable's, a FUNCTION's result or one made on the
 * spot, is a temporary, kept until the statement ends.
 *
 * @param in    the interpreter
 * @param node  the MEMBER
 * @return      the cell
 */
static cell_t *member_cell(interp_t *in, const ast_node_t *node) {
    /* The field's indexes first, as for an array element (element_cell). */
    int64_t  index[ARRAY_DIMENSIONS_MAX];
    uint32_t count = eval_indexes(in, node->a, index, node->line);

    /* The record it belongs to. */
    const ast_node_t *base = node->b;
    cell_t           *holder;
    if (base->kind == AST_MEMBER && !symbols_is_method(base->symbol)) {
        holder = member_cell(in, base);
    } else if (symbols_is_place(base)) {
        holder = target_cell(in, base);
    } else {
        holder = temporary(in, eval(in, base), node->line);
    }

    /* The record, made if it is empty, and the field in it. */
    basic_record_t *r    = open_record(in, holder, base->symbol->record, node->line);
    cell_t         *cell = &r->cells[node->symbol->slot];
    if (node->symbol->kind == SYM_ARRAY && node->a) {
        return index_array(in, cell->array, index, count, node->line);
    }
    return cell;
}

/**
 * Works out a field's value: of a variable's record, of a FUNCTION's
 * result, or of a record made on the spot; a number of the field's type
 * (a field never set is that type's 0, a BOOLEAN's false).
 *
 * @param in    the interpreter
 * @param node  the MEMBER
 * @return      a copy of the field, which the caller owns
 */
cell_t eval_member(interp_t *in, const ast_node_t *node) {
    if (symbols_is_method(node->symbol)) {
        return call_member(in, node, node->a);
    }
    cell_t value = typed(node->symbol, cell_clone(in->heap, member_cell(in, node), node->line));
    return fixed_view(in, node, value);
}

/**
 * Calls a member procedure for a record: r.show(1). THIS refers to the
 * record when it is a place, so the procedure can change it; any other
 * record (a FUNCTION's result, one made on the spot) is a temporary. A
 * STATIC one has no THIS: the record is not even worked out, as in
 * FreeBASIC (Type.name has none). A VIRTUAL one is the one the record's
 * TYPE has (virtual_target), unless called on BASE.
 *
 * @param in      the interpreter
 * @param member  the MEMBER that names the procedure
 * @param args    the arguments
 * @return        a FUNCTION's result (a SUB's is 0), which the caller owns
 */
cell_t call_member(interp_t *in, const ast_node_t *member, const ast_node_t *args) {
    if (member->symbol->flags & SYM_STATIC_MEMBER) {
        return call_procedure(in, member->symbol, NULL, args, member->line);
    }
    const ast_node_t *base = member->b;
    cell_t           *self;
    if (symbols_is_place(base)) {
        self = target_cell(in, base);
    } else {
        self = temporary(in, eval(in, base), member->line);
    }
    open_record(in, self, base->symbol->record, member->line);
    const symbol_t *proc = member->symbol;
    if (base->kind != AST_BASE) {
        proc = virtual_target(proc, self->record->type);
    }
    return call_procedure(in, proc, self, args, member->line);
}

/**
 * The member procedure a call of a VIRTUAL one runs for a record: the
 * one that overrides it in the record's TYPE, or else in the nearest of
 * its bases that has one, up to the TYPE the one called is of.
 *
 * @param proc  the member procedure called
 * @param type  the record's TYPE (as made so far, while it is made)
 * @return      the one to run
 */
const symbol_t *virtual_target(const symbol_t *proc, const symbol_t *type) {
    if (!(proc->flags & SYM_VIRTUAL)) {
        return proc;
    }
    for (const symbol_t *t = type; t && t != proc->owner; t = t->base) {
        for (const symbol_t *m = t->methods; m; m = m->next) {
            for (const symbol_t *o = m->overrides; o; o = o->overrides) {
                if (o == proc) {
                    return m;
                }
            }
        }
    }
    return proc;
}

/**
 * Puts the value given for a record's base part into it: a record of the
 * base's TYPE (or one extending it), whose fields of the base's are
 * moved in.
 *
 * @param in      the interpreter
 * @param record  the record
 * @param base    the base TYPE
 * @param value   the value's expression
 */
static void put_base_part(interp_t *in, basic_record_t *record, const symbol_t *base,
                          const ast_node_t *value) {
    cell_t part = eval(in, value);
    for (uint32_t i = 0; i < base->frame; i++) {
        cell_move(in->heap, &record->cells[i], part.record->cells[i]);
        part.record->cells[i] = cell_number(0);
    }
    cell_clear(in->heap, &part);
}

/**
 * Makes a record on the spot, TYPE<name>(values) or (values): every field
 * at its starting value, then the values given: the base's part first,
 * if the TYPE has one, then one per field in order (check_types gathered
 * them so). One value of the TYPE itself is copied instead.
 *
 * @param in    the interpreter
 * @param node  the RECORD
 * @return      the record, which the caller owns
 */
cell_t eval_record(interp_t *in, const ast_node_t *node) {
    if (node->flags & AST_COPY) {
        return eval(in, node->a);
    }

    /* The values go into a record no one else can reach yet. */
    const symbol_t   *type  = node->symbol;
    cell_t            value = record_make(in, type, node->line);
    const ast_node_t *arg   = node->a;
    uint32_t          slot  = 0;
    if (arg && type->base && type->base->frame > 0) {
        put_base_part(in, value.record, type->base, arg);
        arg  = arg->next;
        slot = type->base->frame;
    }
    for (; arg; arg = arg->next, slot++) {
        put_field(in, value.record, record_field(type, slot), arg);
    }
    return value;
}

/**
 * The cell that holds a whole array: a variable's, or a record's array
 * field (for LBOUND, UBOUND and array arguments).
 *
 * @param in    the interpreter
 * @param node  the NAME or MEMBER, without indexes
 * @return      the cell
 */
cell_t *array_cell(interp_t *in, const ast_node_t *node) {
    return node->kind == AST_MEMBER ? target_cell(in, node) : variable_cell(in, node->symbol);
}

/**
 * Runs a WITH block. When its record is a place, the block's variable
 * refers to it, so ".field = value" changes it; any other record (a
 * FUNCTION's result, one made on the spot) the variable holds for the
 * block. Entered at a label in it (interp_t.entering), the record is
 * worked out all the same, so the block has one.
 *
 * @param in    the interpreter
 * @param node  the WITH
 * @return      how the block ended
 */
flow_t exec_with(interp_t *in, const ast_node_t *node) {
    bool enter   = in->entering;
    in->entering = false;
    cell_t value;
    if (symbols_is_place(node->a)) {
        value = (cell_t){ .tag = CELL_REF, .ref = target_cell(in, node->a) };
    } else {
        value = eval(in, node->a);
    }
    cell_t *slot = slot_cell(in, node->symbol);
    cell_move(in->heap, slot, value);
    in->entering = enter;

    /* The record held is destroyed and given back; a reference is just
     * forgotten. */
    flow_t flow = exec_block(in, node->body);
    slot        = slot_cell(in, node->symbol);
    destroy_cell(in, slot, node->line);
    cell_clear(in->heap, slot);
    return flow;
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
