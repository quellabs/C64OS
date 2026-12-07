/*
 * The EXTERN block: EXTERN "kind" [LIB "name"] ... END EXTERN
 * (docs/basic.md, "EXTERN blocks"), as fbc reads it
 * (parser-compound-extern.bas); and EXTERN name AS type, which declares a
 * variable defined further on (rule_extern_names).
 *
 * In fbc the block names the procedures and variables in it as C, C++ or
 * Windows code does, for the linker; LIB names a library to link with.
 * Neither changes what a program does, so its statements stand as if
 * written without it. Like a NAMESPACE, it stands in the program itself
 * or in a NAMESPACE or another EXTERN block, never in a block or a
 * procedure, not at READY., and it holds only declarations: what would
 * run there is ILLEGAL INSIDE A COMPOUND STATEMENT OR SCOPED BLOCK.
 */
#include "basic/rules/rules.h"

/**
 * Whether a string literal's text is a word, case ignored.
 *
 * @param p     the parser
 * @param t     the string's token
 * @param word  the word, in capitals
 * @return      true if it is that word
 */
static bool literal_is(const parser_t *p, token_t t, const char *word) {
    ast_node_t text   = { .text = p->lx.source + t.offset, .length = t.length };
    uint32_t   length = 0;
    while (word[length]) {
        length++;
    }
    return parser_same_name(&text, word, length);
}

/**
 * Reads the kind of an EXTERN block, a string that must be one of the
 * names fbc knows (case ignored): any other is a SYNTAX ERROR.
 *
 * @param p  the parser, past EXTERN, at the string
 */
static void extern_kind(parser_t *p) {
    static const char *const kinds[] = { "C", "C++", "WINDOWS", "WINDOWS-MS", "RTLIB" };

    token_t t = lexer_peek(&p->lx);
    for (uint32_t i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
        if (literal_is(p, t, kinds[i])) {
            lexer_next(&p->lx);
            return;
        }
    }
    parser_raise(p, BASIC_ERR_SYNTAX, t.line);
}

/**
 * Reads LIB "name" if it is next, as fbc's cLibAttribute does: a library
 * for the linker, of no use to a program that links with nothing. The
 * name is a string literal (SYNTAX otherwise), not empty (LIB NAME STRING
 * IS EMPTY).
 *
 * @param p  the parser
 */
void rule_lib(parser_t *p) {
    if (!lexer_optional_match(&p->lx, TOK_LIB, NULL)) {
        return;
    }
    token_t name = lexer_peek(&p->lx);
    if (name.type != TOK_STRING_LITERAL) {
        parser_raise(p, BASIC_ERR_SYNTAX, name.line);
    }
    lexer_next(&p->lx);
    if (name.length == 0) {
        parser_raise(p, BASIC_ERR_EMPTY_LIB, name.line);
    }
}

/**
 * Reads EXTERN "kind" [LIB "name"] ... END EXTERN. Its statements go
 * where the block stands, as if written there: the list of them, or NULL
 * for none, which the list it is added to takes as it is. Without the
 * string, it is EXTERN name AS type, ..., whose DIM it gives.
 *
 * @param p  the parser
 * @return   the first of its statements, the rest following; or NULL
 */
ast_node_t *rule_extern(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    parser_top_level(p, t.line);
    if (lexer_peek(&p->lx).type != TOK_STRING_LITERAL) {
        return rule_extern_names(p, t.line);
    }
    extern_kind(p);

    rule_lib(p);
    if (!parser_at_statement_end(p)) {
        parser_junk(p);
    }

    /* The declarations, up to END EXTERN. */
    ast_node_t *body =
        parser_declarations_body(p, BLOCK_END_EXTERN, BASIC_ERR_ILLEGAL_INSIDE_COMPOUND);
    parser_end_block(p, BLOCK_END_EXTERN, BASIC_ERR_EXPECTED_END_EXTERN, t.line);
    return body;
}
