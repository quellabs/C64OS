/*
 * The command rule: statements that are a keyword followed by values
 * separated by commas, any of which may be left out ("COLOR , 2"). What
 * each takes and what it does is for the later passes; here they all read
 * alike. Statements with a shape of their own (PSET, LINE, INPUT, OPEN,
 * PRINT) have rules of their own.
 */
#include "basic/rules/rules.h"

/* The command statements (docs/basic.md, the tables of statements). */
static const token_type_t commands[] = {
    TOK_BORDER,     TOK_CD,        TOK_CHDIR,  TOK_CLR,       TOK_CLS,    TOK_COLOR,
    TOK_DIR,        TOK_DRIVE,     TOK_HELP,   TOK_LOAD,      TOK_LOCATE, TOK_NEW,
    TOK_PALETTE,    TOK_POKE,      TOK_POKE32, TOK_RANDOMIZE, TOK_RUN,    TOK_SCREEN,
    TOK_SCREENINFO, TOK_SCREENRES, TOK_SLEEP,  TOK_TYPE,
};

/**
 * Whether a keyword starts a command statement.
 *
 * @param type  the keyword
 * @return      true if it does
 */
bool rule_is_command(token_type_t type) {
    for (size_t i = 0; i < sizeof commands / sizeof commands[0]; i++) {
        if (commands[i] == type) {
            return true;
        }
    }
    return false;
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

    ast_list_t list;
    ast_list_init(&list);
    do {
        ast_list_add(&list, argument(p));
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    node->a = list.first;
    return node;
}
