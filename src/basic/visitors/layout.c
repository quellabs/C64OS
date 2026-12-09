/*
 * The layout pass: once a program is checked, every TYPE's records are
 * laid out as fbc lays them out on a 64-bit machine (size.c), every
 * variable gets the size and alignment of its value, and every SUB's or
 * FUNCTION's variables their offsets in its frame, each slot taking what
 * symbols_storage says it holds. The interpreter keeps its values in
 * memory so.
 *
 * A global variable lives in memory of its own, so it needs no offset:
 * at READY. new ones come with every line.
 */
#include "basic/visitors/visitors.h"

typedef struct {
    ast_visitor_t base;
    semantic_t   *s;
} layout_pass_t;

/**
 * Notes on a variable what one value of it takes.
 *
 * @param s    the analysis
 * @param sym  the variable or array
 * @return     sym
 */
static symbol_t *lay_out_value(semantic_t *s, symbol_t *sym) {
    sym->size  = size_of_symbol(s, sym);
    sym->align = align_of_symbol(s, sym);
    return sym;
}

/**
 * Lays out variables of a frame in the order they got their slots: those
 * given theirs before a variable first (the list has the last first),
 * then it at the next offset its slot's alignment allows.
 *
 * @param s  the analysis
 * @param v  the variable, on its frame's list
 * @return   the bytes the variables take, up to and with it
 */
static uint64_t lay_out_locals(semantic_t *s, symbol_t *v) {
    if (!v) {
        return 0;
    }
    uint64_t at    = lay_out_locals(s, v->slotted);
    uint64_t align = symbols_storage_align(lay_out_value(s, v));
    v->offset      = (at + align - 1) & ~(align - 1);
    return v->offset + symbols_storage(v);
}

/**
 * Lays out a SUB's or FUNCTION's frame; its size is noted on the
 * procedure.
 *
 * @param s     the analysis
 * @param proc  the SUB or FUNCTION
 */
static void lay_out_frame(semantic_t *s, symbol_t *proc) {
    proc->size = lay_out_locals(s, proc->locals);
}

/**
 * Notes on a TYPE whether its records hold something in the heap
 * (SYM_HEAPED): a STRING field, an array field sized as the program runs,
 * or a field whose records do, its base's included.
 *
 * @param type  the TYPE
 * @return      true if they do
 */
static bool heaped(symbol_t *type) {
    bool held = type->base && heaped((symbol_t *)type->base);
    for (const symbol_t *f = type->fields; f && !held; f = f->next) {
        bool string = f->type == TYPE_STRING && !f->width;
        bool sized  = f->kind == SYM_ARRAY && (f->flags & SYM_DYNAMIC);
        held        = string || sized || (f->record && heaped((symbol_t *)f->record));
    }
    if (held) {
        type->flags |= SYM_HEAPED;
    }
    return held;
}

/**
 * Lays out what a statement declares: a TYPE's records and its table of
 * virtual procedures (visitors/vtable.c), a procedure's frame.
 *
 * @param v     the pass
 * @param node  the node
 * @return      true to walk what it holds
 */
static bool enter(ast_visitor_t *v, ast_node_t *node) {
    layout_pass_t *pass = (layout_pass_t *)v;
    if (node->kind == AST_TYPE && node->symbol) {
        size_lay_out_type(pass->s, node->symbol);
        heaped(node->symbol);
        vtable_make(pass->s, node->symbol);
    } else if ((node->kind == AST_SUB || node->kind == AST_FUNCTION) && node->symbol) {
        lay_out_frame(pass->s, node->symbol);
    }
    return true;
}

/**
 * Lays out a checked program, or a line typed at READY.: its TYPEs, its
 * procedures' frames, and the values of the global variables (those of
 * the lines before too, which are on the same list).
 *
 * @param s        the analysis
 * @param program  the program's statements
 */
void layout(semantic_t *s, ast_node_t *program) {
    layout_pass_t pass = { .base = { .enter = enter }, .s = s };
    ast_walk(&pass.base, program);
    for (symbol_t *v = s->symbols->slotted; v; v = v->slotted) {
        lay_out_value(s, v);
    }
}
