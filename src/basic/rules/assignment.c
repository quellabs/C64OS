/*
 * The rules for statements that start with a name: an assignment
 * ("x = 5", "a(i) += 1", "room.exits(2) = 7") or a call of one's own SUB
 * ("box 10, 10" or "box(10, 10)", "r.show 1" for a member procedure); and
 * FUNCTION = value, which sets a FUNCTION's result (PROPERTY = value, a
 * PROPERTY's). Statements that start with BASE are read here too, and
 * SWAP a, b, which exchanges two variables' values.
 */
#include "basic/rules/rules.h"

/**
 * Whether a token is an operator that makes a compound assignment when
 * "=" follows it (x += 1, x MOD= 2), as FreeBASIC's cOperator; a space
 * may stand between them (x + = 1).
 *
 * @param type  the token
 * @return      true if it is
 */
static bool compound_operator(token_type_t type) {
    switch (type) {
    case TOK_PLUS:
    case TOK_MINUS:
    case TOK_STAR:
    case TOK_SLASH:
    case TOK_BACKSLASH:
    case TOK_CARET:
    case TOK_AMPERSAND:
    case TOK_MOD:
    case TOK_AND:
    case TOK_OR:
    case TOK_XOR:
    case TOK_EQV:
    case TOK_IMP:
    case TOK_SHL:
    case TOK_SHR:
    case TOK_ANDALSO:
    case TOK_ORELSE:
        return true;
    default:
        return false;
    }
}

/**
 * Whether an assignment follows: "=", or an operator and "=".
 *
 * @param p  the parser
 * @return   true if one does
 */
static bool at_assignment(const parser_t *p) {
    token_type_t t = lexer_peek(&p->lx).type;
    return t == TOK_EQUAL || (compound_operator(t) && lexer_lookahead(&p->lx) == TOK_EQUAL);
}

/**
 * Reads the rest of an assignment, after its target.
 *
 * @param p       the parser
 * @param target  the NAME or MEMBER assigned to
 * @return        its ASSIGN node: op TOK_EQUAL, or the operator of a
 *                compound one
 */
static ast_node_t *assignment(parser_t *p, ast_node_t *target) {
    token_t op = lexer_next(&p->lx);
    if (op.type != TOK_EQUAL) {
        lexer_next(&p->lx); /* the "=" after the operator */
    }
    ast_node_t *node = parser_node(p, AST_ASSIGN, target->line);
    node->op         = op.type;
    node->a          = target;
    node->b          = rule_expression(p);
    return node;
}

/**
 * Raises EXPECTED '=' if the statement's name stops at the cut: the
 * analysis found it to be a variable, CONST or field, which fbc assigns
 * to, and its "(" no part of it (semantic_cut).
 *
 * @param p  the parser
 */
static void expect_uncut(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (t.type == TOK_PAREN_OPEN && p->lx.source + t.offset == p->errors->cut) {
        parser_raise(p, BASIC_ERR_EXPECTED_EQUAL, t.line);
    }
}

/**
 * Whether a list of arguments leaves one out: "(, 5)" can only be a
 * call's arguments, so fbc reads no more of them after the ")".
 *
 * @param args  the arguments
 * @return      true if one is OMITTED
 */
static bool leaves_out(const ast_node_t *args) {
    for (; args; args = args->next) {
        if (args->kind == AST_OMITTED) {
            return true;
        }
    }
    return false;
}

/**
 * Reads the rest of a member procedure's call as a statement: "r.box(1,
 * 2)" if the parentheses hold all the arguments, else "r.box (1 + 2) * 3,
 * 4", read again from before them as plain arguments.
 *
 * @param p       the parser
 * @param member  the MEMBER that names the procedure
 * @param before  where its arguments start; NULL if the statement ends
 *                after them, as read
 * @return        its CALL node, the MEMBER in b
 */
static ast_node_t *member_call(parser_t *p, ast_node_t *member, const lexer_state_t *before) {
    ast_node_t *call = parser_node(p, AST_CALL, member->line);
    call->text       = member->text;
    call->length     = member->length;
    call->b          = member;
    if (before && !((member->flags & AST_PARENS) && parser_at_statement_end(p))) {
        if (leaves_out(member->a)) {
            parser_raise(p, BASIC_ERR_EXPECTED_END_OF_LINE, lexer_line(&p->lx));
        }
        lexer_restore(&p->lx, *before);
        member->a = rule_expression_list(p);
    } else {
        call->flags = member->flags & AST_PARENS;
    }
    call->a   = member->a;
    member->a = NULL;
    member->flags &= ~(uint32_t)AST_PARENS;
    return call;
}

