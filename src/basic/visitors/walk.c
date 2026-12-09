/*
 * The walk the visitors share (visitors.h): every node of a list, its
 * operands and its blocks, in source order.
 */
#include "basic/visitors/visitors.h"

/**
 * Walks a block of statements, with the visitor's block hooks around it.
 *
 * @param v      the visitor
 * @param owner  the statement the block belongs to
 * @param list   the block's statements
 */
static void walk_block(ast_visitor_t *v, const ast_node_t *owner, ast_node_t *list) {
    if (v->enter_block) {
        v->enter_block(v, owner, list);
    }
    ast_walk(v, list);
    if (v->leave_block) {
        v->leave_block(v, owner, list);
    }
}

/**
 * Whether a kind of node has a body: a block of statements (or of CASEs),
 * which may be empty.
 *
 * @param kind  the kind
 * @return      true if it has
 */
static bool has_body(ast_kind_t kind) {
    switch (kind) {
    case AST_IF:
    case AST_FOR:
    case AST_DO:
    case AST_WHILE:
    case AST_WITH:
    case AST_SCOPE:
    case AST_SELECT:
    case AST_CASE:
    case AST_SUB:
    case AST_FUNCTION:
    case AST_NAMESPACE:
        return true;
    default:
        return false;
    }
}

/**
 * Whether a kind of node keeps in its body the image it draws on (an
 * operand, written before the others): PSET, LINE, CIRCLE, PAINT, DRAW.
 *
 * @param kind  the kind
 * @return      true if it does
 */
static bool draws_on_image(ast_kind_t kind) {
    return kind == AST_PSET || kind == AST_LINE || kind == AST_CIRCLE || kind == AST_PAINT
           || kind == AST_DRAW;
}

/**
 * Walks one node: enter, its operands (the image a drawing statement's
 * body holds, a, b, c, d), its blocks (the body, and an IF's ELSE part in
 * b), then leave.
 *
 * @param v     the visitor
 * @param node  the node
 */
static void walk_node(ast_visitor_t *v, ast_node_t *node) {
    bool operands = v->enter ? v->enter(v, node) : true;

    /* An IF's b is a block of statements, not an operand. */
    bool if_node = node->kind == AST_IF;
    if (operands) {
        if (draws_on_image(node->kind)) {
            ast_walk(v, node->body);
        }
        ast_walk(v, node->a);
        if (!if_node) {
            ast_walk(v, node->b);
        }
        ast_walk(v, node->c);
        ast_walk(v, node->d);
    }

    /* Blocks are walked even when the operands are not. */
    if (has_body(node->kind)) {
        walk_block(v, node, node->body);
    }
    if (if_node && node->b) {
        walk_block(v, node, node->b);
    }

    if (v->leave) {
        v->leave(v, node);
    }
}

/**
 * Walks a list of nodes, in order.
 *
 * @param v     the visitor
 * @param list  the first node; NULL for an empty list
 */
void ast_walk(ast_visitor_t *v, ast_node_t *list) {
    for (ast_node_t *node = list; node; node = node->next) {
        walk_node(v, node);
    }
}
