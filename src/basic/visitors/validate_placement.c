/*
 * The validate_placement pass: statements that may stand only in certain
 * places. Each is a ?SYNTAX ERROR elsewhere, as for anything FreeBASIC
 * would not take (docs/basic.md, "Known differences from FreeBASIC"):
 *   - EXIT and CONTINUE FOR, DO or WHILE inside such a loop; EXIT SUB and
 *     EXIT FUNCTION inside one;
 *   - RETURN inside a SUB (without a value) or a FUNCTION (with one), and
 *     FUNCTION = value inside a FUNCTION;
 *   - DIM SHARED only in the main program, outside any block;
 *   - OPEN only FOR INPUT, while drives are read-only.
 */
#include "basic/visitors/visitors.h"

typedef struct {
    ast_visitor_t base;
    semantic_t   *s;
    token_type_t  procedure; /* TOK_SUB, TOK_FUNCTION, or TOK_NONE in the main program */
    uint32_t      fors, dos, whiles;
    uint32_t      blocks; /* blocks open, procedures' bodies included */
} placement_t;

/**
 * The count of open loops of a kind.
 *
 * @param pl    the pass
 * @param kind  TOK_FOR, TOK_DO or TOK_WHILE
 * @return      the count, to read or change
 */
static uint32_t *loops(placement_t *pl, token_type_t kind) {
    return kind == TOK_FOR ? &pl->fors : kind == TOK_DO ? &pl->dos : &pl->whiles;
}

/**
 * The keyword of a loop node's kind.
 *
 * @param kind  AST_FOR, AST_DO or AST_WHILE
 * @return      TOK_FOR, TOK_DO or TOK_WHILE
 */
static token_type_t loop_keyword(ast_kind_t kind) {
    return kind == AST_FOR ? TOK_FOR : kind == AST_DO ? TOK_DO : TOK_WHILE;
}

/**
 * Checks EXIT or CONTINUE: the block it leaves must be open around it.
 *
 * @param pl    the pass
 * @param node  the EXIT or CONTINUE
 */
static void check_jump(placement_t *pl, const ast_node_t *node) {
    bool ok;
    if (node->op == TOK_SUB || node->op == TOK_FUNCTION) {
        ok = pl->procedure == node->op;
    } else {
        ok = *loops(pl, node->op) > 0;
    }
    if (!ok) {
        semantic_raise(pl->s, BASIC_ERR_SYNTAX, node->line);
    }
}

/**
 * Checks RETURN and FUNCTION = value.
 *
 * @param pl    the pass
 * @param node  the RETURN or RESULT
 */
static void check_return(placement_t *pl, const ast_node_t *node) {
    bool ok;
    if (node->kind == AST_RESULT) {
        ok = pl->procedure == TOK_FUNCTION;
    } else {
        ok = (pl->procedure == TOK_SUB && !node->a) || (pl->procedure == TOK_FUNCTION && node->a);
    }
    if (!ok) {
        semantic_raise(pl->s, BASIC_ERR_SYNTAX, node->line);
    }
}

/**
 * Notes blocks and procedures opening, and checks the statements that
 * depend on them.
 *
 * @param v     the pass
 * @param node  the node
 * @return      true: go on into its operands
 */
static bool enter(ast_visitor_t *v, ast_node_t *node) {
    placement_t *pl = (placement_t *)v;
    switch (node->kind) {
    case AST_SUB:
    case AST_FUNCTION:
        pl->procedure = node->kind == AST_SUB ? TOK_SUB : TOK_FUNCTION;
        break;
    case AST_FOR:
    case AST_DO:
    case AST_WHILE:
        (*loops(pl, loop_keyword(node->kind)))++;
        break;
    case AST_EXIT:
    case AST_CONTINUE:
        check_jump(pl, node);
        break;
    case AST_RETURN:
    case AST_RESULT:
        check_return(pl, node);
        break;
    case AST_DIM:
        if ((node->flags & AST_SHARED) && pl->blocks > 0) {
            semantic_raise(pl->s, BASIC_ERR_SYNTAX, node->line);
        }
        break;
    case AST_OPEN:
        if (node->op != TOK_INPUT) {
            semantic_raise(pl->s, BASIC_ERR_SYNTAX, node->line);
        }
        break;
    default:
        break;
    }
    return true;
}

/**
 * Notes blocks and procedures closing.
 *
 * @param v     the pass
 * @param node  the node
 */
static void leave(ast_visitor_t *v, const ast_node_t *node) {
    placement_t *pl = (placement_t *)v;
    switch (node->kind) {
    case AST_SUB:
    case AST_FUNCTION:
        pl->procedure = TOK_NONE;
        break;
    case AST_FOR:
    case AST_DO:
    case AST_WHILE:
        (*loops(pl, loop_keyword(node->kind)))--;
        break;
    default:
        break;
    }
}

/**
 * Counts a block opening.
 *
 * @param v      the pass
 * @param owner  the statement it belongs to
 * @param list   its statements
 */
static void enter_block(ast_visitor_t *v, const ast_node_t *owner, ast_node_t *list) {
    (void)list;
    (void)owner;
    ((placement_t *)v)->blocks++;
}

/**
 * Counts a block closing.
 *
 * @param v      the pass
 * @param owner  the statement it belongs to
 * @param list   its statements
 */
static void leave_block(ast_visitor_t *v, const ast_node_t *owner, ast_node_t *list) {
    (void)list;
    (void)owner;
    ((placement_t *)v)->blocks--;
}

/**
 * Runs the pass.
 *
 * @param s        the analysis
 * @param program  the program's statements
 */
void validate_placement(semantic_t *s, ast_node_t *program) {
    placement_t pl = {
        { enter, leave, enter_block, leave_block },
        s, TOK_NONE, 0, 0, 0, 0
    };
    ast_walk(&pl.base, program);
}