/**
 * Reads the rest of a statement whose target is not assigned to: a
 * member procedure's call, (r).show or p[i].show(); else an ASSIGN
 * without a value (b), with anything after the target passed over.
 *
 * @param p       the parser, after the target
 * @param target  what the statement starts with
 * @param flags   the ASSIGN's flags
 * @param halted  the flag it also gets if something follows the target
 * @return        the CALL or ASSIGN
 */
static ast_node_t *valueless(parser_t *p, ast_node_t *target, uint32_t flags, uint32_t halted) {
    if (target->kind == AST_MEMBER && parser_at_statement_end(p)) {
        return member_call(p, target, NULL);
    }
    if (target->kind == AST_INDIRECT && parser_at_statement_end(p)) {
        target->flags |= AST_ALONE; /* (*fp)(x): a call through a procedure pointer */
        return target;
    }
    ast_node_t *node = parser_node(p, AST_ASSIGN, target->line);
    node->op         = TOK_EQUAL;
    node->a          = target;
    node->flags      = flags;
    if (!parser_at_statement_end(p)) {
        node->flags |= halted;
        while (!parser_at_statement_end(p)) {
            lexer_next(&p->lx);
        }
    }
    return node;
}

/**
 * Reads a statement that goes on with the characters of a string after
 * it, s[i] = 65: an assignment to one. Without "=" it has no value (b),
 * and what follows is passed over: EXPECTED '=' once what the string is
 * is known (check_types), as fbc says.
 *
 * @param p       the parser
 * @param string  what the first "[" follows
 * @return        its ASSIGN
 */
static ast_node_t *index_statement(parser_t *p, ast_node_t *string) {
    ast_node_t *target = rule_indexes(p, string);
    if (at_assignment(p)) {
        return assignment(p, target);
    }
    return valueless(p, target, 0, 0); /* p[i].show(), or s[0] alone */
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
    expect_uncut(p);
    if (lexer_peek(&p->lx).type == TOK_BRACKET_OPEN) {
        return index_statement(p, target);
    }
    if (at_assignment(p)) {
        return assignment(p, target);
    }
    if (target->kind != AST_MEMBER) {
        parser_unexpected(p);
    }
    return member_call(p, target, &before);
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
    expect_uncut(p);
    if (lexer_peek(&p->lx).type == TOK_PAREN_OPEN) {
        return index_statement(p, rule_calls(p, name)); /* arr(0)(2): through a pointer */
    }
    if (lexer_peek(&p->lx).type == TOK_DOT || lexer_peek(&p->lx).type == TOK_ARROW) {
        return field_statement(p, name);
    }
    if (lexer_peek(&p->lx).type == TOK_BRACKET_OPEN) {
        return index_statement(p, name);
    }
    if (at_assignment(p)) {
        return assignment(p, name);
    }

    /* ... else a SUB call: "box(1, 2)" if the parentheses hold all the
     * arguments, else "box (1 + 2) * 3, 4", read again as plain arguments. */
    ast_node_t *call = parser_node(p, AST_CALL, name->line);
    call->text       = name->text;
    call->length     = name->length;
    if ((name->flags & AST_PARENS) && parser_at_statement_end(p)) {
        call->a     = name->a;
        call->flags = AST_PARENS | (name->flags & AST_HALTED);
        return call;
    }
    if ((name->flags & AST_PARENS) && (!name->a || leaves_out(name->a))) {
        /* "()" or "(, 5)" starts no argument: fbc has the call, f() + 1. */
        parser_raise(p, BASIC_ERR_EXPECTED_END_OF_LINE, lexer_line(&p->lx));
    }
    lexer_restore(&p->lx, after);
    call->a = rule_expression_list(p);
    return call;
}

/**
 * Reads a statement that starts with a conversion, IIF or "(", as fbc
 * reads one (cAssignmentOrPtrCall): its value, and then an assignment to
 * it. What the value stands for, a variable or a call, check_types knows:
 * so the statement is an ASSIGN all the same, marked GROUPED for "(".
 * Without "=", it has no value (b); with something else after it, that
 * is passed over and the ASSIGN marked HALTED.
 *
 * @param p  the parser, at the keyword or "("
 * @return   its ASSIGN
 */
ast_node_t *rule_converted_assignment(parser_t *p) {
    uint32_t    grouped = lexer_peek(&p->lx).type == TOK_PAREN_OPEN ? AST_GROUPED : 0;
    ast_node_t *target  = rule_prefixed(p);
    if (at_assignment(p)) {
        ast_node_t *node = assignment(p, target);
        node->flags |= grouped;
        return node;
    }

    /* A member procedure's call, (r).show; else the value alone, or with
     * something after it that fbc does not read. */
    return valueless(p, target, grouped, AST_HALTED);
}

