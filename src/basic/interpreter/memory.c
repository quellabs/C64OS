/*
 * Memory (value.h): values where they live, as fbc lays them out. A place
 * is read into a cell (place_read) and a cell written into a place
 * (place_write), as an assignment converts it. What a place holds in the
 * heap (a STRING's text, an array's elements, and so on for the fields of
 * a record) is its own: it is given back with it (memory_release), copied
 * with it (memory_copy), and kept by the sweep after an error
 * (memory_mark).
 *
 * A record put into one that is there already fills it in place, and
 * SWAP swaps their bytes, as fbc does: what refers into it goes on doing
 * so. The pointer to its TYPE's table of virtual procedures that a record
 * of a TYPE with RTTI starts with stays the record's own: a copy put into
 * a record keeps the record's, and a record read into a cell is of the
 * place's TYPE.
 */
#include "basic/interpreter/runtime.h"
#include "lib/lib.h"

/**
 * Reads an address kept in memory: a reference's, a BYREF parameter's,
 * THIS.
 *
 * @param at  where it is kept, 8 bytes
 * @return    the address
 */
uint8_t *address_read(const uint8_t *at) {
    uintptr_t address;
    memcpy(&address, at, sizeof address);
    return (uint8_t *)address;
}

/**
 * Keeps an address in memory (address_read).
 *
 * @param at       where to keep it, 8 bytes
 * @param address  the address
 */
void address_write(uint8_t *at, const uint8_t *address) {
    uintptr_t bits = (uintptr_t)address;
    memcpy(at, &bits, sizeof bits);
}

/**
 * A place: a value of a symbol's type at an address.
 *
 * @param at   the address
 * @param sym  the variable, array (for an element), field or TYPE
 * @return     the place
 */
place_t place_at(uint8_t *at, const symbol_t *sym) {
    return (place_t){ .at = at, .sym = sym, .array = false };
}

/**
 * The TYPE of the records a place of a symbol holds.
 *
 * @param sym  the variable, array, field or TYPE
 * @return     the TYPE, or NULL if it holds no records
 */
const symbol_t *place_record(const symbol_t *sym) {
    return sym->kind == SYM_TYPE ? sym : sym->record;
}

/**
 * Whether a place of a symbol holds a STRING's descriptor.
 *
 * @param sym  the variable, array, field or TYPE
 * @return     true if it does
 */
static bool holds_descriptor(const symbol_t *sym) {
    return sym->kind != SYM_TYPE && sym->type == TYPE_STRING && !sym->width
           && !(sym->flags & SYM_ZSTRING);
}

/**
 * A number's type as it lives in memory: the type declared, DOUBLE for
 * none.
 *
 * @param sym  the variable, array or field
 * @return     the type
 */
static token_type_t number_kind(const symbol_t *sym) {
    return sym->declared == TOK_NONE ? TOK_DOUBLE : sym->declared;
}

/**
 * Reads a number from memory.
 *
 * @param at    where it is
 * @param kind  its type
 * @return      the number
 */
cell_t number_read(const uint8_t *at, token_type_t kind) {
    uint32_t bytes = numeric_bytes(kind);
    if (kind == TOK_DOUBLE) {
        double d;
        memcpy(&d, at, 8);
        return cell_number(d);
    }
    if (kind == TOK_SINGLE) {
        float f;
        memcpy(&f, at, 4);
        return numeric_value(cell_number(f), TOK_SINGLE);
    }
    if (kind == TOK_BOOLEAN) {
        return cell_whole(TOK_BOOLEAN, at[0] ? -1 : 0); /* fbc keeps 1 for true */
    }

    /* A whole number, its sign carried up unless it has none. */
    uint64_t bits = 0;
    memcpy(&bits, at, bytes);
    if (!numeric_unsigned(kind) && bytes < 8 && (bits >> (8 * bytes - 1)) & 1) {
        bits |= ~(uint64_t)0 << (8 * bytes);
    }
    return cell_whole(kind, (int64_t)bits);
}

/**
 * Writes a number into memory, converted to the type there.
 *
 * @param at     where it goes
 * @param kind   the type there
 * @param value  the number
 */
void number_write(uint8_t *at, token_type_t kind, cell_t value) {
    cell_t fitted = numeric_value(value, kind);
    if (kind == TOK_DOUBLE) {
        memcpy(at, &fitted.number, 8);
    } else if (kind == TOK_SINGLE) {
        float f = (float)fitted.number;
        memcpy(at, &f, 4);
    } else if (kind == TOK_BOOLEAN) {
        at[0] = fitted.whole != 0;
    } else {
        memcpy(at, &fitted.whole, numeric_bytes(kind));
    }
}

