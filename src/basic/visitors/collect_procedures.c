/*
 * The collect_procedures pass: enters every SUB and FUNCTION in the main
 * program's scope before anything else is resolved, since a program may
 * call them before (above) where they are written (docs/basic.md, "SUBs
 * and FUNCTIONs": "there is no DECLARE"). A name used twice is a
 * DUPLICATED DEFINITION.
 *
 * A member procedure's definition, SUB Type.name, is not entered: it is
 * found among the TYPE's (collect_types), by its name and parameters, and
 * becomes that one's body. DECLARATION OUTSIDE THE ORIGINAL NAMESPACE OR
 * CLASS if the TYPE declares none like it, DUPLICATED DEFINITION if it is
 * defined twice; EXPECTED END-OF-LINE, as fbc says, if there is no such
 * TYPE (the name stops at the ".").
 *
 * SUBs and FUNCTIONs stand only in the program itself (the parser sees to
 * that), so this pass needs no walk: the top-level list is all there is.
 */
#include "basic/visitors/visitors.h"

/**
 * Checks that a constructor or destructor is defined for a TYPE that
 * declares one (EXPECTED CLASS OR UDT IDENTIFIER, as FreeBASIC says, for
 * no TYPE or one that declares none).
 *
 * @param s     the analysis
 * @param node  the definition
 * @param type  the TYPE, or NULL if there is no such TYPE
 */
static void expect_special(semantic_t *s, const ast_node_t *node, const symbol_t *type) {
    if (!(node->flags & (AST_CONSTRUCTOR | AST_DESTRUCTOR))) {
        return;
    }
    if (!type || ((node->flags & AST_CONSTRUCTOR) && !type->constructors)
        || ((node->flags & AST_DESTRUCTOR) && !type->destructor)) {
        semantic_raise(s, BASIC_ERR_EXPECTED_CLASS_IDENTIFIER, node->line);
    }
}

/**
 * Finds the member procedure a definition (SUB Type.name) is the body of.
 *
 * @param s     the analysis
 * @param node  the SUB or FUNCTION, its TYPE's name in d
 */
static void add_member(semantic_t *s, ast_node_t *node) {
    const ast_node_t *name = node->d;
    const symbol_t   *type = symbols_find(s->symbols->main.symbols, name->text, name->length);
    if (type && type->kind != SYM_TYPE) {
        type = NULL;
    }
    expect_special(s, node, type);
    if (!type || !type->node->a) {
        semantic_raise(s, BASIC_ERR_EXPECTED_END_OF_LINE, node->line);
    }

    /* The one of that name, kind, parameters and result type; for a
     * constructor or destructor, the one with those parameters. */
    symbol_kind_t kind    = node->kind == AST_SUB ? SYM_SUB : SYM_FUNCTION;
    bool          special = node->flags & (AST_CONSTRUCTOR | AST_DESTRUCTOR);
    symbol_t     *list    = (node->flags & AST_CONSTRUCTOR)  ? type->constructors
                            : (node->flags & AST_DESTRUCTOR) ? type->destructor
                                                             : type->methods;
    for (symbol_t *m = list; m; m = m->next) {
        if (m->kind != kind || (!special && !symbols_named(m, node->text, node->length))
            || !semantic_same_parameters(s, m->node->a, node->a) || m->declared != node->op
            || (!special && m->record != semantic_record(s, node))) {
            continue;
        }
        if (m->node->kind != AST_DECLARE) {
            semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, node->line);
        }
        m->node      = node;
        node->symbol = m;
        return;
    }
    semantic_raise(s, BASIC_ERR_DECLARATION_OUTSIDE_CLASS, node->line);
}

/**
 * Runs the pass.
 *
 * @param s        the analysis
 * @param program  the program's statements
 */
void collect_procedures(semantic_t *s, ast_node_t *program) {
    for (ast_node_t *node = program; node; node = node->next) {
        if (node->kind != AST_SUB && node->kind != AST_FUNCTION) {
            continue;
        }
        if (node->d) {
            add_member(s, node);
            continue;
        }
        if (symbols_find(s->symbols->main.symbols, node->text, node->length)) {
            semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, node->line);
        }

        /* The symbol keeps the node, for its parameters and labels. */
        symbol_kind_t kind = node->kind == AST_SUB ? SYM_SUB : SYM_FUNCTION;
        symbol_t     *sym  = symbols_add(s->symbols->arena, &s->symbols->main.symbols, node, kind);
        sym->node          = node;
        sym->parameters    = ast_list_count(node->a);
        sym->declared      = node->op;
        sym->type          = kind == SYM_FUNCTION ? semantic_keyword_type(node->op) : TYPE_NONE;
        sym->record        = semantic_record(s, node);
        node->symbol       = sym;
    }
}
