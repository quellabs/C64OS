/*
 * Records (value.h): making them in memory, the places of their fields,
 * and of whatever else a value can be put into.
 *
 * A record is made whole, as FreeBASIC makes it: by DIM, for every element
 * of an array, and for a FUNCTION's result. Every field gets its starting
 * value: the one its TYPE gives, else 0, "" or a new record; an array
 * field gets its elements.
 *
 * A record of a TYPE that extends another is made a part at a time, as
 * FreeBASIC does: the base's part first (its constructor, which makes its
 * own base's part first), then the TYPE's own fields, then the body of
 * the TYPE's constructor. While a part is made a record of a TYPE with
 * RTTI names that part's TYPE, so a VIRTUAL procedure called runs the
 * part's own.
 */
#include "basic/interpreter/runtime.h"
#include "lib/lib.h"

/**
 * Puts the starting values of one dimension of an array into it.
 *
 * @param in    the interpreter
 * @param a     the array's descriptor
 * @param list  the values, a LIST (LISTs again for the next dimension)
 * @param sym   the array or array field, for the values' type
 * @param d     the dimension
 * @param at    where the elements of this list start, in elements of
 *              this dimension
 */
static void fill_dimension(interp_t *in, const fb_array_t *a, const ast_node_t *list,
                           const symbol_t *sym, uint32_t d, uint64_t at) {
    uint64_t extent = (uint64_t)a->dims[d].elements;
    uint64_t i      = 0;
    for (const ast_node_t *value = list->a; value; value = value->next, i++) {
        uint64_t here = at * extent + i;
        if (d + 1 < (uint32_t)a->dimensions) {
            fill_dimension(in, a, value, sym, d + 1, here);
        } else {
            uint8_t *element = a->ptr + here * (uint64_t)a->element_len;
            place_write(in, place_at(element, sym), eval(in, value), value->line);
        }
    }
}

/**
 * Puts an array's starting values, {...}, into it, the first dimension
 * outermost, as array_element lays them out. Elements left out keep
 * theirs. The array is new, so no FUNCTION a value calls can reach it.
 *
 * @param in     the interpreter
 * @param whole  the whole array's place
 * @param list   the values, a LIST
 */
void fill_array(interp_t *in, place_t whole, const ast_node_t *list) {
    _Alignas(8) uint8_t room[ARRAY_VIEW_ROOM];
    const fb_array_t   *a = array_view(in->heap, whole, (fb_array_t *)room);
    fill_dimension(in, a, list, whole.sym, 0, 0);
}

/**
 * Makes the records of an array of them, from an element on.
 *
 * @param in     the interpreter
 * @param whole  the whole array's place
 * @param from   the first element to make
 * @param line   the program line, for errors
 */
void make_elements(interp_t *in, place_t whole, uint64_t from, uint32_t line) {
    const symbol_t *record = place_record(whole.sym);
    if (!record) {
        return;
    }
    _Alignas(8) uint8_t room[ARRAY_VIEW_ROOM];
    const fb_array_t   *a     = array_view(in->heap, whole, (fb_array_t *)room);
    uint64_t            count = array_count(a);
    for (uint64_t i = from; i < count; i++) {
        record_build(in, a->ptr + i * (uint64_t)a->element_len, record, line);
    }
}

/**
 * Makes an array whose elements the program sizes: a new descriptor of a
 * shape, every element 0, "" or a new record. What the array held must be
 * given back already.
 *
 * @param in     the interpreter
 * @param whole  the whole array's place, its descriptor
 * @param shape  its dimensions and bounds
 * @param fixed  true if its bounds never change
 * @param line   the program line, for errors
 */
void array_make(interp_t *in, place_t whole, const array_shape_t *shape, bool fixed,
                uint32_t line) {
    array_allocate(in, (fb_array_t *)whole.at, whole.sym, shape, fixed, line);
    make_elements(in, whole, 0, line);
}

