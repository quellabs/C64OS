/*
 * Keeping references sound. A reference (DIM BYREF), a BYREF parameter,
 * THIS and a WITH hold the cell of something else (CELL_REF), which must
 * stay where it is as long as they do:
 *
 * - A record put into a record that is there already fills it in place
 *   (fill_cell), and SWAP swaps what two records hold (swap_cells), as
 *   FreeBASIC copies a record's bytes over the other's: what refers into
 *   it goes on doing so.
 * - REDIM, REDIM PRESERVE and ERASE give back or move an array's
 *   elements. FreeBASIC leaves a reference into them pointing to memory
 *   given back, which a later write may spoil (the C standard leaves it
 *   undefined). Here such a reference is moved first to a cell of its
 *   own, an orphan, holding the value it last had (references_detach),
 *   so the heap is never written once given back. An orphan goes when no
 *   reference is left to it, or with the global cells it was made with.
 */
#include "basic/interpreter/runtime.h"

/**
 * The cells an array or record holds.
 *
 * @param owner  the cell holding it
 * @param count  gets how many there are; 0 for anything else
 * @return       the first of them, or NULL
 */
static cell_t *owned_cells(const cell_t *owner, uint64_t *count) {
    *count = 0;
    if (owner->tag == CELL_ARRAY && owner->array) {
        *count = owner->array->count;
        return owner->array->cells;
    }
    if (owner->tag == CELL_RECORD) {
        *count = owner->record->count;
        return owner->record->cells;
    }
    return NULL;
}

/**
 * Whether a cell is one of those an array or record holds, or with deep
 * one of those the records and arrays in it hold, at any depth.
 *
 * @param owner   the cell holding the array or record
 * @param target  the cell looked for
 * @param deep    true to look inside the elements and fields too
 * @return        true if it is
 */
static bool holds(const cell_t *owner, const cell_t *target, bool deep) {
    uint64_t      count;
    const cell_t *cells = owned_cells(owner, &count);
    uintptr_t     at    = (uintptr_t)target;
    if (!cells) {
        return false;
    }
    if (at >= (uintptr_t)cells && at < (uintptr_t)(cells + count)) {
        return true;
    }
    for (uint64_t i = 0; deep && i < count; i++) {
        if (holds(&cells[i], target, true)) {
            return true;
        }
    }
    return false;
}

/**
 * Makes an orphan: a cell of its own with a copy of what a cell holds, for
 * a reference to the cell to refer to instead. It is noted, to be given
 * back with the global cells (orphans_free).
 *
 * @param in      the interpreter
 * @param target  the cell
 * @param line    the program line, for OUT OF MEMORY
 * @return        the orphan
 */
static cell_t *orphan(interp_t *in, const cell_t *target, uint32_t line) {
    cell_t *cell = heap_alloc(in->heap, sizeof(cell_t), line);
    *cell        = cell_clone(in->heap, target, line);
    list_add(in, &in->orphans, cell, line);
    return cell;
}

/**
 * Makes every reference among a row of cells that refers to one cell refer
 * to another instead.
 *
 * @param cells  the cells, or NULL
 * @param count  how many
 * @param from   the cell referred to
 * @param to     the cell to refer to instead
 */
static void redirect_in(cell_t *cells, uint32_t count, const cell_t *from, cell_t *to) {
    for (uint32_t i = 0; cells && i < count; i++) {
        if (cells[i].tag == CELL_REF && cells[i].ref == from) {
            cells[i].ref = to;
        }
    }
}

/**
 * Makes every reference to a cell refer to another instead: those in the
 * global cells (the prompt's too, while a program runs) and in the cells
 * of the calls being run, and the STRING * n places BYREF STRING
 * parameters copy back to.
 *
 * @param in    the interpreter
 * @param from  the cell referred to
 * @param to    the cell to refer to instead
 */
static void redirect(interp_t *in, const cell_t *from, cell_t *to) {
    redirect_in(in->globals, in->global_count, from, to);
    redirect_in(in->outer_globals, in->outer_count, from, to);
    for (frame_t *f = in->frame; f; f = f->caller) {
        redirect_in(f->cells, f->procedure->frame, from, to);
        for (copy_back_t *copy = f->copies; copy; copy = copy->next) {
            copy->place = copy->place == from ? to : copy->place;
        }
    }
}

