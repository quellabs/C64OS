/*
 * The namespace rules: NAMESPACE name ... END NAMESPACE, and USING name
 * (docs/basic.md, "Namespaces"), as fbc reads them
 * (parser-compound-namespace.bas).
 *
 * A NAMESPACE stands in the program itself or in another NAMESPACE, never
 * in a block or a procedure (ILLEGAL INSIDE FUNCTIONS, ... INSIDE A
 * COMPOUND STATEMENT OR SCOPED BLOCK), and not at READY. It holds only
 * declarations: what would run there is ILLEGAL INSIDE A NAMESPACE BLOCK
 * (parser_statement). NAMESPACE A.B is a NAMESPACE B inside a NAMESPACE A,
 * both ended by its one END NAMESPACE. One without a name is a namespace
 * of its own, which nothing outside it can name.
 */
#include "basic/rules/rules.h"

/**
 * Reads a namespace's name, as fbc's cNamespaceStmtBegin takes it: an
 * identifier; a word of FreeBASIC's that is no keyword proper (PRINT, LEFT)
 * only inside another NAMESPACE (DUPLICATED DEFINITION outside one); any
 * other word is EXPECTED IDENTIFIER. A NAMESPACE SixtyFour in the program
 * itself takes the name from the system's namespace (rule_at_sixtyfour).
 *
 * @param p     the parser
 * @param node  the NAMESPACE, whose text it fills in
 */
static void namespace_name(parser_t *p, ast_node_t *node) {
    parser_expect_unmarked(p, BASIC_ERR_DUPLICATED_DEFINITION);
    token_t t = lexer_peek(&p->lx);
    if (t.type >= TOK_KEYWORD_FIRST && (token_reserved(t.type) || t.suffixed)) {
        parser_raise(p, BASIC_ERR_EXPECTED_IDENTIFIER, t.line);
    }
    if (t.type >= TOK_KEYWORD_FIRST && p->spaces == 0) {
        parser_raise(p, BASIC_ERR_DUPLICATED_DEFINITION, t.line);
    }
    if (t.type != TOK_IDENTIFIER && t.type < TOK_KEYWORD_FIRST) {
        parser_raise(p, BASIC_ERR_EXPECTED_IDENTIFIER, t.line);
    }
    lexer_next(&p->lx);
    node->text   = p->lx.source + t.offset;
    node->length = t.length;
    p->own_sixtyfour |= p->spaces == 0 && parser_same_name(node, "SIXTYFOUR", 9);
}

/**
 * Reads the head of a NAMESPACE after its keyword: its name, maybe
 * dotted, and ALIAS "name" after the first part, which changes nothing
 * here (it names the namespace for the linker). Each part is a NAMESPACE
 * inside the one before.
 *
 * @param p     the parser
 * @param node  the outermost NAMESPACE
 * @return      the innermost, whose body the statements are
 */
static ast_node_t *namespace_head(parser_t *p, ast_node_t *node) {
    if (parser_at_statement_end(p)) {
        return node; /* one without a name */
    }
    namespace_name(p, node);
    token_t alias;
    if (rule_alias(p, &alias)) {
        return node;
    }
    while (lexer_optional_match(&p->lx, TOK_DOT, NULL)) {
        ast_node_t *inner = parser_node(p, AST_NAMESPACE, node->line);
        namespace_name(p, inner);
        node->body = inner;
        node       = inner;
    }
    return node;
}

/**
 * Reads NAMESPACE [name] ... END NAMESPACE: its head, then its statements
 * up to END NAMESPACE, which ends every part of a dotted name.
 *
 * @param p  the parser
 * @return   its NAMESPACE node
 */
ast_node_t *rule_namespace(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    parser_top_level(p, t.line);
    ast_node_t *node  = parser_node(p, AST_NAMESPACE, t.line);
    ast_node_t *inner = namespace_head(p, node);

    /* The declarations, which stand as in the program itself. */
    if (!parser_at_statement_end(p)) {
        parser_junk(p);
    }
    p->spaces++;
    inner->body =
        parser_declarations_body(p, BLOCK_END_NAMESPACE, BASIC_ERR_ILLEGAL_INSIDE_NAMESPACE);
    p->spaces--;
    uint32_t end = lexer_peek(&p->lx).line;
    parser_end_block(p, BLOCK_END_NAMESPACE, BASIC_ERR_EXPECTED_END_NAMESPACE, t.line);
    for (ast_node_t *part = node; part; part = part == inner ? NULL : part->body) {
        part->number = end;
    }
    return node;
}

/**
 * Reads a namespace's name in USING: its NAME, with the NAME of the one
 * it is inside in b for USING A.B.
 *
 * @param p  the parser
 * @return   the NAME
 */
static ast_node_t *used_name(parser_t *p) {
    if (lexer_peek(&p->lx).type != TOK_IDENTIFIER) {
        parser_raise(p, BASIC_ERR_EXPECTED_IDENTIFIER, lexer_line(&p->lx));
    }
    ast_node_t *name = parser_name(p, AST_NAME);
    while (lexer_peek(&p->lx).type == TOK_DOT && lexer_lookahead(&p->lx) == TOK_IDENTIFIER) {
        lexer_next(&p->lx);
        ast_node_t *inner = parser_name(p, AST_NAME);
        inner->b          = name;
        name              = inner;
    }
    return name;
}

/**
 * Reads USING name [, name ...], which lets the names of those namespaces
 * be written alone where it stands, and in what is inside that.
 *
 * @param p  the parser
 * @return   its USING node
 */
ast_node_t *rule_using(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_USING, t.line);
    ast_list_t  names;
    ast_list_init(&names);
    do {
        ast_list_add(&names, used_name(p));
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    node->a = names.first;
    return node;
}
