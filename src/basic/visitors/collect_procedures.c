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
 * Finds the member procedure a definition (SUB Type.name) is the body of.
 *
 * @param s     the analysis
 * @param node  the SUB or FUNCTION, its TYPE's name in d
 */
static void add_member(semantic_t *s, ast_node_t *node) {
    const ast_node_t *name = node->d;
    const symbol_t   *type = symbols_find(s->symbols->main.symbols, name->text, name->length);
    if (!type || type->kind != SYM_TYPE || !type->node->a) {
        semantic_raise(s, BASIC_ERR_EXPECTED_END_OF_LINE, node->line);
    }

    /* The one of that name, kind, parameters and result type. */
    symbol_kind_t kind = node->kind == AST_SUB ? SYM_SUB : SYM_FUNCTION;
    for (symbol_t *m = type->methods; m; m = m->next) {
        if (m->kind != kind || !symbols_named(m, node->text, node->length)
            || !semantic_same_parameters(s, m->node->a, node->a) || m->declared != node->op
            || m->record != semantic_record(s, node)) {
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
