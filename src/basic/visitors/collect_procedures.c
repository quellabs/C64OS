/*
 * The collect_procedures pass: enters every SUB and FUNCTION in the main
 * program's scope before anything else is resolved, since a program may
 * call them before (above) where they are written (docs/basic.md, "SUBs
 * and FUNCTIONs": "there is no DECLARE"). A name used twice is a
 * DUPLICATED DEFINITION.
 *
 * SUBs and FUNCTIONs stand only in the program itself (the parser sees to
 * that), so this pass needs no walk: the top-level list is all there is.
 */
#include "basic/visitors/visitors.h"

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