/**
 * Reads a statement that starts with BASE: with a "." after it, an
 * assignment to a field of the record's base part or a call of one of the
 * base's member procedures (BASE.x = 1, BASE.show); else a constructor's
 * BASE(arguments), which makes its record's base part. One without
 * parentheses is an error once it is known to stand where it may
 * (resolve_symbols): the rest of the statement is passed over.
 *
 * @param p  the parser
 * @return   its ASSIGN, CALL or BASE_INIT node
 */
ast_node_t *rule_base_statement(parser_t *p) {
    if (lexer_lookahead(&p->lx) == TOK_DOT) {
        return field_statement(p, rule_base(p));
    }
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_BASE_INIT, t.line);
    node->a          = rule_arguments(p, &node->flags);
    if (!(node->flags & AST_PARENS)) {
        while (!parser_at_statement_end(p)) {
            lexer_next(&p->lx);
        }
    }
    return node;
}

/**
 * Reads one of SWAP's or ERASE's operands: fbc reads a variable there,
 * so an operand ends before any operator ("SWAP x + 1, y": EXPECTED ',');
 * what is no variable is an error once its kind is known (check_types).
 *
 * @param p  the parser
 * @return   the operand; EXPECTED IDENTIFIER if there is none
 */
static ast_node_t *swap_operand(parser_t *p) {
    if (parser_at_statement_end(p)) {
        parser_raise(p, BASIC_ERR_EXPECTED_IDENTIFIER, lexer_line(&p->lx));
    }
    return lexer_peek(&p->lx).type == TOK_STAR ? rule_prefixed(p) : rule_primary(p); /* *p */
}

/**
 * Reads SWAP a, b.
 *
 * @param p  the parser
 * @return   its SWAP node, the operands in a and b
 */
ast_node_t *rule_swap(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_SWAP, t.line);
    node->a          = swap_operand(p);
    lexer_match(&p->lx, TOK_COMMA);
    node->b = swap_operand(p);
    return node;
}

/**
 * Reads the MID statement, MID(s, start[, length]) = text, as fbc's
 * cMidStmt does: each part an expression, "=" (or "=>") before the text.
 *
 * @param p  the parser
 * @return   its MID node
 */
ast_node_t *rule_mid(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_MID, t.line);
    if (!lexer_optional_match(&p->lx, TOK_PAREN_OPEN, NULL)) {
        parser_raise(p, BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, t.line);
    }

    /* The string, where from, and how many characters if given. */
    node->a = rule_expression(p);
    lexer_match(&p->lx, TOK_COMMA);
    node->b = rule_expression(p);
    if (lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        node->c = rule_expression(p);
    }
    lexer_match(&p->lx, TOK_PAREN_CLOSE);

    lexer_match(&p->lx, TOK_EQUAL);
    node->d = rule_expression(p);
    return node;
}

/**
 * Reads LSET or RSET target = value, as fbc's cLRSetStmt does: the target
 * as a variable is read (rule_target), then "," or "=" (or "=>").
 *
 * @param p  the parser
 * @return   its LSET node, op the keyword
 */
ast_node_t *rule_lset(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_LSET, t.line);
    node->op         = t.type;
    if (parser_at_statement_end(p)) {
        parser_raise(p, BASIC_ERR_EXPECTED_IDENTIFIER, t.line); /* LSET alone */
    }
    node->a = rule_target(p);

    /* fbc takes a "," as well as an "=", and asks for a "," if neither. */
    if (!lexer_optional_match(&p->lx, TOK_COMMA, NULL)
        && !lexer_optional_match(&p->lx, TOK_EQUAL, NULL)) {
        parser_raise(p, BASIC_ERR_EXPECTED_COMMA, t.line);
    }
    node->b = rule_expression(p);
    return node;
}

/**
 * Reads ERASE array, ...: each a name or array field, as fbc reads a
 * variable there; what is no array is an error once its kind is known
 * (check_types). Empty parentheses end the name, as in fbc (EXPECTED
 * END-OF-LINE).
 *
 * @param p  the parser
 * @return   its ERASE node, the arrays in a
 */
ast_node_t *rule_erase(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_ERASE, t.line);
    ast_list_t  list;
    ast_list_init(&list);
    do {
        ast_node_t *target = swap_operand(p);
        if ((target->flags & AST_PARENS) && !target->a) {
            parser_raise(p, BASIC_ERR_EXPECTED_END_OF_LINE, target->line); /* ERASE a() */
        }
        ast_list_add(&list, target);
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    node->a = list.first;
    return node;
}

/**
 * Reads FUNCTION = value, PROPERTY = value or OPERATOR = value.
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
