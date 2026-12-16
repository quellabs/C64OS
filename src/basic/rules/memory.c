/*
 * PEEK and POKE with a type, as FreeBASIC has them: PEEK(ULONG, a) reads
 * a ULONG at a, POKE ULONG, a, v writes one. fbc makes them
 * *CAST(ULONG PTR, a), and so does this rule: the DEREF it makes is
 * marked AST_PEEKED, so it may also reach screen memory, as PEEK and POKE
 * without a type do (pointer_place).
 */
#include "basic/rules/rules.h"

/**
 * Whether a type is next: a type's keyword, TYPEOF, ANY PTR, or the name
 * of a TYPE read so far (a variable's name is an address), which PEEK's
 * or POKE's first value is then.
 *
 * @param p  the parser
 * @return   true if one is
 */
static bool type_follows(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (t.type == TOK_ANY) {
        return lexer_lookahead(&p->lx) == TOK_PTR || lexer_lookahead(&p->lx) == TOK_POINTER;
    }
    if (t.type == TOK_TYPEOF || rule_is_type_keyword(t.type)) {
        return true;
    }

    /* A name is a type only if a TYPE (or an alias of one) has it. */
    ast_node_t name = { .kind = AST_NAME };
    name.text       = p->lx.source + t.offset;
    name.length     = t.length;
    return rule_is_type_name(t.type) && parser_find_type(p, &name) != NULL;
}

/**
 * Reads "type, address" and makes what fbc makes of it: *CAST(type PTR,
 * address), marked AST_PEEKED.
 *
 * @param p     the parser, at the type
 * @param line  the line of PEEK or POKE
 * @return      the DEREF
 */
static ast_node_t *typed_address(parser_t *p, uint32_t line) {
    ast_node_t *pointee = parser_node(p, AST_POINTEE, line);
    rule_typed(p, pointee);
    lexer_match(&p->lx, TOK_COMMA);

    /* The address, cast to a pointer to the type, then what it points to. */
    ast_node_t *cast  = parser_node(p, AST_CONVERT, line);
    cast->op          = TOK_PTR;
    cast->c           = pointee;
    cast->a           = rule_expression(p);
    ast_node_t *deref = parser_node(p, AST_DEREF, line);
    deref->op         = TOK_STAR;
    deref->a          = cast;
    deref->flags      = AST_PEEKED;
    return deref;
}

/**
 * Reads PEEK(type, address) if PEEK's first value is a type; PEEK(address)
 * is left to the built-in.
 *
 * @param p  the parser, at PEEK
 * @return   the DEREF, with any fields after it; NULL without a type
 */
ast_node_t *rule_peek(parser_t *p) {
    lexer_state_t at = lexer_save(&p->lx);
    token_t       t  = lexer_next(&p->lx);
    if (!lexer_optional_match(&p->lx, TOK_PAREN_OPEN, NULL) || !type_follows(p)) {
        lexer_restore(&p->lx, at);
        return NULL;
    }

    ast_node_t *deref = typed_address(p, t.line);
    lexer_match(&p->lx, TOK_PAREN_CLOSE);
    return rule_members(p, deref);
}

/**
 * Reads POKE type, address, value if POKE's first value is a type: the
 * assignment *CAST(type PTR, address) = value. POKE address, value is
 * left to the command.
 *
 * @param p  the parser, at POKE
 * @return   the ASSIGN; NULL without a type
 */
ast_node_t *rule_poke(parser_t *p) {
    lexer_state_t at = lexer_save(&p->lx);
    token_t       t  = lexer_next(&p->lx);
    if (!type_follows(p)) {
        lexer_restore(&p->lx, at);
        return NULL;
    }

    ast_node_t *node = parser_node(p, AST_ASSIGN, t.line);
    node->op         = TOK_EQUAL;
    node->a          = typed_address(p, t.line);
    lexer_match(&p->lx, TOK_COMMA);
    node->b = rule_expression(p);
    return node;
}