/**
 * Whether an address is the start of the program's memory in the heap,
 * with room for some bytes: what a descriptor's text or elements must be.
 *
 * @param heap  the heap
 * @param at    the address
 * @param size  the bytes it must hold
 * @return      true if it is
 */
static bool sound_block(const heap_t *heap, const void *at, int64_t size) {
    size_t asked;
    return size >= 0 && heap_block(heap, at, &asked) && (uint64_t)size <= asked;
}

/**
 * A STRING's descriptor, made sound first: one that is not as BASIC makes
 * them (a pointer wrote over it: fbc's result is undefined) is made "",
 * so that text it does not hold is never read or given back.
 *
 * @param heap  the heap
 * @param at    where the descriptor is
 * @return      the descriptor
 */
fb_string_t *descriptor_at(const heap_t *heap, uint8_t *at) {
    fb_string_t *d     = (fb_string_t *)at;
    bool         empty = !d->data && d->length == 0 && d->size == 0;
    bool         held =
        d->data && d->length >= 0 && d->length < d->size && sound_block(heap, d->data, d->size);
    if (!empty && !held) {
        *d = (fb_string_t){ 0 };
    }
    return d;
}

/**
 * Whether an array's descriptor is as BASIC makes them: its elements a
 * block of the heap, its dimensions and bounds those it was sized with.
 *
 * @param heap  the heap
 * @param a     the descriptor
 * @param sym   the array, for its elements' size
 * @return      true if it is
 */
static bool sound_array(const heap_t *heap, const fb_array_t *a, const symbol_t *sym) {
    int64_t room = a->flags & FB_ARRAY_ROOM;
    if (!a->ptr) {
        return a->size == 0 && a->dimensions == 0;
    }
    if (a->element_len != (int64_t)sym->size || a->dimensions < 1 || a->dimensions > room
        || !sound_block(heap, a->ptr, a->size)) {
        return false;
    }
    uint64_t count = 1;
    for (int64_t d = 0; d < a->dimensions; d++) {
        const fb_dimension_t *dim = &a->dims[d];
        if (dim->upper < dim->lower || dim->elements != dim->upper - dim->lower + 1) {
            return false;
        }
        count *= (uint64_t)dim->elements;
    }
    return count * (uint64_t)a->element_len == (uint64_t)a->size;
}

/**
 * Puts text into a STRING's descriptor, giving back the text it had. The
 * text is copied, a NUL after it, as fbc's fb_StrAssign copies it.
 *
 * @param heap    the heap
 * @param d       the descriptor
 * @param text    the text
 * @param length  its length
 * @param line    the program line, for OUT OF MEMORY
 */
void descriptor_set(heap_t *heap, fb_string_t *d, const char *text, uint64_t length,
                    uint32_t line) {
    char *data = NULL;
    if (length > 0) {
        data = heap_alloc_owned(heap, length + 1, line);
        memcpy(data, text, length);
        data[length] = '\0';
    }
    heap_free(heap, descriptor_at(heap, (uint8_t *)d)->data);
    d->data   = data;
    d->length = (int64_t)length;
    d->size   = length > 0 ? (int64_t)length + 1 : 0;
}

/**
 * Puts a string into a STRING * n or ZSTRING * n, as fbc's fb_StrAssign
 * copies it: a STRING * n takes n of its characters, NULs and all, a
 * ZSTRING * n n - 1 and none from its first NUL on; NULs fill the rest.
 *
 * @param at   where its characters are
 * @param sym  the variable, element or field, for n
 * @param s    the string
 */
static void fixed_set(uint8_t *at, const symbol_t *sym, const basic_string_t *s) {
    bool        zstring = sym->flags & SYM_ZSTRING;
    uint32_t    room    = sym->width - zstring;
    uint32_t    length  = string_length(s);
    const char *text    = string_text(s);
    uint32_t    keep    = length < room ? length : room;
    for (uint32_t i = 0; zstring && i < keep; i++) {
        if (text[i] == '\0') {
            keep = i;
        }
    }
    memcpy(at, text, keep);
    memset(at + keep, 0, sym->width + !zstring - keep); /* and STRING * n's NUL after */
}

/* The tables of virtual procedures of the program being run, linked by
 * next (memory_tables): a record's first bytes point into one of them,
 * unless a pointer wrote over them. */
static const symbol_t *tables;

/**
 * The procedure a slot of a TYPE's table holds: the member procedure of
 * the TYPE, or of the nearest base that has one, with the slot, as a
 * pointer to it gives it (symbol_t.paired); 0 for an ABSTRACT one.
 *
 * @param type  the TYPE
 * @param slot  the slot, from 1
 * @return      the address
 */
