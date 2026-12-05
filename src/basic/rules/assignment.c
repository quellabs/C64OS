/*
 * The rules for statements that start with a name: an assignment
 * ("x = 5", "a(i) += 1", "room.exits(2) = 7") or a call of one's own SUB
 * ("box 10, 10" or "box(10, 10)", "r.show 1" for a member procedure); and
 * FUNCTION = value, which sets a FUNCTION's result (PROPERTY = value, a
 * PROPERTY's).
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
 * Reads the rest of a member procedure's call as a statement: "r.box(1,
 * 2)" if the parentheses hold all the arguments, else "r.box (1 + 2) * 3,
 * 4", read again from before them as plain arguments.
 *
 * @param p       the parser
 * @param member  the MEMBER that names the procedure
 * @param before  where its arguments start
 * @return        its CALL node, the MEMBER in b
 */
static ast_node_t *member_call(parser_t *p, ast_node_t *member, lexer_state_t before) {
    ast_node_t *call = parser_node(p, AST_CALL, member->line);
    call->text       = member->text;
    call->length     = member->length;
    call->b          = member;
    if (!((member->flags & AST_PARENS) && parser_at_statement_end(p))) {
        lexer_restore(&p->lx, before);
        member->a = rule_expression_list(p);
    } else {
        call->flags = AST_PARENS;
    }
    call->a   = member->a;
    member->a = NULL;
    member->flags &= ~(uint32_t)AST_PARENS;
    return call;
}

/**
 * Reads a statement that goes on with fields after a record: an
 * assignment to a field, or a call of a member procedure.
 *
 * @param p       the parser
 * @param record  the NAME the first field belongs to
 * @return        its ASSIGN or CALL node
 */
static ast_node_t *field_statement(parser_t *p, ast_node_t *record) {
    lexer_state_t before = lexer_save(&p->lx);
    ast_node_t   *target = rule_members_at(p, record, &before);
    if (is_assignment(lexer_peek(&p->lx).type)) {
        return assignment(p, target);
    }
    if (target->kind != AST_MEMBER) {
        parser_unexpected(p);
    }
    return member_call(p, target, before);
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
        return field_statement(p, rule_with_record(p));
    }
    ast_node_t   *name  = rule_reference(p);
    lexer_state_t after = lexer_save(&p->lx);

    /* With fields it is an assignment to one or a member procedure's call;
     * with "(...)" it is an array element if "=" follows ... */
    name->a = rule_arguments(p, &name->flags);
    if (lexer_peek(&p->lx).type == TOK_DOT) {
        return field_statement(p, name);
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
 * Reads FUNCTION = value, or PROPERTY = value.
 *
 * @param p  the parser
 * @return   its RESULT node
 */
ast_node_t *rule_result(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    lexer_match(&p->lx, TOK_EQUAL);

    ast_node_t *node = parser_node(p, AST_RESULT, t.line);
    node->op         = t.type;
    node->a          = rule_expression(p);
    return node;
}
