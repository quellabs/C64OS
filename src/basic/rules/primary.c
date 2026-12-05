/*
 * The primary rule: the operands of expressions. A number, a string, an
 * expression in parentheses, a name (a variable, an array element or a
 * call of one's own FUNCTION, all written alike), maybe followed by a
 * record's fields (rooms(i).exits(2)), or a built-in function (builtins.c
 * lists them).
 */
#include "basic/builtins.h"
#include "basic/rules/rules.h"

/**
 * Reads arguments in parentheses: "(a, b)", or "()" for none. When the
 * program is parsed again for an error (REPARSE), the "(" at the cut is
 * not taken: fbc ends the operand before it, and whatever is read next
 * says what was expected there. A list the cut leaves short of arguments
 * has the error the analysis gave for it (cut_short).
 *
 * @param p      the parser
 * @param flags  gets AST_PARENS added if there are parentheses
 * @return       the arguments, as a list; NULL if there are none or no
 *               parentheses follow
 */
ast_node_t *rule_arguments(parser_t *p, uint32_t *flags) {
    ast_list_t list;
    ast_list_init(&list);
    token_t t = lexer_peek(&p->lx);
    if (t.type == TOK_PAREN_OPEN && p->lx.source + t.offset == p->errors->cut) {
        return NULL;
    }
    if (!lexer_optional_match(&p->lx, TOK_PAREN_OPEN, NULL)) {
        return NULL;
    }
    *flags |= AST_PARENS;

    if (!lexer_optional_match(&p->lx, TOK_PAREN_CLOSE, NULL)) {
        do {
            ast_list_add(&list, rule_expression(p));
        } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
        t = lexer_peek(&p->lx);
        if (t.type != TOK_PAREN_CLOSE && p->errors->cut_short) {
            parser_raise(p, p->errors->cut_short, t.line);
        }
        lexer_match(&p->lx, TOK_PAREN_CLOSE);
    }
    return list.first;
}

/**
 * Reads the fields that follow a record: ".name" for each, with indexes
 * for an array field, as in rooms(i).spot.x or room.exits(2).
 *
 * @param p       the parser
 * @param record  the NAME the first field belongs to
 * @return        the last MEMBER, or the NAME if no field follows
 */
ast_node_t *rule_members(parser_t *p, ast_node_t *record) {
    return rule_members_at(p, record, NULL);
}

/**
 * Reads the fields that follow a record, as rule_members does, noting
 * where the last one's arguments start: for a member procedure's call as
 * a statement, "r.box (1 + 2) * 3, 4" is read again from there.
 *
 * @param p       the parser
 * @param record  the NAME the first field belongs to
 * @param before  gets where the last field's arguments start; may be NULL
 * @return        the last MEMBER, or the NAME if no field follows
 */
ast_node_t *rule_members_at(parser_t *p, ast_node_t *record, lexer_state_t *before) {
    while (lexer_optional_match(&p->lx, TOK_DOT, NULL)) {
        ast_node_t *member = parser_field_name(p, AST_MEMBER);
        if (before) {
            *before = lexer_save(&p->lx);
        }
        member->b = record;
        member->a = rule_arguments(p, &member->flags);
        record    = member;
    }
    return record;
}

/**
 * Reads a name a statement or an operand starts with: an identifier,
 * THIS, the record a member procedure was called for, or a keyword that
 * names one of its fields (parser_own_field).
 *
 * @param p  the parser
 * @return   its NAME
 */
ast_node_t *rule_reference(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (t.type != TOK_THIS && !parser_own_field(p, t)) {
        return parser_name(p, AST_NAME);
    }
    lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_NAME, t.line);
    node->text       = p->lx.source + t.offset;
    node->length     = t.length;
    return node;
}

/**
 * Makes the node for a literal: a number or a string.
 *
 * @param p  the parser
 * @param t  its token, already taken
 * @return   the node
 */
static ast_node_t *literal(parser_t *p, token_t t) {
    if (t.type == TOK_NUMBER) {
        ast_node_t *node = parser_node(p, AST_NUMBER, t.line);
        node->number     = t.number;
        node->text       = p->lx.source + t.offset; /* tells 1 from 1.0 */
        node->length     = t.length;
        return node;
    }

    ast_node_t *node = parser_node(p, AST_STRING, t.line);
    node->text       = p->lx.source + t.offset;
    node->length     = t.length;
    node->flags      = t.quotes ? AST_QUOTES : 0;
    return node;
}

