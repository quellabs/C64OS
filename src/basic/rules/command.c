/*
 * The command rule: statements that are a keyword followed by values
 * separated by commas, any of which may be left out ("COLOR , 2"). What
 * each takes and what it does is for the later passes; here they all read
 * alike. Statements with a shape of their own (PSET, LINE, INPUT, OPEN,
 * PRINT) have rules of their own. DRIVE also takes a bare letter, as at
 * the kernel's prompt: DRIVE B is DRIVE "B". CD, CHDIR, DIR and TYPE take
 * a bare path: CD GAMES is CD "GAMES", TYPE README.TXT is TYPE
 * "README.TXT".
 */
#include "basic/builtins.h"
#include "basic/rules/rules.h"

/**
 * Whether a keyword starts a command statement (builtins.c lists them).
 *
 * @param type  the keyword
 * @return      true if it does
 */
bool rule_is_command(token_type_t type) {
    return builtin_command(type) != NULL;
}

/**
 * Reads one value of a command, or notes that it was left out.
 *
 * @param p  the parser
 * @return   its node: an expression, or OMITTED
 */
static ast_node_t *argument(parser_t *p) {
    if (lexer_peek(&p->lx).type == TOK_COMMA || parser_at_statement_end(p)) {
        return parser_node(p, AST_OMITTED, lexer_line(&p->lx));
    }
    return rule_expression(p);
}

/**
 * Reads DRIVE's bare letter (DRIVE B), as the string "B". A name of one
 * letter after DRIVE is always the letter, never a variable.
 *
 * @param p  the parser
 * @return   the STRING node, or NULL if a letter is not next
 */
static ast_node_t *drive_letter(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (t.type != TOK_IDENTIFIER || t.length != 1) {
        return NULL;
    }
    char c = p->lx.source[t.offset];
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))) {
        return NULL;
    }

    /* The letter is the whole statement. */
    lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_STRING, t.line);
    node->text       = p->lx.source + t.offset;
    node->length     = 1;
    if (!parser_at_statement_end(p)) {
        parser_raise(p, BASIC_ERR_SYNTAX, t.line);
    }
    return node;
}

/**
 * Reads the bare path of CD, CHDIR, DIR or TYPE (TYPE README.TXT) as a
 * string. A single word is always the path, never a variable; a string,
 * or anything with a space, quote or parenthesis, is an expression.
 *
 * @param p     the parser
 * @param type  the command's keyword
 * @return      the STRING node, or NULL if a bare path is not next
 */
static ast_node_t *bare_path(parser_t *p, token_type_t type) {
    if (type != TOK_CD && type != TOK_CHDIR && type != TOK_DIR && type != TOK_TYPE) {
        return NULL;
    }
    token_t t = lexer_peek(&p->lx);
    if (t.type == TOK_STRING) {
        return NULL;
    }

    uint32_t start, length;
    if (!lexer_word(&p->lx, &start, &length)) {
        return NULL;
    }
    ast_node_t *node = parser_node(p, AST_STRING, t.line);
    node->text       = p->lx.source + start;
    node->length     = length;
    return node;
}

/**
 * Reads a command statement: its keyword and values.
 *
 * @param p  the parser
 * @return   its COMMAND node
 */
ast_node_t *rule_command(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_COMMAND, t.line);
    node->op         = t.type;
    if (parser_at_statement_end(p)) {
        return node;
    }
    if (t.type == TOK_DRIVE && (node->a = drive_letter(p)) != NULL) {
        return node;
    }
    if ((node->a = bare_path(p, t.type)) != NULL) {
        return node;
    }

    ast_list_t list;
    ast_list_init(&list);
    do {
        ast_list_add(&list, argument(p));
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    node->a = list.first;
    return node;
}