static uint64_t slot_procedure(const symbol_t *type, uint32_t slot) {
    for (const symbol_t *t = type; t; t = t->base) {
        for (const symbol_t *m = t->methods; m; m = m->next) {
            if (m->vslot == slot) {
                return (m->flags & SYM_ABSTRACT) ? 0 : (uint64_t)(uintptr_t)m->paired;
            }
        }
        if (t->destructor && t->destructor->vslot == slot) {
            return (uint64_t)(uintptr_t)t->destructor->paired;
        }
    }
    return 0;
}

/**
 * Fills a TYPE's table of virtual procedures, in the variable that holds
 * it, as fbc's: 0, what names the TYPE (where fbc has its RTTI), then the
 * procedure of each slot. Its records point past the first two.
 *
 * @param table  the variable
 * @param at     its memory
 */
static void fill_table(symbol_t *table, uint8_t *at) {
    const symbol_t *type  = table->owner;
    uint64_t        words = (uint64_t)type->vslot + 2;
    for (uint64_t i = 0; i < words; i++) {
        uint64_t word = i == 1 ? (uint64_t)(uintptr_t)type : 0;
        if (i >= 2) {
            word = slot_procedure(type, (uint32_t)(i - 1));
        }
        memcpy(at + 8 * i, &word, sizeof word);
    }
    table->vtable = at + 16;
}

/**
 * Fills the tables of virtual procedures of the program about to run,
 * which the TYPEs' records will point to, and notes them for record_type.
 *
 * @param in       the interpreter, its globals made
 * @param symbols  the main program's symbols
 */
void memory_tables(interp_t *in, const symbols_t *symbols) {
    tables = NULL;
    for (symbol_t *v = symbols->slotted; v; v = v->slotted) {
        if (v->owner && v->owner->table == v) {
            fill_table(v, in->globals[v->slot].at);
            v->next = (symbol_t *)tables;
            tables  = v;
        }
    }
}

/**
 * The TYPE a record is of as the program runs: for a TYPE with RTTI, the
 * one whose table its first bytes point to (while it is made, the part
 * being made), if it is the place's TYPE or one that extends it; else
 * the place's own (memory of zeros, or bytes a pointer wrote over). For
 * any other, the TYPE it is a place of.
 *
 * @param bytes  the record
 * @param type   the TYPE of the place it is in
 * @return       its TYPE
 */
const symbol_t *record_type(const uint8_t *bytes, const symbol_t *type) {
    const uint8_t *vtable = NULL;
    if (type->flags & SYM_RTTI) {
        memcpy(&vtable, bytes, sizeof vtable);
    }
    if (!vtable || (type->table && type->table->vtable == vtable)) {
        return type;
    }
    for (const symbol_t *t = tables; t; t = t->next) {
        if (t->vtable == vtable) {
            const symbol_t *named = t->owner;
            return named == type || symbols_base_level(named, type) > 0 ? named : type;
        }
    }
    return type;
}

/**
 * Makes a record of a TYPE with RTTI point to its TYPE's table of virtual
 * procedures in its first bytes.
 *
 * @param bytes  the record
 * @param type   its TYPE
 */
void record_name_type(uint8_t *bytes, const symbol_t *type) {
    if (type->flags & SYM_RTTI) {
        const uint8_t *vtable = type->table ? type->table->vtable : NULL;
        memcpy(bytes, &vtable, sizeof vtable);
    }
}

/**
 * The bytes of a record that a copy of it fills: all but the first eight
 * of a TYPE with RTTI, which point to the table of the record's own TYPE.
 *
 * @param type  the TYPE
 * @return      where they start
 */
static uint64_t copied_from(const symbol_t *type) {
    return (type->flags & SYM_RTTI) ? 8 : 0;
}

/**
 * Makes a record value of a TYPE: a block of zeros in the heap, naming its
 * TYPE if it has RTTI; its fields are 0, "" and records of zeros.
 *
 * @param heap  the heap
 * @param type  the TYPE
 * @param line  the program line, for OUT OF MEMORY
 * @return      the value
 */
cell_t record_value(heap_t *heap, const symbol_t *type, uint32_t line) {
    basic_record_t *r = heap_alloc_owned(heap, sizeof(basic_record_t) + type->size, line);
    r->type           = type;
    record_name_type(r->bytes, type);
    return (cell_t){ .tag = CELL_RECORD, .record = r };
}