/**
 * Reads the start of ".field" inside a WITH block: the "." stands for the
 * block's record, held in a variable without a name (rule_with).
 *
 * @param p  the parser
 * @return   a NAME of length 0, the fields to follow it
 */
ast_node_t *rule_with_record(parser_t *p) {
    token_t     dot  = lexer_peek(&p->lx);
    ast_node_t *node = parser_node(p, AST_NAME, dot.line);
    node->text       = p->lx.source + dot.offset;
    node->length     = 0;
    return node;
}

/**
 * Reads a name with its arguments or indexes and the fields after it, or
 * ".field" inside a WITH block: a variable, an array element, a call or a
 * field.
 *
 * @param p  the parser
 * @return   the NAME, or the last MEMBER
 */
ast_node_t *rule_named(parser_t *p) {
    if (lexer_peek(&p->lx).type == TOK_DOT) {
        return rule_members(p, rule_with_record(p));
    }
    ast_node_t *node = rule_reference(p);
    node->a          = rule_arguments(p, &node->flags);
    return rule_members(p, node);
}

/**
 * Reads BASE in a member procedure, the record it was called for seen as
 * of its TYPE's base, or BASE.BASE for the base's base and so on, the
 * field or member procedure to follow (FreeBASIC's BaseMemberAccess).
 * Without a "." after it, it is an error once it is known to stand where
 * it may (resolve_symbols).
 *
 * @param p  the parser
 * @return   its BASE node
 */
ast_node_t *rule_base(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_BASE, t.line);
    node->number     = 1;
    while (lexer_peek(&p->lx).type == TOK_DOT && lexer_lookahead(&p->lx) == TOK_BASE) {
        lexer_next(&p->lx);
        lexer_next(&p->lx);
        node->number++;
    }
    return node;
}

/**
 * Reads a record made on the spot: TYPE<name>(values), or TYPE(values)
 * with the TYPE taken from where the record goes. A value is an
 * initializer: TYPE<Room>("HALL", {1, 2, 3, 4}).
 *
 * @param p  the parser
 * @return   its RECORD
 */
static ast_node_t *temporary(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_RECORD, t.line);
    if (lexer_optional_match(&p->lx, TOK_LESS, NULL)) {
        node->op = TOK_IDENTIFIER;
        node->c  = parser_name(p, AST_NAME);
        lexer_match(&p->lx, TOK_GREATER);
    }
    lexer_match(&p->lx, TOK_PAREN_OPEN);
    node->flags = AST_PARENS;
    if (lexer_optional_match(&p->lx, TOK_PAREN_CLOSE, NULL)) {
        return node;
    }

    ast_list_t list;
    ast_list_init(&list);
    do {
        ast_list_add(&list, rule_initializer(p));
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    lexer_match(&p->lx, TOK_PAREN_CLOSE);
    node->a = list.first;
    return node;
}

/**
 * Reads an operand of an expression.
 *
 * @param p  the parser
 * @return   its node; raises SYNTAX if no operand is next
 */
ast_node_t *rule_primary(parser_t *p) {
    token_t t = lexer_peek(&p->lx);

    /* A literal, or an expression in parentheses. */
    if (t.type == TOK_NUMBER || t.type == TOK_STRING_LITERAL) {
        return literal(p, lexer_next(&p->lx));
    }
    if (t.type == TOK_PAREN_OPEN) {
        lexer_next(&p->lx);
        ast_node_t *inner = rule_expression(p);
        lexer_match(&p->lx, TOK_PAREN_CLOSE);
        return inner;
    }
    if (t.type == TOK_TYPE) {
        return rule_members(p, temporary(p));
    }
    if (t.type == TOK_BASE) {
        return rule_members(p, rule_base(p));
    }

    /* A name, with or without arguments, and any fields after it. */
    if (t.type == TOK_IDENTIFIER || t.type == TOK_DOT || t.type == TOK_THIS
        || parser_own_field(p, t)) {
        return rule_named(p);
    }

    /* A built-in function. */
    if (!builtin_function(t.type)) {
        parser_unexpected(p);
    }
    lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_BUILTIN, t.line);
    node->op         = t.type;
    node->a          = rule_arguments(p, &node->flags);
    return node;
}
