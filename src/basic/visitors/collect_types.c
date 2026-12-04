/*
 * The collect_types pass: enters every TYPE ... END TYPE, with its fields,
 * in the main program's scope before anything else is resolved, so a TYPE
 * may be used above where it is written: in a SUB's parameters and a
 * FUNCTION's result as anywhere else (docs/basic.md, "Records").
 *
 * Errors: DUPLICATED DEFINITION for a name used twice, or a field twice in
 * one TYPE; UNDEFINED TYPE for a field whose type is no TYPE; RECURSIVE
 * TYPE NOT ALLOWED for a TYPE that holds itself, through its fields or
 * theirs, as it would never end (FreeBASIC's rule).
 *
 * TYPEs stand only in the program itself (the parser sees to that), so
 * this pass needs no walk. The bounds of array fields are resolved later,
 * where the TYPE stands (resolve_symbols), as they may name CONSTs.
 */
#include "basic/visitors/visitors.h"

/**
 * Enters a TYPE in the main program's scope.
 *
 * @param s     the analysis
 * @param node  the TYPE
 */
static void add_type(semantic_t *s, ast_node_t *node) {
    if (symbols_find(s->symbols->main.symbols, node->text, node->length)) {
        semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, node->line);
    }
    symbol_t *sym = symbols_add(s->symbols->arena, &s->symbols->main.symbols, node, SYM_TYPE);
    sym->node     = node;
    sym->record   = sym; /* what a record made on the spot is a record of */
    node->symbol  = sym;
}

/**
 * Enters a TYPE's fields in its list, each with its place in a record.
 *
 * @param s     the analysis
 * @param type  the TYPE's symbol
 */
static void add_fields(semantic_t *s, symbol_t *type) {
    for (ast_node_t *decl = type->node->a; decl; decl = decl->next) {
        if (symbols_find(type->fields, decl->text, decl->length)) {
            semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, decl->line);
        }

        bool      array = decl->flags & AST_ARRAY;
        symbol_t *field =
            symbols_add(s->symbols->arena, &type->fields, decl, array ? SYM_ARRAY : SYM_VARIABLE);
        field->type       = semantic_keyword_type(decl->op);
        field->declared   = decl->op;
        field->record     = semantic_record(s, decl);
        field->dimensions = ast_list_count(decl->a);
        field->flags      = (array && !decl->a->b) ? SYM_DYNAMIC : 0;
        field->slot       = type->frame++;
        field->node       = decl;
        decl->symbol      = field;
    }
}

/**
 * Whether a TYPE holds another, in its fields or in theirs.
 *
 * @param type   the TYPE
 * @param inner  the other TYPE
 * @param depth  how many TYPEs deep to look: as many as there are, as a
 *               chain of fields that does not come back to inner is never
 *               longer
 * @return       true if it does
 */
static bool holds(const symbol_t *type, const symbol_t *inner, uint32_t depth) {
    if (depth == 0) {
        return false;
    }
    for (const symbol_t *f = type->fields; f; f = f->next) {
        if (f->record == inner || (f->record && holds(f->record, inner, depth - 1))) {
            return true;
        }
    }
    return false;
}

/**
 * Runs the pass: first every TYPE's name, so fields may name TYPEs written
 * below them, then the fields, then the check that no TYPE holds itself.
 *
 * @param s        the analysis
 * @param program  the program's statements
 */
void collect_types(semantic_t *s, ast_node_t *program) {
    uint32_t count = 0;
    for (ast_node_t *node = program; node; node = node->next) {
        if (node->kind == AST_TYPE) {
            add_type(s, node);
            count++;
        }
    }

    for (const ast_node_t *node = program; node; node = node->next) {
        if (node->kind == AST_TYPE) {
            add_fields(s, node->symbol);
        }
    }
    for (const ast_node_t *node = program; node; node = node->next) {
        if (node->kind == AST_TYPE && holds(node->symbol, node->symbol, count)) {
            semantic_raise(s, BASIC_ERR_RECURSIVE_TYPE, node->line);
        }
    }
}
