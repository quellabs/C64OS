/*
 * The jump rule: the statements that leave or skip part of the program.
 * GOTO label, EXIT FOR/DO/WHILE/SUB/FUNCTION/CONSTRUCTOR/DESTRUCTOR/PROPERTY/
 * OPERATOR,
 * CONTINUE FOR/DO/WHILE,
 * RETURN [value], END on its own (END IF and the others end blocks and
 * never reach here),
 * ON [LOCAL] ERROR GOTO label|0, ON n GOTO label, label..., ERROR n and
 * ERR = n, read as fbc reads them (parser-quirk-on.bas, -error.bas).
 */
#include "basic/rules/rules.h"

/**
 * Takes the kind of block EXIT or CONTINUE applies to.
 *
 * @param p     the parser
 * @param exit  true for EXIT, which may also leave a SUB or FUNCTION
 * @return      the block's keyword, such as TOK_FOR
 */
static token_type_t block_kind(parser_t *p, bool exit) {
    token_t t = lexer_next(&p->lx);
    switch (t.type) {
    case TOK_FOR:
    case TOK_DO:
    case TOK_WHILE:
        return t.type;
    case TOK_SUB:
    case TOK_FUNCTION:
    case TOK_CONSTRUCTOR:
    case TOK_DESTRUCTOR:
    case TOK_PROPERTY:
    case TOK_OPERATOR:
        if (exit) {
            return t.type;
        }
        break;
    default:
        break;
    }
    parser_raise(p, BASIC_ERR_SYNTAX, t.line);
}

/**
 * Reads the label a GOTO jumps to: a name, or a number, which fbc takes as
 * a label too (none can be defined, line numbers being no part of the
 * language: ONLY VALID IN -LANG ...).
 *
 * @param p  the parser, after GOTO
 * @return   the GOTO node, its text the label
 */
static ast_node_t *goto_target(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (t.type != TOK_NUMBER) {
        parser_expect_unmarked(p, BASIC_ERR_EXPECTED_IDENTIFIER);
        return parser_name(p, AST_GOTO);
    }
    lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_GOTO, t.line);
    node->text       = p->lx.source + t.offset;
    node->length     = t.length;
    return node;
}

/**
 * Reads one of ON's labels: a GOTO marked TOK_ON, which ON uses but which
 * never runs itself.
 *
 * @param p  the parser, before the label
 * @return   the GOTO node
 */
static ast_node_t *on_target(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (t.type != TOK_NUMBER && t.type != TOK_IDENTIFIER && !token_runtime(t.type)) {
        parser_raise(p, BASIC_ERR_EXPECTED_IDENTIFIER, t.line);
    }
    ast_node_t *node = goto_target(p);
    node->op         = TOK_ON;
    return node;
}

/**
 * Reads ON ERROR GOTO's handler, after GOTO: a label, or 0 for none. As
 * in fbc, GOTO with nothing after it names a label without a name, which
 * no procedure has (UNDEFINED LABEL).
 *
 * @param p     the parser
 * @param node  the ON, which gets the handler's GOTO as b
 */
static void on_error(parser_t *p, ast_node_t *node) {
    token_t t = lexer_peek(&p->lx);
    if (t.type == TOK_NUMBER && t.length == 1 && p->lx.source[t.offset] == '0') {
        lexer_next(&p->lx);
        return;
    }
    if (parser_at_statement_end(p)) {
        node->b       = parser_node(p, AST_GOTO, t.line);
        node->b->op   = TOK_ON;
        node->b->text = "";
        return;
    }
    node->b = on_target(p);
}

/**
 * Reads ON ERROR GOTO or ON n GOTO, after ON. LOCAL, inside a procedure,
 * makes ON ERROR's handler the procedure's only, and is ignored before
 * ON n. GOSUB, which only fbc's older dialects have, is no part of either.
 *
 * @param p     the parser
 * @param line  ON's line
 * @return      the ON node
 */
static ast_node_t *rule_on(parser_t *p, uint32_t line) {
    ast_node_t *node = parser_node(p, AST_ON, line);
    if (lexer_peek(&p->lx).type == TOK_LOCAL) {
        token_t local = lexer_next(&p->lx);
        if (!p->procedure) {
            parser_raise(p, BASIC_ERR_SYNTAX, local.line);
        }
        node->flags |= AST_LOCAL;
    }
    bool error = lexer_peek(&p->lx).type == TOK_ERROR;
    if (error) {
        lexer_next(&p->lx);
    } else {
        node->a = rule_expression(p);
        node->flags &= ~AST_LOCAL;
    }

    /* Then GOTO, and the labels. */
    token_t go = lexer_peek(&p->lx);
    if (go.type == TOK_GOSUB && !error) {
        parser_raise(p, BASIC_ERR_ONLY_VALID_IN_FBLITE, go.line);
    }
    if (go.type != TOK_GOTO) {
        parser_raise(p, BASIC_ERR_SYNTAX, go.line);
    }
    lexer_next(&p->lx);
    if (error) {
        on_error(p, node);
        return node;
    }
    ast_node_t **end = &node->b;
    do {
        *end = on_target(p);
        end  = &(*end)->next;
    } while (lexer_peek(&p->lx).type == TOK_COMMA && (lexer_next(&p->lx), true));
    return node;
}

/**
 * Reads ERROR n, or ERR = n.
 *
 * @param p  the parser, before ERROR or ERR
 * @return   the ERROR node
 */
ast_node_t *rule_error(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_ERROR, t.line);
    node->op         = t.type;
    if (t.type == TOK_ERR) {
        token_t eq = lexer_peek(&p->lx);
        if (eq.type != TOK_EQUAL) {
            parser_raise(p, BASIC_ERR_EXPECTED_EQUAL, eq.line);
        }
        lexer_next(&p->lx);
    }
    node->a = rule_expression(p);
    return node;
}

/**
 * Reads GOTO, EXIT, CONTINUE, RETURN, END or ON.
 *
 * @param p  the parser
 * @return   its node
 */
ast_node_t *rule_jump(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    switch (t.type) {
    case TOK_GOTO: {
        ast_node_t *node = goto_target(p);
        node->line       = t.line;
        return node;
    }
    case TOK_EXIT:
    case TOK_CONTINUE: {
        ast_node_t *node = parser_node(p, t.type == TOK_EXIT ? AST_EXIT : AST_CONTINUE, t.line);
        node->op         = block_kind(p, t.type == TOK_EXIT);
        return node;
    }
    case TOK_ON:
        return rule_on(p, t.line);
    case TOK_RETURN: {
        ast_node_t *node = parser_node(p, AST_RETURN, t.line);
        if (!parser_at_statement_end(p)) {
            node->a = rule_expression(p);
        }
        return node;
    }
    default: {
        /* END [code]: the program's exit code, as in FreeBASIC. END TYPE
         * outside a TYPE is ILLEGAL 'END', and END ENUM outside an ENUM. */
        token_type_t next = lexer_peek(&p->lx).type;
        if (next == TOK_TYPE || next == TOK_ENUM) {
            parser_raise(p, BASIC_ERR_ILLEGAL_END, t.line);
        }
        ast_node_t *node = parser_node(p, AST_END, t.line);
        if (!parser_at_statement_end(p) && !rule_starts_operand(p)) {
            parser_junk(p); /* END = 3: no code, so the line should end */
        }
        if (!parser_at_statement_end(p)) {
            node->a = rule_expression(p);
        }
        return node;
    }
    }
}
