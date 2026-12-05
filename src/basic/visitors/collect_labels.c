/*
 * The collect_labels pass: notes every label, so that GOTO and RESTORE can
 * jump forwards as well as back. Each SUB and FUNCTION has labels of its
 * own, the main program has the rest (docs/basic.md, "Control flow": GOTO
 * goes to a label "in the same SUB, FUNCTION or main program"). A label
 * used twice in one of them is a DUPLICATED DEFINITION.
 */
#include "basic/visitors/visitors.h"

typedef struct {
    ast_visitor_t base;
    semantic_t   *s;
    symbol_t    **labels; /* the list labels go to: a procedure's, or the main program's */
} labels_t;

/**
 * Notes a label, and which list labels go to as procedures start.
 *
 * @param v     the pass
 * @param node  the node
 * @return      true: go on into its operands
 */
static bool enter(ast_visitor_t *v, ast_node_t *node) {
    labels_t *l = (labels_t *)v;
    if (node->kind == AST_SUB || node->kind == AST_FUNCTION) {
        l->labels = &node->symbol->labels;
    } else if (node->kind == AST_LABEL) {
        if (symbols_find(*l->labels, node->text, node->length)) {
            semantic_raise(l->s, BASIC_ERR_DUPLICATED_DEFINITION, node->line);
        }
        semantic_expect_free_name(l->s, node, SEMANTIC_NAME_OTHER);
        node->symbol       = symbols_add(l->s->arena, l->labels, node, SYM_LABEL);
        node->symbol->node = node;
    }
    return true;
}

/**
 * Goes back to the main program's labels as a procedure ends.
 *
 * @param v     the pass
 * @param node  the node
 */
static void leave(ast_visitor_t *v, const ast_node_t *node) {
    labels_t *l = (labels_t *)v;
    if (node->kind == AST_SUB || node->kind == AST_FUNCTION) {
        l->labels = &l->s->labels;
    }
}

/**
 * Runs the pass.
 *
 * @param s        the analysis
 * @param program  the program's statements
 */
void collect_labels(semantic_t *s, ast_node_t *program) {
    labels_t l = {
        { enter, leave, NULL, NULL },
        s, &s->labels
    };
    ast_walk(&l.base, program);
}
