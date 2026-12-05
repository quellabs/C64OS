/*
 * The validate_jumps pass: a GOTO may go to a label in its own block or in
 * a block around it, never into a block it is not in (docs/basic.md,
 * "Control flow"). Jumping into a FOR loop's body, say, would skip the
 * FOR that sets the loop up, so there would be no loop for NEXT to go on
 * with. Such a GOTO is a ?SYNTAX ERROR before the program runs.
 *
 * Every label stands directly in a list of statements, so the pass keeps
 * the lists of the blocks open around each statement, and looks for the
 * GOTO's label in them.
 */
#include "basic/visitors/visitors.h"

/* A block open around the statement being looked at. */
typedef struct open_block open_block_t;

struct open_block {
    const ast_node_t *list;
    open_block_t     *outer;
};

typedef struct {
    ast_visitor_t base;
    semantic_t   *s;
    open_block_t *open; /* the innermost block */
} jumps_t;

/**
 * Whether a list of statements holds a node.
 *
 * @param list  the list
 * @param node  the node
 * @return      true if it does
 */
static bool holds(const ast_node_t *list, const ast_node_t *node) {
    for (; list; list = list->next) {
        if (list == node) {
            return true;
        }
    }
    return false;
}

/**
 * Checks a GOTO: its label must be in one of the blocks open around it.
 *
 * @param v     the pass
 * @param node  the node
 * @return      true: go on into its operands
 */
static bool enter(ast_visitor_t *v, ast_node_t *node) {
    const jumps_t *j = (const jumps_t *)v;
    if (node->kind != AST_GOTO || !node->symbol) {
        return true; /* a GOTO to no label has its error deferred (resolve_labels) */
    }

    for (const open_block_t *b = j->open; b; b = b->outer) {
        if (holds(b->list, node->symbol->node)) {
            return true;
        }
    }
    semantic_raise(j->s, BASIC_ERR_SYNTAX, node->line);
}

/**
 * Notes a block opening.
 *
 * @param v      the pass
 * @param owner  the statement the block belongs to
 * @param list   its statements
 */
static void enter_block(ast_visitor_t *v, const ast_node_t *owner, ast_node_t *list) {
    jumps_t      *j = (jumps_t *)v;
    open_block_t *b = ast_alloc(j->s->arena, sizeof(open_block_t), owner->line);
    b->list         = list;
    b->outer        = j->open;
    j->open         = b;
}

/**
 * Notes a block closing.
 *
 * @param v      the pass
 * @param owner  the statement the block belongs to
 * @param list   its statements
 */
static void leave_block(ast_visitor_t *v, const ast_node_t *owner, ast_node_t *list) {
    (void)owner;
    (void)list;
    jumps_t *j = (jumps_t *)v;
    j->open    = j->open->outer;
}

/**
 * Runs the pass.
 *
 * @param s        the analysis
 * @param program  the program's statements
 */
void validate_jumps(semantic_t *s, ast_node_t *program) {
    open_block_t main = { program, NULL };
    jumps_t      j    = {
        { enter, NULL, enter_block, leave_block },
        s, &main
    };
    ast_walk(&j.base, program);
}
