/*
 * The file rules (docs/basic.md, "Drives and files"):
 *   OPEN name FOR INPUT | OUTPUT | APPEND AS [#]n
 *   CLOSE [[#]n, ...]           without numbers: every open file
 * INPUT #, LINE INPUT #, PRINT # and WRITE # are read by their
 * statements' own rules.
 */
#include "basic/rules/rules.h"

/**
 * Reads a file number, with or without "#" in front.
 *
 * @param p  the parser
 * @return   its expression
 */
ast_node_t *rule_file_number(parser_t *p) {
    lexer_optional_match(&p->lx, TOK_HASH, NULL);
    return rule_expression(p);
}

/**
 * Reads OPEN's ACCESS READ, ACCESS WRITE or ACCESS READ WRITE, if it is
 * there: what a file FOR BINARY or FOR RANDOM may be used for. ACCESS
 * alone, as fbc takes it, says nothing.
 *
 * @param p  the parser, after the mode
 * @return   OPEN_READ and OPEN_WRITE as written; 0 for neither
 */
static uint32_t access_of(parser_t *p) {
    if (!lexer_optional_match(&p->lx, TOK_ACCESS, NULL)) {
        return 0;
    }
    uint32_t access = 0;
    if (lexer_optional_match(&p->lx, TOK_READ, NULL)) {
        access = OPEN_READ;
    }
    if (lexer_optional_match(&p->lx, TOK_WRITE, NULL)) {
        access |= OPEN_WRITE;
    }
    return access;
}

/**
 * Reads OPEN name FOR mode [ACCESS access] AS [#]n [LEN = size].
 *
 * @param p  the parser
 * @return   its OPEN node: a the name, op the mode, b the number, c the
 *           LEN, number the ACCESS (access_of)
 */
ast_node_t *rule_open(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_OPEN, t.line);
    node->a          = rule_expression(p);

    /* FOR INPUT, OUTPUT, APPEND, BINARY or RANDOM. */
    lexer_match(&p->lx, TOK_FOR);
    token_t mode = lexer_next(&p->lx);
    if (mode.type != TOK_INPUT && mode.type != TOK_OUTPUT && mode.type != TOK_APPEND
        && mode.type != TOK_BINARY && mode.type != TOK_RANDOM) {
        parser_raise(p, BASIC_ERR_SYNTAX, mode.line);
    }
    node->op     = mode.type;
    node->number = access_of(p);

    lexer_match(&p->lx, TOK_AS);
    node->b = rule_file_number(p);
    if (lexer_optional_match(&p->lx, TOK_LEN, NULL)) {
        lexer_match(&p->lx, TOK_EQUAL);
        node->c = rule_expression(p);
    }
    return node;
}

/**
 * Reads what follows GET #n or PUT #n: [place], data [, count], and for
 * GET [, bytes] after it. A place left out is the file's position; a
 * count GET leaves out before the bytes is OMITTED.
 *
 * @param p     the parser, after the number
 * @param node  the GET or PUT
 */
static void get_put_rest(parser_t *p, ast_node_t *node) {
    lexer_match(&p->lx, TOK_COMMA);
    if (lexer_peek(&p->lx).type != TOK_COMMA) {
        node->b = rule_expression(p);
    }
    lexer_match(&p->lx, TOK_COMMA);
    node->c = node->kind == AST_GET ? rule_target(p) : rule_expression(p);
    if (!lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        return;
    }
    bool omitted = lexer_peek(&p->lx).type == TOK_COMMA && node->kind == AST_GET;
    node->d      = omitted ? parser_node(p, AST_OMITTED, lexer_line(&p->lx)) : rule_expression(p);
    if (node->kind == AST_GET && lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        node->d->next = rule_target(p);
    }
}

/**
 * Reads GET #n, [place], variable [, count [, bytes]] or PUT #n, [place],
 * value [, count], which read and write a file FOR BINARY or FOR RANDOM;
 * in an expression GET(#n, ...) and PUT(#n, ...), which give the error's
 * number. The "#" is needed: without it fbc reads the graphics statements
 * (here EXPECTED POINTER for what would be their buffer, EXPECTED
 * EXPRESSION for a statement's "(#", as fbc says).
 *
 * @param p           the parser, at GET or PUT
 * @param expression  true for the function, in an expression
 * @return            its GET or PUT node
 */
ast_node_t *rule_get_put(parser_t *p, bool expression) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, t.type == TOK_GET ? AST_GET : AST_PUT, t.line);
    if (lexer_optional_match(&p->lx, TOK_PAREN_OPEN, NULL)) {
        node->flags |= AST_PARENS;
    }
    token_t hash   = lexer_peek(&p->lx);
    bool    opened = (node->flags & AST_PARENS) != 0;
    if (hash.type != TOK_HASH || opened != expression) {
        parser_raise(p, opened ? BASIC_ERR_EXPECTED_EXPRESSION : BASIC_ERR_EXPECTED_POINTER,
                     hash.line);
    }
    node->a = rule_file_number(p);
    get_put_rest(p, node);
    if (node->flags & AST_PARENS) {
        lexer_match(&p->lx, TOK_PAREN_CLOSE);
    }
    return node;
}

/**
 * Reads SEEK [#]n, place: where the file's next read or write is.
 *
 * @param p  the parser, at SEEK
 * @return   its SEEK node: a the number, b the place
 */
ast_node_t *rule_seek(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_SEEK, t.line);
    node->a          = rule_file_number(p);
    lexer_match(&p->lx, TOK_COMMA);
    node->b = rule_expression(p);
    return node;
}

/**
 * Reads CLOSE, with the numbers of the files to close, if any.
 *
 * @param p  the parser
 * @return   its CLOSE node: a the numbers
 */
ast_node_t *rule_close(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_CLOSE, t.line);
    if (parser_at_statement_end(p)) {
        return node;
    }

    ast_list_t list;
    ast_list_init(&list);
    do {
        ast_list_add(&list, rule_file_number(p));
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    node->a = list.first;
    return node;
}
