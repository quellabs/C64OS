/*
 * The collect_types pass: enters every TYPE ... END TYPE, with its fields,
 * in the main program's scope before anything else is resolved, so a TYPE
 * may be used above where it is written: in a SUB's parameters and a
 * FUNCTION's result as anywhere else (docs/basic.md, "Records").
 *
 * An alias, TYPE Score AS INTEGER, is another name for a type: wherever a
 * type is written with it, the tree gets what it stands for instead, so
 * the passes after this one never see it.
 *
 * A TYPE's member procedures (DECLARE SUB name) are entered with it, in a
 * list of their own; their definitions (SUB Type.name) are found later
 * (collect_procedures).
 *
 * Errors: DUPLICATED DEFINITION for a name used twice, a field twice in
 * one TYPE, a member procedure named as a field, or two of one name that
 * take the same arguments; UNDEFINED TYPE for a field or alias whose type is no TYPE;
 * RECURSIVE TYPE NOT ALLOWED for a TYPE that holds itself, through its
 * fields or theirs, as it would never end (FreeBASIC's rule), or an alias
 * that stands for itself.
 *
 * TYPEs stand only in the program itself (the parser sees to that). The
 * bounds of array fields are resolved later, where the TYPE stands
 * (resolve_symbols), as they may name CONSTs.
 */
#include "basic/visitors/visitors.h"

typedef struct {
    ast_visitor_t base;
    semantic_t   *s;
    uint32_t      count; /* how many TYPEs: no chain of aliases is longer */
} aliases_t;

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
 * Enters a TYPE's member procedures in its list. Several may have one
 * name if each takes other arguments (overloading).
 *
 * @param s     the analysis
 * @param type  the TYPE's symbol
 */
static void add_methods(semantic_t *s, symbol_t *type) {
    for (ast_node_t *decl = type->node->b; decl; decl = decl->next) {
        if (symbols_find(type->fields, decl->text, decl->length)) {
            semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, decl->line);
        }
        for (const symbol_t *m = type->methods; m; m = m->next) {
            if (symbols_named(m, decl->text, decl->length)
                && semantic_same_parameters(s, m->node->a, decl->a)) {
                semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, decl->line);
            }
        }

        /* The symbol keeps the DECLARE until the definition is found. */
        symbol_kind_t kind = decl->op == TOK_NONE ? SYM_SUB : SYM_FUNCTION;
        symbol_t     *m    = symbols_add(s->symbols->arena, &type->methods, decl, kind);
        m->node            = decl;
        m->parameters      = ast_list_count(decl->a);
        m->declared        = decl->op;
        m->type            = kind == SYM_FUNCTION ? semantic_keyword_type(decl->op) : TYPE_NONE;
        m->record          = semantic_record(s, decl);
        m->owner           = type;
        decl->symbol       = m;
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
 * What a type as written stands for: itself, unless it names an alias,
 * which is followed to a keyword or a TYPE with fields.
 *
 * @param a      the walk
 * @param typed  the DECL, FUNCTION, RECORD or alias TYPE with the type
 * @return       the node that has the type in the end
 */
static const ast_node_t *unalias(const aliases_t *a, const ast_node_t *typed) {
    for (uint32_t depth = 0; typed->op == TOK_IDENTIFIER; depth++) {
        const ast_node_t *name = typed->c;
        const symbol_t   *sym = symbols_find(a->s->symbols->main.symbols, name->text, name->length);
        if (!sym || sym->kind != SYM_TYPE || sym->node->a) {
            break; /* a TYPE with fields, or none (UNDEFINED TYPE, later) */
        }
        if (depth > a->count) {
            semantic_raise(a->s, BASIC_ERR_RECURSIVE_TYPE, sym->node->line);
        }
        typed = sym->node;
    }
    return typed;
}

/**
 * Gives a node that has a type what an alias in it stands for.
 *
 * @param v     the walk
 * @param node  the node
 * @return      true: go on into its operands
 */
static bool replace_alias(ast_visitor_t *v, ast_node_t *node) {
    if (node->kind == AST_DECL || node->kind == AST_FUNCTION || node->kind == AST_RECORD
        || node->kind == AST_DECLARE) {
        const ast_node_t *typed = unalias((aliases_t *)v, node);
        node->op                = typed->op;
        node->c                 = typed->c;
    }
    return true;
}

/**
 * Replaces the aliases everywhere a type is written, after checking that
 * each stands for a type.
 *
 * @param s        the analysis
 * @param program  the program's statements
 * @param count    how many TYPEs it has
 */
static void replace_aliases(semantic_t *s, ast_node_t *program, uint32_t count) {
    aliases_t a = {
        { replace_alias, NULL, NULL, NULL },
        s, count
    };
    for (const ast_node_t *node = program; node; node = node->next) {
        if (node->kind == AST_TYPE && !node->a) {
            semantic_record(s, unalias(&a, node));
        }
    }
    ast_walk(&a.base, program);
}

/**
 * Runs the pass: first every TYPE's name, so fields may name TYPEs written
 * below them, then the aliases, then the fields, then the check that no
 * TYPE holds itself.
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
    replace_aliases(s, program, count);

    for (const ast_node_t *node = program; node; node = node->next) {
        if (node->kind == AST_TYPE) {
            add_fields(s, node->symbol);
            add_methods(s, node->symbol);
        }
    }
    for (const ast_node_t *node = program; node; node = node->next) {
        if (node->kind == AST_TYPE && holds(node->symbol, node->symbol, count)) {
            semantic_raise(s, BASIC_ERR_RECURSIVE_TYPE, node->line);
        }
    }
}