/**
 * Makes an array field's elements: in the record for one of fixed bounds,
 * else of the bounds its TYPE gives (a REDIM field's first ones), or none
 * yet for a field sized later (ANY); then its starting values.
 *
 * @param in     the interpreter
 * @param whole  the field's place, a whole array
 * @param line   the program line, for errors
 */
static void field_array(interp_t *in, place_t whole, uint32_t line) {
    const symbol_t *field = whole.sym;
    if (field->bounds) {
        make_elements(in, whole, 0, line);
    } else if (field->node->a->b) { /* REDIM a(1 TO 3) */
        array_shape_t shape;
        array_shape(in, field->node->a, &shape, line);
        array_make(in, whole, &shape, false, line);
    }
    if (field->node->b) {
        fill_array(in, whole, field->node->b);
    }
}

/**
 * Gives a new record's fields their starting values, in the order they
 * are declared: the TYPE lists them the last first (symbols_add).
 *
 * @param in     the interpreter
 * @param bytes  the record
 * @param f      the last field still to make, and those before it
 * @param line   the program line, for errors
 */
static void make_fields(interp_t *in, uint8_t *bytes, const symbol_t *f, uint32_t line) {
    if (!f) {
        return;
    }
    make_fields(in, bytes, f->next, line);
    place_t field = place_at(bytes + f->offset, f);
    if (f->kind == SYM_ARRAY) {
        field.array = true;
        field_array(in, field, line);
    } else if (f->node->b) {
        place_write(in, field, eval(in, f->node->b), line);
    } else if (f->record) {
        record_build(in, field.at, f->record, line);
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
 * @param in     the interpreter
 * @param bytes  the record
 * @param field  the field
 * @param value  the value's expression, a LIST for an array field
 */
static void put_field(interp_t *in, uint8_t *bytes, const symbol_t *field,
                      const ast_node_t *value) {
    place_t p = place_at(bytes + field->offset, field);
    if (field->kind == SYM_ARRAY) {
        p.array = true;
        fill_array(in, p, value);
    } else {
        place_write(in, p, eval(in, value), value->line);
    }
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
    cell_t value = record_value(in->heap, type, line);
    for (const symbol_t *t = type; t; t = t->base) {
        make_fields(in, value.record->bytes, t->fields, line);
    }
    return value;
}

/**
 * Makes the part of a record that a TYPE's own fields are, once its
 * base's part is made: the record names that TYPE from then on, if it has
 * RTTI, so its VIRTUAL procedures are the TYPE's (a base's constructor
 * calls its own).
 *
 * @param in    the interpreter
 * @param self  the record
 * @param type  the TYPE
 * @param line  the program line, for errors
 */
static void make_own(interp_t *in, uint8_t *self, const symbol_t *type, uint32_t line) {
    record_name_type(self, type);
    make_fields(in, self, type->fields, line);
}

/**
 * Makes the part of a record that a TYPE and its bases are, in memory of
 * zeros, as that TYPE's constructor without arguments does; without one,
 * the base's part first, then the TYPE's own fields.
 *
 * @param in    the interpreter
 * @param self  the record
 * @param type  the TYPE
 * @param line  the program line, for errors
 */
void record_build(interp_t *in, uint8_t *self, const symbol_t *type, uint32_t line) {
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
 * @param self  the record
 * @param base  the base TYPE
 * @param node  the BASE_INIT
 */
static void base_init(interp_t *in, uint8_t *self, const symbol_t *base, const ast_node_t *node) {
    if (node->symbol) {
        cell_t result = call_procedure(in, node->symbol, self, node->a, node->line);
        cell_clear(in->heap, &result);
        return;
    }
    record_build(in, self, base, node->line);
    uint32_t slot = 0;
    for (const ast_node_t *arg = node->a; arg; arg = arg->next, slot++) {
        put_field(in, self, record_field(base, slot), arg);
    }
}

/**
 * Makes a record where it is, in memory of zeros, by a constructor called
 * by name: the one the arguments fit, as a copy of the one record given,
 * or as FreeBASIC's constructor makes it.
 *
 * @param in    the interpreter
 * @param self  the record
 * @param node  the REMAKE
 */
static void remake(interp_t *in, uint8_t *self, const ast_node_t *node) {
    const symbol_t *type = node->target;
    if (node->symbol) {
        cell_t result = call_procedure(in, node->symbol, self, node->a, node->line);
        cell_clear(in->heap, &result);
    } else if (node->flags & AST_COPY) {
        cell_t value = settle_start(in, node->a, eval(in, node->a));
        place_write(in, place_at(self, type), value, node->line);
    } else {
        record_build(in, self, type, node->line);
    }
}

/**
 * Runs a record's constructor or destructor called by name (REMAKE): a
 * destructor destroys the record where it stays; a constructor makes it
 * anew from zeros, as fbc's does. Its strings and arrays are given back
 * first (only blocks they hold as BASIC makes them: memory_release),
 * where fbc's leaves them taken. A constructor's CONSTRUCTOR(arguments)
 * has made its record already (record_prologue).
 *
 * @param in    the interpreter
 * @param node  the REMAKE
 */
void exec_remake(interp_t *in, const ast_node_t *node) {
    if (!node->b) {
        return;
    }
    uint8_t *self = record_address(in, node->b);
    if (node->op == TOK_DESTRUCTOR) {
        destroy_object(in, self, node->target, node->line);
        return;
    }
    memory_release(in->heap, self, node->target, false);
    memset(self, 0, (size_t)node->target->size);
    remake(in, self, node);
}

/**
 * Starts a constructor's run, its arguments passed: if the body starts
 * with CONSTRUCTOR(arguments) (after labels and DIMs, resolve_symbols
 * made sure), the constructor they fit makes the whole record; else the
 * base's part first, by BASE(arguments) if the body starts with it or as
 * the base's constructor without arguments makes it, then the TYPE's own
 * fields.
 *
 * @param in    the interpreter
 * @param self  the record, THIS
 * @param ctor  the constructor
 * @param line  the program line, for errors
 */
void record_prologue(interp_t *in, uint8_t *self, const symbol_t *ctor, uint32_t line) {
    const symbol_t   *type  = ctor->owner;
    const ast_node_t *first = ctor->node->body;
    while (first
           && (first->kind == AST_LABEL || first->kind == AST_DATA || first->kind == AST_DIM)) {
        first = first->next;
    }
    if (first && first->kind == AST_REMAKE && !first->b) {
        remake(in, self, first); /* CONSTRUCTOR(arguments): another makes it all */
        return;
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
    cell_t value = record_value(in->heap, type, line);
    record_build(in, value.record->bytes, type, line);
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
    cell_t          value  = record_value(in->heap, ctor->record, node->line);
    cell_t          result = call_procedure(in, ctor, value.record->bytes, node->a, node->line);
    cell_clear(in->heap, &result);
    return value;
}

/**
 * The place of a record's field, of an element of an array field, or of
 * the whole array field when the MEMBER has no indexes. A record that is
 * no variable's, a FUNCTION's result or one made on the spot, is a
 * temporary, kept until the statement ends.
 *
 * @param in    the interpreter
 * @param node  the MEMBER
 * @return      the place
 */
static place_t member_place(interp_t *in, const ast_node_t *node) {
    /* The field's indexes first, as for an array element (element_place). */
    int64_t  index[ARRAY_DIMENSIONS_MAX];
    uint32_t count = eval_indexes(in, node->a, index, node->line);

    /* The record it belongs to. */
    const ast_node_t *base = node->b;
    uint8_t          *bytes;
    if (base->kind == AST_MEMBER && !symbols_is_method(base->symbol)) {
        bytes = member_place(in, base).at;
    } else if (symbols_is_place(base)) {
        bytes = target_place(in, base).at;
    } else {
        bytes = temporary(in, eval(in, base), node->line)->record->bytes;
    }

    /* The field in it. */
    const symbol_t *field = node->symbol;
    place_t         p     = place_at(bytes + field->offset, field);
    p.array               = field->kind == SYM_ARRAY;
    if (p.array && node->a) {
        return index_array(in, p, index, count, node->line);
    }
    return p;
}

/**
 * Works out a field's value: of a variable's record, of a FUNCTION's
 * result, or of a record made on the spot.
 *
 * @param in    the interpreter
 * @param node  the MEMBER
 * @return      a copy of the field, which the caller owns
 */
cell_t eval_member(interp_t *in, const ast_node_t *node) {
    if (symbols_is_method(node->symbol)) {
        return call_member(in, node, node->a);
    }
    return read_place(in, node, member_place(in, node));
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
    uint8_t          *self;
    if (symbols_is_place(base)) {
        self = target_place(in, base).at;
    } else {
        self = temporary(in, eval(in, base), member->line)->record->bytes;
    }
    const symbol_t *proc = member->symbol;
    if (base->kind != AST_BASE) {
        proc = virtual_target(proc, record_type(self, base->symbol->record));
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
 * base's TYPE (or one extending it), filled in as an assignment fills one.
 *
 * @param in     the interpreter
 * @param bytes  the record
 * @param base   the base TYPE
 * @param value  the value's expression
 */
static void put_base_part(interp_t *in, uint8_t *bytes, const symbol_t *base,
                          const ast_node_t *value) {
    place_write(in, place_at(bytes, base), eval(in, value), value->line);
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
        put_base_part(in, value.record->bytes, type->base, arg);
        arg  = arg->next;
        slot = type->base->frame;
    }
    for (; arg; arg = arg->next, slot++) {
        put_field(in, value.record->bytes, record_field(type, slot), arg);
    }
    return value;
}

/**
 * The place of a whole array: a variable's, or a record's array field
 * (for LBOUND, UBOUND and array arguments).
 *
 * @param in    the interpreter
 * @param node  the NAME or MEMBER, without indexes
 * @return      the place
 */
place_t array_place(interp_t *in, const ast_node_t *node) {
    return node->kind == AST_MEMBER ? target_place(in, node) : variable_place(in, node->symbol);
}

/**
 * Where a record an expression gives is: a variable's, an element's or a
 * field's place; for any other (a FUNCTION's result) a temporary's, kept
 * until the statement ends.
 *
 * @param in    the interpreter
 * @param node  the expression, a record
 * @return      the record's bytes
 */
uint8_t *record_address(interp_t *in, const ast_node_t *node) {
    if (symbols_is_place(node)) {
        return target_place(in, node).at;
    }
    return temporary(in, eval(in, node), node->line)->record->bytes;
}

/**
 * Runs a WITH block. Its variable holds the address of its record: a
 * place's, so ".field = value" changes it, or any other record's (a
 * FUNCTION's result, one made on the spot), which is kept as a temporary
 * of the WITH statement, destroyed when the block ends. Entered at a
 * label in it (interp_t.entering), the record is worked out all the same,
 * so the block has one.
 *
 * @param in    the interpreter
 * @param node  the WITH
 * @return      how the block ended
 */
flow_t exec_with(interp_t *in, const ast_node_t *node) {
    bool enter   = in->entering;
    in->entering = false;
    address_write(slot_address(in, node->symbol), record_address(in, node->a));
    in->entering = enter;
    return exec_block(in, node->body);
}

/**
 * The place a target names: a variable, an array element, or a record's
 * field.
 *
 * @param in    the interpreter
 * @param node  the NAME or MEMBER
 * @return      its place
 */
place_t target_place(interp_t *in, const ast_node_t *node) {
    if (node->kind == AST_DEREF) {
        return pointer_place(in, node);
    }
    if (node->kind == AST_MEMBER) {
        return member_place(in, node);
    }
    if (node->symbol->kind == SYM_ARRAY && node->a) {
        return element_place(in, node);
    }
    return variable_place(in, node->symbol);
}
