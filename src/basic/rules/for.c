/*
 * The FOR rule: FOR name [AS type] = from TO to [STEP step], the loop's
 * statements, and NEXT [name]. With "AS type" the loop declares its
 * variable (docs/basic.md, "Declaring variables").
 */
#include "basic/rules/rules.h"
#include "basic/builtins.h"

/**
 * Raises fbc's error where the loop variable is no name: EXPECTED
 * IDENTIFIER for a literal, "(" or another sign; EXPECTED SCALAR COUNTER
 * for a field (FOR this.x, FOR .x) or a function called (FOR LEN(s), FOR
 * CINT(n)), which fbc reads and finds no variable; VARIABLE NOT DECLARED
 * for any other keyword (FOR PRINT, FOR TIMER, FOR left$). FOR name AS
 * type is left to the caller.
 *
 * @param p  the parser, before the variable
 */
static void expect_counter_name(parser_t *p) {
    token_t      t      = lexer_peek(&p->lx);
    token_type_t follow = lexer_lookahead(&p->lx);
    if (t.type == TOK_IDENTIFIER || follow == TOK_AS) {
        return;
    }
    if (t.type == TOK_DOT || t.type == TOK_THIS || parser_own_field(p, t)) {
        parser_raise(p, BASIC_ERR_EXPECTED_SCALAR_COUNTER, t.line);
    }
    if (t.type < TOK_KEYWORD_FIRST) {
        parser_raise(p, BASIC_ERR_EXPECTED_IDENTIFIER, t.line);
    }

    /* A keyword: a function called, or a name fbc does not know. */
    bool function = token_runtime(t.type) || builtin_function(t.type) || t.type == TOK_CAST
                    || t.type == TOK_CPTR || t.type == TOK_IIF
                    || rule_conversion_type(t.type) != TOK_NONE;
    if (function && follow == TOK_PAREN_OPEN) {
        parser_raise(p, BASIC_ERR_EXPECTED_SCALAR_COUNTER, t.line);
    }
    parser_raise(p, BASIC_ERR_VARIABLE_NOT_DECLARED, t.line);
}

/**
 * Reads the loop variable: a DECL if FOR declares it, else a NAME, or a
 * namespace's variable, Space.name: the MEMBERs, which resolve_symbols
 * makes the NAME (a field is EXPECTED SCALAR COUNTER there). A run-time
 * procedure's name is none (for FOR name AS type DUPLICATED DEFINITION),
 * as fbc says.
 *
 * @param p  the parser
 * @return   its node
 */
static ast_node_t *variable(parser_t *p) {
    expect_counter_name(p);
    parser_expect_free_name(p);
    if (lexer_lookahead(&p->lx) == TOK_AS) {
        parser_expect_unmarked(p, BASIC_ERR_DUPLICATED_DEFINITION); /* FOR f AS INTEGER */
    }
    ast_node_t *node = parser_name(p, AST_NAME);
    while (lexer_peek(&p->lx).type == TOK_DOT && lexer_lookahead(&p->lx) == TOK_IDENTIFIER) {
        lexer_next(&p->lx);
        ast_node_t *member = parser_name(p, AST_MEMBER);
        member->b          = node;
        node               = member;
    }
    token_type_t follow = lexer_peek(&p->lx).type;
    if (follow == TOK_PAREN_OPEN || follow == TOK_DOT || follow == TOK_BRACKET_OPEN) {
        parser_raise(p, BASIC_ERR_EXPECTED_SCALAR_COUNTER, node->line); /* FOR a(1), r.n, s[0] */
    }
    if (node->kind == AST_NAME && lexer_optional_match(&p->lx, TOK_AS, NULL)) {
        node->kind = AST_DECL;
        rule_typed(p, node);
    }
    return node;
}

/**
 * Reads the names after NEXT, each optional: one per loop it ends, the
 * innermost first. The loops around get theirs from the parser.
 *
 * @param p  the parser
 * @return   the innermost loop's name, a NAME (length 0 if not written)
 */
static ast_node_t *next_names(parser_t *p) {
    ast_list_t names;
    ast_list_init(&names);
    do {
        token_t     t    = lexer_peek(&p->lx);
        ast_node_t *name = parser_node(p, AST_NAME, t.line);
        if (lexer_optional_match(&p->lx, TOK_IDENTIFIER, &t)) {
            name->text   = p->lx.source + t.offset;
            name->length = t.length;
        }
        ast_list_add(&names, name);
    } while (names.first->length && lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    p->next = names.first->next;
    return names.first;
}

/**
 * Takes NEXT and the loop's name after it, if written, which must be the
 * loop's own (else FOR/NEXT VARIABLE NAME MISMATCH), noting NEXT's line on the loop. NEXT a, b ends the loop
 * around too, as FreeBASIC allows: the comma leaves b to it.
 *
 * @param p     the parser
 * @param node  the FOR it closes
 */
static void next(parser_t *p, ast_node_t *node) {
    node->number = lexer_peek(&p->lx).line;
    parser_end_block(p, BLOCK_END_NEXT, BASIC_ERR_EXPECTED_NEXT, node->line);

    /* The name, read here, or by the loop inside for NEXT a, b. */
    ast_node_t *name = p->next;
    if (name) {
        p->next = name->next;
    } else {
        name = next_names(p);
    }
    if (name->length && !parser_same_name(node->a, name->text, name->length)) {
        parser_raise(p, BASIC_ERR_FOR_NEXT_MISMATCH, name->line);
    }
}

/**
 * Reads a FOR loop, up to its NEXT.
 *
 * @param p  the parser
 * @return   its FOR node
 */
ast_node_t *rule_for(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_FOR, t.line);

    /* The variable and its range. */
    node->a = variable(p);
    lexer_match(&p->lx, TOK_EQUAL);
    node->b = rule_expression(p);
    lexer_match(&p->lx, TOK_TO);
    node->c = rule_expression(p);
    if (lexer_optional_match(&p->lx, TOK_STEP, NULL)) {
        node->d = rule_expression(p);
    }

    node->body = parser_body(p, BLOCK_ENDS(BLOCK_END_NEXT));
    next(p, node);
    return node;
}
