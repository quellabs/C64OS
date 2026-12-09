/*
 * Tables of virtual procedures, as fbc makes them (symb-comp.bas,
 * hBuildVtable; symb-proc.bas, symbAddProcInternal): every TYPE with RTTI
 * has one, which its records point to. A member procedure written
 * VIRTUAL or ABSTRACT that overrides nothing gets the next slot, after
 * those of its TYPE's base, in the order the TYPE declares them (its
 * destructor, and a PROPERTY's getter and setter each, among them); one
 * that overrides one takes that one's slot, whether written VIRTUAL or
 * not. The table holds in each slot the procedure of the TYPE, or of the
 * nearest base that has one, that the slot's call runs: as @ gives it,
 * so that a program may call through it; 0 for an ABSTRACT one.
 *
 * PROCPTR(Type.name, VIRTUAL) gives a slot, from 0; the table's first two
 * words come before slot 0, as in fbc.
 */
#include "basic/visitors/visitors.h"

/**
 * Numbers the slots of a TYPE's member procedures, its base's first:
 * notes each member procedure's (vslot), and the TYPE's count.
 *
 * @param type  the TYPE
 */
static void number_slots(symbol_t *type) {
    uint32_t count = 0;
    if (type->base) {
        number_slots((symbol_t *)type->base);
        count = type->base->vslot;
    }
    for (const ast_node_t *decl = type->node->b; decl; decl = decl->next) {
        symbol_t *m = decl->symbol;
        if (!m || (m->flags & SYM_CONSTRUCTOR)) {
            continue;
        }
        if (m->overrides) {
            m->vslot = m->overrides->vslot;
        } else if (m->flags & SYM_VIRTUAL) {
            m->vslot = ++count;
        }
    }
    type->vslot = count;
}

/**
 * The slot PROCPTR(Type.name, VIRTUAL) gives: the member procedure's in
 * its TYPE's table, from 0; -1 for one not written VIRTUAL or ABSTRACT,
 * or no member procedure, as fbc gives it (an override not written
 * VIRTUAL has a slot, but fbc does not count it as VIRTUAL).
 *
 * @param proc  the procedure
 * @return      the slot, or -1
 */
int64_t vtable_slot(const symbol_t *proc) {
    if (!proc->owner || !(proc->flags & SYM_VIRTUAL)) {
        return -1;
    }
    number_slots((symbol_t *)proc->owner);
    return (int64_t)proc->vslot - 1;
}

/**
 * Checks that the member procedures a TYPE's table holds are defined, as
 * fbc's linker does: one declared VIRTUAL but never written is UNDEFINED
 * REFERENCE where it is declared, called or not. Each gets the pointer to
 * it that the table holds (pointer_to_procedure).
 *
 * @param s     the analysis
 * @param list  a TYPE's member procedures, or its destructor
 */
static void slot_procedures(semantic_t *s, symbol_t *list) {
    for (symbol_t *m = list; m; m = m->next) {
        if (!m->vslot || (m->flags & SYM_ABSTRACT)) {
            continue;
        }
        if (m->node->kind == AST_DECLARE) {
            semantic_raise(s, BASIC_ERR_UNDEFINED_REFERENCE, m->line);
        }
        pointer_to_procedure(s, m);
    }
}

/**
 * Gives a TYPE with RTTI its table of virtual procedures, once: its slots
 * numbered, the procedures in them checked, and the variable that holds
 * it (symbols_give_table), its base's first.
 *
 * @param s     the analysis
 * @param type  the TYPE
 */
void vtable_make(semantic_t *s, symbol_t *type) {
    if (!(type->flags & SYM_RTTI) || type->table) {
        return;
    }
    if (type->base) {
        vtable_make(s, (symbol_t *)type->base);
    }
    number_slots(type);
    slot_procedures(s, type->methods);
    slot_procedures(s, type->destructor);
    symbols_give_table(s->symbols, type);
}