/* What memory_walk does at each STRING descriptor and array it finds. */
typedef enum {
    WALK_RELEASE, /* give back what they hold, leaving zeros */
    WALK_DEEPEN,  /* make what they hold the copy's own: they were copied byte by byte */
    WALK_MARK,    /* mark what they hold as still in use */
} walk_t;

typedef struct {
    heap_t  *heap;
    walk_t   what;
    uint32_t line; /* for OUT OF MEMORY */
} walker_t;

static void walk(walker_t *w, uint8_t *at, const symbol_t *sym, bool array);

/**
 * Walks the fields of a record of a TYPE: its own, then its base's.
 *
 * @param w      the walk
 * @param bytes  the record
 * @param type   the TYPE
 */
static void walk_record(walker_t *w, uint8_t *bytes, const symbol_t *type) {
    for (const symbol_t *t = type; t; t = t->base) {
        for (const symbol_t *f = t->fields; f; f = f->next) {
            walk(w, bytes + f->offset, f, f->kind == SYM_ARRAY);
        }
    }
}

/**
 * Whether a value of a symbol's type holds anything in the heap: a STRING,
 * or a record that does (SYM_HEAPED).
 *
 * @param sym  the variable, array, field or TYPE
 * @return     true if it may
 */
bool memory_holds_heap(const symbol_t *sym) {
    const symbol_t *type = place_record(sym);
    return type ? (type->flags & SYM_HEAPED) != 0 : holds_descriptor(sym);
}

/**
 * Walks a STRING's descriptor.
 *
 * @param w  the walk
 * @param d  the descriptor
 */
static void walk_descriptor(walker_t *w, fb_string_t *d) {
    if (!descriptor_at(w->heap, (uint8_t *)d)->data) {
        return;
    }
    if (w->what == WALK_RELEASE) {
        heap_free(w->heap, d->data);
        *d = (fb_string_t){ 0 };
    } else if (w->what == WALK_MARK) {
        heap_mark(d->data);
    } else {
        char *copy = heap_alloc_owned(w->heap, (size_t)d->size, w->line);
        memcpy(copy, d->data, (size_t)d->size);
        d->data = copy;
    }
}

/**
 * Walks the elements of an array.
 *
 * @param w      the walk
 * @param a      its descriptor (fixed fields' made up: array_view)
 * @param sym    the array, for the elements' type
 * @param owned  true if the elements are the descriptor's in the heap
 */
static void walk_elements(walker_t *w, fb_array_t *a, const symbol_t *sym, bool owned) {
    if (!a->ptr) {
        return;
    }
    if (owned && w->what == WALK_MARK && heap_mark(a->ptr)) {
        return; /* marked already */
    }
    if (owned && w->what == WALK_DEEPEN) {
        uint8_t *copy = heap_alloc_owned(w->heap, (size_t)a->size, w->line);
        memcpy(copy, a->ptr, (size_t)a->size);
        a->data = copy + (a->data - a->ptr);
        a->ptr  = copy;
    }
    uint64_t count = memory_holds_heap(sym) ? array_count(a) : 0;
    for (uint64_t i = 0; i < count; i++) {
        walk(w, a->ptr + i * (uint64_t)a->element_len, sym, false);
    }
    if (owned && w->what == WALK_RELEASE) {
        heap_free(w->heap, a->ptr);
        int64_t flags = a->flags;
        memset(a, 0, sizeof(fb_array_t) + sizeof(fb_dimension_t) * (size_t)a->dimensions);
        a->flags = flags;
    }
}

/**
 * Walks a value in memory: what its STRINGs and arrays hold, at any
 * depth.
 *
 * @param w      the walk
 * @param at     where it is
 * @param sym    its variable, array, field or TYPE
 * @param array  true for a whole array, false for one value
 */
static void walk(walker_t *w, uint8_t *at, const symbol_t *sym, bool array) {
    if (array) {
        _Alignas(8) uint8_t room[ARRAY_VIEW_ROOM];
        fb_array_t         *a = array_view(w->heap, (place_t){ at, sym, true }, (fb_array_t *)room);
        walk_elements(w, a, sym, !sym->bounds);
        return;
    }
    const symbol_t *type = place_record(sym);
    if (type) {
        walk_record(w, at, type);
    } else if (holds_descriptor(sym)) {
        walk_descriptor(w, (fb_string_t *)at);
    }
}

/**
 * Gives back what a value in memory holds in the heap, leaving zeros
 * there: its STRINGs' text, its arrays' elements, at any depth. No
 * destructor runs (objects.c runs them).
 *
 * @param heap   the heap
 * @param at     where it is
 * @param sym    its variable, array, field or TYPE
 * @param array  true for a whole array
 */