/**
 * Moves the references among a row of cells that refer into an array or
 * record to orphans: one for each cell referred to, which every reference
 * to that cell then refers to (references_detach).
 *
 * @param in     the interpreter
 * @param cells  the cells, or NULL
 * @param count  how many
 * @param owner  the cell holding the array or record
 * @param deep   true for references into its elements and fields too
 * @param line   the program line, for OUT OF MEMORY
 */
static void detach_in(interp_t *in, cell_t *cells, uint32_t count, const cell_t *owner, bool deep,
                      uint32_t line) {
    for (uint32_t i = 0; cells && i < count; i++) {
        if (cells[i].tag == CELL_REF && holds(owner, cells[i].ref, deep)) {
            const cell_t *from = cells[i].ref;
            redirect(in, from, orphan(in, from, line));
        }
    }
}

/**
 * Moves every reference into an array or record about to be given back
 * or moved to an orphan with the value it refers to now, wherever it is
 * (redirect).
 *
 * @param in     the interpreter
 * @param owner  the cell holding the array or record; nothing is done for
 *               anything else
 * @param deep   true when the records and arrays in it go too; false when
 *               only its own cells move (REDIM PRESERVE)
 * @param line   the program line, for OUT OF MEMORY
 */
void references_detach(interp_t *in, const cell_t *owner, bool deep, uint32_t line) {
    uint64_t count;
    if (!owned_cells(owner, &count)) {
        return;
    }
    detach_in(in, in->globals, in->global_count, owner, deep, line);
    detach_in(in, in->outer_globals, in->outer_count, owner, deep, line);
    for (frame_t *f = in->frame; f; f = f->caller) {
        detach_in(in, f->cells, f->procedure->frame, owner, deep, line);
        for (const copy_back_t *copy = f->copies; copy; copy = copy->next) {
            if (holds(owner, copy->place, deep)) {
                const cell_t *from = copy->place;
                redirect(in, from, orphan(in, from, line));
            }
        }
    }
}

/**
 * Puts a value into a cell, as FreeBASIC copies it: a record into a
 * record of its TYPE already there field by field, and a fixed array (a
 * field's) into one of its size element by element, so that what refers
 * to the cells inside goes on referring to them. Anything else replaces
 * what the cell held, references into which go to orphans first.
 *
 * @param in     the interpreter
 * @param dst    the cell
 * @param value  the value, which the cell takes over
 * @param line   the program line, for errors
 */
void fill_cell(interp_t *in, cell_t *dst, cell_t value, uint32_t line) {
    uint64_t count;
    cell_t  *from = owned_cells(&value, &count);
    bool     same = dst->tag == CELL_RECORD && value.tag == CELL_RECORD
                    && dst->record->type == value.record->type;
    if (!same && dst->tag == CELL_ARRAY && value.tag == CELL_ARRAY && dst->array && value.array) {
        same = dst->array->fixed && dst->array->count == count;
    }
    if (!same) {
        references_detach(in, dst, true, line);
        cell_move(in->heap, dst, value);
        return;
    }

    /* Field by field, or element by element, into what is there. */
    cell_t *into = owned_cells(dst, &count);
    for (uint64_t i = 0; i < count; i++) {
        fill_cell(in, &into[i], from[i], line);
        from[i] = cell_number(0);
    }
    cell_clear(in->heap, &value);
}

/**
 * Swaps what two cells hold, as SWAP does: two records of one TYPE, made
 * first if not yet (a cell of zeros), field by field, and two fixed
 * arrays of one size element by element, so that the cells inside stay
 * where they are and what refers to them sees the value swapped in, as in
 * FreeBASIC; anything else, a dynamic array's elements too, swaps whole.
 *
 * @param in    the interpreter
 * @param a     the one cell
 * @param b     the other
 * @param type  their TYPE, for records; else NULL
 * @param line  the program line, for errors
 */
