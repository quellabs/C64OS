/*
 * The #INCLUDE rule (docs/basic.md, "Lines, case and comments"):
 * #INCLUDE "UTILS.BAS" reads another file in at that point. The parser
 * only notes the name; reading the file, and only once however often it
 * is named, is for the loader. FreeBASIC's "#INCLUDE ONCE" is accepted:
 * every file is included once anyway.
 */
#include "basic/rules/rules.h"

/**
 * Reads #INCLUDE [ONCE] "name".
 *
 * @param p  the parser
 * @return   its INCLUDE node: text the file's name
 */
ast_node_t *rule_include(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    lexer_match(&p->lx, TOK_INCLUDE);

    /* ONCE is a plain word, not a keyword. */
    token_t once;
    if (lexer_optional_match(&p->lx, TOK_IDENTIFIER, &once)) {
        ast_node_t word = { .text = p->lx.source + once.offset, .length = once.length };
        if (!parser_same_name(&word, "ONCE", 4)) {
            parser_raise(p, BASIC_ERR_SYNTAX, once.line);
        }
    }

    token_t     name = lexer_match(&p->lx, TOK_STRING_LITERAL);
    ast_node_t *node = parser_node(p, AST_INCLUDE, t.line);
    node->text       = p->lx.source + name.offset;
    node->length     = name.length;
    return node;
}