void memory_release(heap_t *heap, uint8_t *at, const symbol_t *sym, bool array) {
    walker_t w = { heap, WALK_RELEASE, 0 };
    if (array || memory_holds_heap(sym)) {
        walk(&w, at, sym, array);
    }
}

/**
 * Makes a copy of a value its own after its bytes were copied: what its
 * STRINGs and arrays hold is copied too, at any depth.
 *
 * @param heap   the heap
 * @param at     the copy
 * @param sym    its variable, array, field or TYPE
 * @param array  true for a whole array
 * @param line   the program line, for OUT OF MEMORY
 */
void memory_deepen(heap_t *heap, uint8_t *at, const symbol_t *sym, bool array, uint32_t line) {
    walker_t w = { heap, WALK_DEEPEN, line };
    if (array || memory_holds_heap(sym)) {
        walk(&w, at, sym, array);
    }
}

/**
 * Marks what a value in memory holds in the heap as still in use, for the
 * sweep after an error.
 *
 * @param heap   the heap
 * @param at     where it is
 * @param sym    its variable, array, field or TYPE
 * @param array  true for a whole array
 */
void memory_mark(heap_t *heap, uint8_t *at, const symbol_t *sym, bool array) {
    walker_t w = { heap, WALK_MARK, 0 };
    if (array || memory_holds_heap(sym)) {
        walk(&w, at, sym, array);
    }
}

/**
 * Gives back what a value holds, and leaves the cell holding the number 0.
 *
 * @param heap  the heap
 * @param cell  the cell
 */
void cell_clear(heap_t *heap, cell_t *cell) {
    if (cell->tag == CELL_STRING) {
        string_release(heap, cell->string);
    } else if (cell->tag == CELL_RECORD) {
        memory_release(heap, cell->record->bytes, cell->record->type, false);
        heap_free(heap, cell->record);
    }
    *cell = cell_number(0);
}

/**
 * Puts a value into a cell, giving back what the cell held. The cell takes
 * over the value.
 *
 * @param heap   the heap
 * @param dst    the cell
 * @param value  the value
 */
void cell_move(heap_t *heap, cell_t *dst, cell_t value) {
    cell_clear(heap, dst);
    *dst = value;
}

/**
 * A copy of a value with all it holds: a record and what its fields hold,
 * at any depth; a string or number as cell_copy.
 *
 * @param heap  the heap
 * @param cell  the cell to copy
 * @param line  the program line, for OUT OF MEMORY
 * @return      the copy, which the caller owns
 */
cell_t cell_clone(heap_t *heap, const cell_t *cell, uint32_t line) {
    if (cell->tag != CELL_RECORD) {
        return cell_copy(cell);
    }
    const symbol_t *type = cell->record->type;
    cell_t          copy = record_value(heap, type, line);
    memcpy(copy.record->bytes, cell->record->bytes, type->size);
    memory_deepen(heap, copy.record->bytes, type, false, line);
    return copy;
}

/**
 * The mask of a bit field's bits, at the bottom.
 *
 * @param field  the bit field
 * @return       the mask
 */
static uint64_t bits_mask(const symbol_t *field) {
    return field->bits >= 64 ? ~(uint64_t)0 : ((uint64_t)1 << field->bits) - 1;
}

/**
 * Reads a bit field, as fbc's astAccessBitfield does: the bytes it is in,
 * shifted down to its first bit and masked, as a UINTEGER; a BOOLEAN's
 * as an INTEGER, negated as fbc converts it (true is -1, three bits set
 * -3) (symbols_bits_type).
 *
 * @param at     its bytes
 * @param field  the bit field
 * @return       the number
 */
static cell_t bits_read(const uint8_t *at, const symbol_t *field) {
    uint64_t bytes = 0;
    memcpy(&bytes, at, field->size);
    uint64_t value = (bytes >> field->bitpos) & bits_mask(field);
    if (symbols_bits_type(field) == TOK_INTEGER) {
        return cell_whole(TOK_INTEGER, -(int64_t)value);
    }
    return cell_whole(TOK_UINTEGER, (int64_t)value);
}

/**
 * Writes a number into a bit field, as fbc's astSetBitfield does: the
 * number converted to the field's type, its bits cut to the field's and
 * put in place of the field's bits; the other bits of the bytes stay. A
 * BOOLEAN's true sets all its bits; one joined to a wider bit field's
 * bytes takes the number as theirs does.
 *
 * @param at     its bytes
 * @param field  the bit field
 * @param value  the number
 */