void swap_cells(interp_t *in, cell_t *a, cell_t *b, const symbol_t *type, uint32_t line) {
    if (type && (a->tag == CELL_RECORD || b->tag == CELL_RECORD)) {
        if (a->tag != CELL_RECORD) {
            cell_move(in->heap, a, record_make(in, type, line));
        }
        if (b->tag != CELL_RECORD) {
            cell_move(in->heap, b, record_make(in, type, line));
        }
    }
    uint64_t count, other;
    cell_t  *x    = owned_cells(a, &count);
    cell_t  *y    = owned_cells(b, &other);
    bool     same = a->tag == CELL_RECORD && b->tag == CELL_RECORD && count == other;
    if (a->tag == CELL_ARRAY && b->tag == CELL_ARRAY && x && y) {
        same = a->array->fixed && b->array->fixed && count == other;
    }
    if (!same) {
        cell_t was = *a;
        *a         = *b;
        *b         = was;
        return;
    }
    for (uint64_t i = 0; i < count; i++) {
        swap_cells(in, &x[i], &y[i], NULL, line);
    }
}

/**
 * Whether a cell is referred to by a reference among a row of cells.
 *
 * @param cells   the cells, or NULL
 * @param count   how many
 * @param target  the cell
 * @param skip    a row not to look in (the frame being given back)
 * @return        true if it is
 */
static bool referred_in(const cell_t *cells, uint32_t count, const cell_t *target,
                        const cell_t *skip) {
    for (uint32_t i = 0; cells && cells != skip && i < count; i++) {
        if (cells[i].tag == CELL_REF && cells[i].ref == target) {
            return true;
        }
    }
    return false;
}

/**
 * Whether a cell is referred to anywhere but in a frame's cells: by a
 * global cell, another call's cell or a STRING * n copied back to.
 *
 * @param in      the interpreter
 * @param target  the cell
 * @param skip    the frame's cells
 * @return        true if it is
 */
static bool referred(const interp_t *in, const cell_t *target, const cell_t *skip) {
    if (referred_in(in->globals, in->global_count, target, skip)
        || referred_in(in->outer_globals, in->outer_count, target, skip)) {
        return true;
    }
    for (const frame_t *f = in->frame; f; f = f->caller) {
        if (referred_in(f->cells, f->procedure->frame, target, skip)) {
            return true;
        }
        for (const copy_back_t *copy = f->copies; copy; copy = copy->next) {
            if (copy->place == target) {
                return true;
            }
        }
    }
    return false;
}

/**
 * Gives back the orphan a reference in a row of cells being given back (a
 * call's frame) or re-bound refers to, if it is one and nothing else
 * refers to it.
 *
 * @param in      the interpreter
 * @param target  what the reference refers to
 * @param skip    the row the reference is in
 */
void orphans_release(interp_t *in, cell_t *target, const cell_t *skip) {
    for (uint32_t i = 0; i < in->orphans.count; i++) {
        if (in->orphans.cells[i] != target) {
            continue;
        }
        if (!referred(in, target, skip)) {
            cell_clear(in->heap, target);
            heap_free(in->heap, target);
            in->orphans.cells[i] = in->orphans.cells[--in->orphans.count];
        }
        return;
    }
}

/**
 * Gives back every orphan, and the list of them, with the global cells
 * their references are in (CLR, a program's end).
 *
 * @param in  the interpreter
 */
void orphans_free(interp_t *in) {
    for (uint32_t i = 0; i < in->orphans.count; i++) {
        cell_clear(in->heap, in->orphans.cells[i]);
        heap_free(in->heap, in->orphans.cells[i]);
    }
    heap_free(in->heap, in->orphans.cells);
    in->orphans = (cell_list_t){ 0 };
}

/**
 * Whether a global reference still refers to something after an error
 * stopped the program: a global cell, a cell inside what a global cell
 * holds, or an orphan. Anything else was in the calls' frames, given back.
 *
 * @param in      the interpreter
 * @param target  what it refers to
 * @return        true if it does
 */
bool references_alive(const interp_t *in, const cell_t *target) {
    const cell_t  *rows[2]   = { in->globals, in->outer_globals };
    const uint32_t counts[2] = { in->global_count, in->outer_count };
    for (int r = 0; r < 2; r++) {
        for (uint32_t i = 0; rows[r] && i < counts[r]; i++) {
            if (&rows[r][i] == target || holds(&rows[r][i], target, true)) {
                return true;
            }
        }
    }
    for (uint32_t i = 0; i < in->orphans.count; i++) {
        if (in->orphans.cells[i] == target) {
            return true;
        }
    }
    return false;
}
