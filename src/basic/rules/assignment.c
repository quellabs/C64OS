/*
 * The rules for statements that start with a name: an assignment
 * ("x = 5", "a(i) += 1", "room.exits(2) = 7") or a call of one's own SUB ("box 10, 10" or
 * "box(10, 10)"); and FUNCTION = value, which sets a FUNCTION's result.
 */
#include "basic/rules/rules.h"

/**
 * Whether a token is "=" or a compound assignment such as "+=".
 *
 * @param type  the token
 * @return      true if it is
 */
static bool is_assignment(token_type_t type) {
    switch (type) {
    case TOK_EQUAL:
    case TOK_PLUS_ASSIGN:
    case TOK_MINUS_ASSIGN:
    case TOK_STAR_ASSIGN:
    case TOK_SLASH_ASSIGN:
    case TOK_BACKSLASH_ASSIGN:
    case TOK_CARET_ASSIGN:
    case TOK_AMPERSAND_ASSIGN:
        return true;
    default:
        return false;
    }
}

/**
 * Reads the rest of an assignment, after its target.
 *
 * @param p       the parser
 * @param target  the NAME or MEMBER assigned to
 * @return        its ASSIGN node
 */
static ast_node_t *assignment(parser_t *p, ast_node_t *target) {
    token_t     op   = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_ASSIGN, target->line);
    node->op         = op.type;
    node->a          = target;
    node->b          = rule_expression(p);
    return node;
}

/**
 * Reads an assignment to a field: the fields after the record, then the
 * rest.
 *
 * @param p       the parser
 * @param record  the NAME the first field belongs to
 * @return        its ASSIGN node
 */
static ast_node_t *field_assignment(parser_t *p, ast_node_t *record) {
    ast_node_t *target = rule_members(p, record);
    if (!is_assignment(lexer_peek(&p->lx).type)) {
        parser_unexpected(p);
    }
    return assignment(p, target);
}

/**
 * Reads a statement that starts with a name, or with ".field" inside a
 * WITH block.
 *
 * @param p  the parser
 * @return   its ASSIGN or CALL node
 */
ast_node_t *rule_assignment(parser_t *p) {
    if (lexer_peek(&p->lx).type == TOK_DOT) {
        return field_assignment(p, rule_with_record(p));
    }
    ast_node_t   *name  = parser_name(p, AST_NAME);
    lexer_state_t after = lexer_save(&p->lx);

    /* With fields it is an assignment to one; with "(...)" it is an array
     * element if "=" follows ... */
    name->a = rule_arguments(p, &name->flags);
    if (lexer_peek(&p->lx).type == TOK_DOT) {
        return field_assignment(p, name);
    }
    if (is_assignment(lexer_peek(&p->lx).type)) {
        return assignment(p, name);
    }

    /* ... else a SUB call: "box(1, 2)" if the parentheses hold all the
     * arguments, else "box (1 + 2) * 3, 4", read again as plain arguments. */
    ast_node_t *call = parser_node(p, AST_CALL, name->line);
    call->text       = name->text;
    call->length     = name->length;
    if ((name->flags & AST_PARENS) && parser_at_statement_end(p)) {
        call->a     = name->a;
        call->flags = AST_PARENS;
        return call;
    }
    lexer_restore(&p->lx, after);
    call->a = rule_expression_list(p);
    return call;
}

/**
 * Reads FUNCTION = value.
 *
 * @param p  the parser
 * @return   its RESULT node
 */
ast_node_t *rule_result(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    lexer_match(&p->lx, TOK_EQUAL);

    ast_node_t *node = parser_node(p, AST_RESULT, t.line);
    node->a          = rule_expression(p);
    return node;
}