static void bits_write(uint8_t *at, const symbol_t *field, cell_t value) {
    token_type_t kind      = number_kind(field);
    uint8_t      fitted[8] = { 0 };
    if (kind == TOK_BOOLEAN && field->size > 1) {
        kind = TOK_LONGINT;
    }
    number_write(fitted, kind, value);
    uint64_t bits = 0;
    memcpy(&bits, fitted, sizeof bits);
    if (kind == TOK_BOOLEAN) {
        bits = bits ? ~(uint64_t)0 : 0;
    }

    /* Clear the field's bits, then put the new ones in. */
    uint64_t mask  = bits_mask(field);
    uint64_t bytes = 0;
    memcpy(&bytes, at, field->size);
    bytes = (bytes & ~(mask << field->bitpos)) | ((bits & mask) << field->bitpos);
    memcpy(at, &bytes, field->size);
}

/**
 * Reads the value a place holds: a number of its type (a bit field's:
 * bits_read), a string (a STRING
 * * n's or ZSTRING * n's n characters, as fixed_view cuts them), or a copy
 * of a record, of the place's TYPE.
 *
 * @param in    the interpreter
 * @param p     the place, of one value
 * @param line  the program line, for OUT OF MEMORY
 * @return      the value, which the caller owns
 */
cell_t place_read(interp_t *in, place_t p, uint32_t line) {
    const symbol_t *sym  = p.sym;
    const symbol_t *type = place_record(sym);
    if (sym->bits) {
        return bits_read(p.at, sym);
    }
    if (type) {
        cell_t   copy = record_value(in->heap, type, line);
        uint64_t from = copied_from(type);
        memcpy(copy.record->bytes + from, p.at + from, type->size - from);
        memory_deepen(in->heap, copy.record->bytes, type, false, line);
        return copy;
    }
    if (holds_descriptor(sym)) {
        const fb_string_t *d = descriptor_at(in->heap, p.at);
        return cell_string(string_new(in->heap, d->data, (uint64_t)d->length, line));
    }
    if (sym->type == TYPE_STRING && !sym->width) {
        return zstring_read(in, p.at, line); /* what a ZSTRING PTR points to */
    }
    if (sym->type == TYPE_STRING) {
        return cell_string(string_new(in->heap, (const char *)p.at, sym->width, line));
    }
    return number_read(p.at, number_kind(sym));
}

/**
 * Puts a record value into a record in place, as fbc copies a record's
 * fields over another's (its own TYPE's name stays, or memory of zeros
 * gets the place's): only the fields of
 * the place's TYPE, when the value is of one that extends it, the rest of
 * the value given back.
 *
 * @param in     the interpreter
 * @param p      the place
 * @param value  the record, which this takes over
 */
static void record_write(interp_t *in, place_t p, cell_t value) {
    const symbol_t *type = place_record(p.sym);
    basic_record_t *from = value.record;
    uint64_t        skip = copied_from(type);
    memory_release(in->heap, p.at, type, false);
    memcpy(p.at + skip, from->bytes + skip, type->size - skip);
    if (record_type(p.at, type) == type) {
        record_name_type(p.at, type); /* memory of zeros, a DIM's: it is the place's TYPE */
    }

    /* The fields of the TYPEs that extend the place's are the value's to
     * give back; those copied are the place's now. */
    for (const symbol_t *t = from->type; t && t != type; t = t->base) {
        for (const symbol_t *f = t->fields; f; f = f->next) {
            memory_release(in->heap, from->bytes + f->offset, f, f->kind == SYM_ARRAY);
        }
    }
    heap_free(in->heap, from);
}

/**
 * Puts a value into a place, converted to the type it was declared with,
 * as an assignment does: a number fitted to its type (a bit field's
 * bits: bits_write), a string copied in
 * (fitted to a STRING * n or ZSTRING * n: fixed_set), a record filled in
 * place (record_write). The place takes over the value.
 *
 * @param in     the interpreter
 * @param p      the place, of one value
 * @param value  the value, of the place's type (a number of any)
 * @param line   the program line, for errors
 */
void place_write(interp_t *in, place_t p, cell_t value, uint32_t line) {
    const symbol_t *sym = p.sym;
    if (sym->bits) {
        bits_write(p.at, sym, value);
        return;
    }
    if (place_record(sym)) {
        record_write(in, p, value);
        return;
    }
    if (holds_descriptor(sym)) {
        const basic_string_t *s = value.string;
        descriptor_set(in->heap, (fb_string_t *)p.at, string_text(s), string_length(s), line);
    } else if (sym->type == TYPE_STRING && !sym->width) {
        zstring_write(in, p.at, value.string, line);
    } else if (sym->type == TYPE_STRING) {
        fixed_set(p.at, sym, value.string);
    } else {
        number_write(p.at, number_kind(sym), value);
    }
    cell_clear(in->heap, &value);
}

