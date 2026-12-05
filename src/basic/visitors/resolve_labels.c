/*
 * The resolve_labels pass: finds the label each GOTO and RESTORE names,
 * and fbc's error for one it cannot go to. fbc checks a procedure's
 * labels at its END SUB or END FUNCTION, and the main program's at the
 * end of the source (ast-node-proc.bas, fb.bas), so these errors wait
 * (semantic_defer) until the analysis gets there:
 *
 * - In a procedure, a label it does not have is UNDEFINED LABEL, with no
 *   line (symbCheckLabels). One of the main program's above the GOTO is
 *   BRANCHING TO OTHER FUNCTIONS OR TO MODULE-LEVEL, on the GOTO's line
 *   (hCheckBranch): it is found but is not the procedure's.
 * - In the main program, a GOTO to a label it does not have is BRANCHING
 *   TO OTHER FUNCTIONS OR TO MODULE-LEVEL, on the GOTO's line: the name
 *   of a variable, a procedure or a run-time procedure (GOTO left) is no
 *   label.
 * - RESTORE's labels are the main program's; one it does not have is
 *   UNDEFINED LABEL, with no line, last of all.
 * - ON ERROR GOTO's and ON n GOTO's labels (GOTOs marked TOK_ON) are
 *   their procedure's; one it does not have is UNDEFINED LABEL, with no
 *   line, in the main program last of all.
 */
#include "basic/visitors/visitors.h"

#define AT_END UINT32_MAX /* the end of the source: after every line */

typedef struct {
    ast_visitor_t     base;
    semantic_t       *s;
    const ast_node_t *procedure; /* the SUB or FUNCTION being looked at, or NULL */
    uint32_t          undefined; /* the procedure's first GOTO to no label: UNDEFINED LABEL */
    uint32_t          outside;   /* its first to the main program's: on this line */
    uint32_t          branch;    /* the main program's first GOTO to no label: its line */
    bool              restore;   /* a RESTORE, or the main program's ON, to no label was found */
} labels_t;

/**
 * Finds a label among a list's that stands above a line.
 *
 * @param labels  the labels
 * @param node    the GOTO, with the label's name
 * @return        the label, or NULL
 */
static symbol_t *label_above(symbol_t *labels, const ast_node_t *node) {
    symbol_t *sym = symbols_find(labels, node->text, node->length);
    return sym && sym->node->line < node->line ? sym : NULL;
}

/**
 * Resolves a GOTO, noting fbc's error if it cannot go there.
 *
 * @param l     the pass
 * @param node  the GOTO
 */
static void resolve_goto(labels_t *l, ast_node_t *node) {
    symbol_t *own = l->procedure ? l->procedure->symbol->labels : l->s->labels;
    node->symbol  = symbols_find(own, node->text, node->length);
    if (node->symbol) {
        return;
    }
    if (node->op == TOK_ON) {
        l->undefined = l->undefined ? l->undefined : node->line;
        l->restore   = l->restore || !l->procedure;
        return;
    }

    /* Which error is fbc's depends on where the GOTO is. */
    if (!l->procedure) {
        l->branch = l->branch ? l->branch : node->line;
    } else if (label_above(l->s->labels, node)) {
        l->outside = l->outside ? l->outside : node->line;
    } else {
        l->undefined = l->undefined ? l->undefined : node->line;
    }
}

/**
 * Resolves a RESTORE: to a label of its procedure's or the main
 * program's.
 *
 * @param l     the pass
 * @param node  the RESTORE
 */
static void resolve_restore(labels_t *l, ast_node_t *node) {
    if (l->procedure) {
        node->symbol = symbols_find(l->procedure->symbol->labels, node->text, node->length);
    }
    if (!node->symbol) {
        node->symbol = symbols_find(l->s->labels, node->text, node->length);
    }
    l->restore = l->restore || !node->symbol;
}

/**
 * Starts a procedure's labels, and resolves GOTO and RESTORE.
 *
 * @param v     the pass
 * @param node  the node
 * @return      true: go on into its operands
 */
static bool enter(ast_visitor_t *v, ast_node_t *node) {
    labels_t *l = (labels_t *)v;
    if (node->kind == AST_SUB || node->kind == AST_FUNCTION) {
        l->procedure = node;
        l->undefined = 0;
        l->outside   = 0;
    } else if (node->kind == AST_GOTO && (node->length > 0 || node->op == TOK_ON)) {
        resolve_goto(l, node);
    } else if (node->kind == AST_RESTORE && node->length > 0) {
        resolve_restore(l, node);
    }
    return true;
}

/**
 * Ends a procedure: its label error, if any, waits for the statement
 * after its END (UNDEFINED LABEL before the branches, as fbc checks).
 *
 * @param v     the pass
 * @param node  the node
 */
static void leave(ast_visitor_t *v, const ast_node_t *node) {
    labels_t *l = (labels_t *)v;
    if (node->kind != AST_SUB && node->kind != AST_FUNCTION) {
        return;
    }

    uint32_t after = node->next ? node->next->line : AT_END - 1;
    if (l->undefined) {
        semantic_defer(l->s, BASIC_ERR_UNDEFINED_LABEL, 0, after);
    } else if (l->outside) {
        semantic_defer(l->s, BASIC_ERR_BRANCH_OUTSIDE_PROCEDURE, l->outside, after);
    }
    l->procedure = NULL;
}

/**
 * Runs the pass.
 *
 * @param s        the analysis
 * @param program  the program's statements
 */
void resolve_labels(semantic_t *s, ast_node_t *program) {
    labels_t l = {
        { enter, leave, NULL, NULL },
        s, NULL, 0, 0, 0, false
    };
    ast_walk(&l.base, program);

    /* The main program's labels are checked at the end of the source. */
    if (l.branch) {
        semantic_defer(s, BASIC_ERR_BRANCH_OUTSIDE_PROCEDURE, l.branch, AT_END);
    } else if (l.restore) {
        semantic_defer(s, BASIC_ERR_UNDEFINED_LABEL, 0, AT_END);
    }
}