/**
 * Reads the number a place of a number holds, a bit field's too.
 *
 * @param p  the place
 * @return   the number
 */
static cell_t number_at(place_t p) {
    return p.sym->bits ? bits_read(p.at, p.sym) : number_read(p.at, number_kind(p.sym));
}

/**
 * Writes a number into a place of a number, a bit field's too.
 *
 * @param p      the place
 * @param value  the number
 */
static void number_put(place_t p, cell_t value) {
    if (p.sym->bits) {
        bits_write(p.at, p.sym, value);
    } else {
        number_write(p.at, number_kind(p.sym), value);
    }
}

/**
 * Swaps the values of two places of one type byte by byte, as fbc's SWAP
 * swaps STRINGs' descriptors and records; two bit fields by their
 * values, the other bits of their bytes staying.
 *
 * @param a  one place
 * @param b  the other
 */
void place_swap(place_t a, place_t b) {
    if (a.sym->bits || b.sym->bits) {
        cell_t first = number_at(a);
        number_put(a, number_at(b));
        number_put(b, first);
        return;
    }
    for (uint64_t i = 0; i < a.sym->size; i++) {
        uint8_t t = a.at[i];
        a.at[i]   = b.at[i];
        b.at[i]   = t;
    }
}

/**
 * How many elements an array has.
 *
 * @param a  its descriptor
 * @return   the count; 0 while it has none
 */
uint64_t array_count(const fb_array_t *a) {
    if (!a->ptr || a->element_len == 0) {
        return 0;
    }
    return (uint64_t)a->size / (uint64_t)a->element_len;
}

/**
 * Fills in where an array's descriptor says its element at indexes all 0
 * would be (fbc's data), from where its elements are and its bounds.
 *
 * @param a  the descriptor
 */
static void point_data(fb_array_t *a) {
    int64_t offset = 0;
    for (int64_t d = 0; d < a->dimensions; d++) {
        offset = offset * a->dims[d].elements + a->dims[d].lower;
    }
    a->data = a->ptr - offset * a->element_len;
}

/**
 * The descriptor of a whole array: the one a variable or a field sized
 * later holds, made sound first (one a pointer wrote over, which is not
 * as BASIC makes them, is made an array not sized yet: fbc's result is
 * undefined); for a fixed array field, whose elements are in the record,
 * one made up in room from its bounds (symbol_t.bounds).
 *
 * @param heap   the heap
 * @param whole  the place of the whole array
 * @param room   room for a descriptor of ARRAY_DIMENSIONS_MAX dimensions
 * @return       the descriptor
 */
fb_array_t *array_view(const heap_t *heap, place_t whole, fb_array_t *room) {
    const symbol_t *sym = whole.sym;
    if (!sym->bounds) {
        fb_array_t *a = (fb_array_t *)whole.at;
        if (!sound_array(heap, a, sym)) {
            int64_t keep = a->flags & (FB_ARRAY_ROOM | FB_ARRAY_FIXED);
            memset(a, 0, sizeof(fb_array_t));
            a->flags = keep;
        }
        return a;
    }
    uint64_t count = 1;
    for (uint32_t d = 0; d < sym->dimensions; d++) {
        int64_t lower = sym->bounds[2 * d], upper = sym->bounds[2 * d + 1];
        room->dims[d] = (fb_dimension_t){ upper - lower + 1, lower, upper };
        count *= (uint64_t)(upper - lower + 1);
    }
    room->ptr         = whole.at;
    room->element_len = (int64_t)sym->size;
    room->size        = (int64_t)(count * sym->size);
    room->dimensions  = sym->dimensions;
    room->flags       = sym->dimensions | FB_ARRAY_FIXED;
    point_data(room);
    return room;
}

/**
 * Where an array's element at the given indexes is.
 *
 * @param in     the interpreter
 * @param a      the array's descriptor
 * @param index  the indexes
 * @param count  how many
 * @param line   the program line, for the error
 * @return       the element's address; raises OUT OF BOUNDS ARRAY ACCESS for
 *               an index outside the bounds or an array not sized yet,
 *               WRONG NUMBER OF DIMENSIONS for the wrong number of indexes
 */
uint8_t *array_element(interp_t *in, const fb_array_t *a, const int64_t *index, uint32_t count,
                       uint32_t line) {
    if (!a->ptr) {
        interp_raise(in, BASIC_ERR_OUT_OF_BOUNDS_ARRAY_ACCESS, line);
    }
    if (a->dimensions != count) {
        interp_raise(in, BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, line);
    }
    uint64_t at = 0;
    for (uint32_t d = 0; d < count; d++) {
        const fb_dimension_t *dim = &a->dims[d];
        if (index[d] < dim->lower || index[d] > dim->upper) {
            interp_raise(in, BASIC_ERR_OUT_OF_BOUNDS_ARRAY_ACCESS, line);
        }
        at = at * (uint64_t)dim->elements + (uint64_t)(index[d] - dim->lower);
    }
    return a->ptr + at * (uint64_t)a->element_len;
}

/**
 * How many elements a shape holds.
 *
 * @param in     the interpreter
 * @param shape  the dimensions and bounds
 * @param size   the bytes of one element
 * @param line   the program line, for the error
 * @return       the count; raises WRONG NUMBER OF DIMENSIONS for too many
 *               dimensions, ILLEGAL FUNCTION CALL for an upper bound below
 *               the lower one, OUT OF MEMORY if they cannot fit the heap
 */
static uint64_t shape_count(interp_t *in, const array_shape_t *shape, uint64_t size,
                            uint32_t line) {
    if (shape->dimensions == 0 || shape->dimensions > ARRAY_DIMENSIONS_MAX) {
        interp_raise(in, BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, line);
    }
    uint64_t count = 1;
    uint64_t most  = in->heap->size / (size ? size : 1);
    for (uint32_t d = 0; d < shape->dimensions; d++) {
        if (shape->upper[d] < shape->lower[d]) {
            interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, line);
        }
        uint64_t extent = (uint64_t)(shape->upper[d] - shape->lower[d]) + 1;
        if (extent > most || count * extent > most) {
            interp_raise(in, BASIC_ERR_OUT_OF_MEMORY, line);
        }
        count *= extent;
    }
    return count;
}

/**
 * Gives an array's descriptor a shape: its dimensions and bounds, and
 * where its elements are.
 *
 * @param a      the descriptor
 * @param shape  the dimensions and bounds
 * @param ptr    the elements
 * @param count  how many
 */
static void describe(fb_array_t *a, const array_shape_t *shape, uint8_t *ptr, uint64_t count) {
    a->ptr        = ptr;
    a->size       = (int64_t)count * a->element_len;
    a->dimensions = shape->dimensions;
    for (uint32_t d = 0; d < shape->dimensions; d++) {
        int64_t lower = shape->lower[d], upper = shape->upper[d];
        a->dims[d] = (fb_dimension_t){ upper - lower + 1, lower, upper };
    }
    point_data(a);
}

/**
 * Gives an array new elements of a shape, every one zeros (0, "", records
 * of zeros: the caller makes the records). What it held before must be
 * given back already.
 *
 * @param in     the interpreter
 * @param a      its descriptor
 * @param sym    the array, for its elements' size
 * @param shape  the dimensions and bounds
 * @param fixed  true if its bounds never change (FB_ARRAY_FIXED)
 * @param line   the program line, for errors
 */
void array_allocate(interp_t *in, fb_array_t *a, const symbol_t *sym, const array_shape_t *shape,
                    bool fixed, uint32_t line) {
    uint64_t count = shape_count(in, shape, sym->size, line);
    uint8_t *ptr   = heap_alloc_owned(in->heap, count * sym->size, line);
    a->element_len = (int64_t)sym->size;
    a->flags       = shape->dimensions | (fixed ? FB_ARRAY_FIXED : 0);
    describe(a, shape, ptr, count);
}

/**
 * Gives an array a new shape, keeping its elements in the order they are
 * stored in, as FreeBASIC's REDIM PRESERVE does: elements past the new end
 * are given back (destroyed before by the caller), new ones are zeros.
 *
 * @param in     the interpreter
 * @param a      its descriptor, with elements
 * @param sym    the array, for its elements' type
 * @param shape  the new dimensions and bounds
 * @param line   the program line, for errors
 * @return       how many elements were kept
 */
uint64_t array_reshape(interp_t *in, fb_array_t *a, const symbol_t *sym, const array_shape_t *shape,
                       uint32_t line) {
    uint64_t count = shape_count(in, shape, sym->size, line);
    uint64_t had   = array_count(a);
    uint64_t kept  = had < count ? had : count;
    uint8_t *ptr   = heap_alloc_owned(in->heap, count * sym->size, line);
    memcpy(ptr, a->ptr, kept * sym->size);
    for (uint64_t i = kept; i < had; i++) {
        memory_release(in->heap, a->ptr + i * sym->size, sym, false);
    }
    heap_free(in->heap, a->ptr);
    describe(a, shape, ptr, count);
    return kept;
}
