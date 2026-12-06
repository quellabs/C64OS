/*
 * The ENUM rule (docs/basic.md, "Enumerations"), read as fbc reads it
 * (parser-decl-enum.bas):
 *
 *   ENUM [name] [ALIAS "name"] [EXPLICIT]
 *     element [= value] [, element [= value]] ...
 *   END ENUM
 *
 * Each element is a CONST of the ENUM, an INTEGER: one written without a
 * value is one more than the element before it, the first 0. An ENUM may
 * stand in a block or a procedure, as a TYPE may, but not at READY.
 */
#include "basic/rules/rules.h"

/**
 * Whether a token is one of FreeBASIC's quirk keywords: a keyword it does
 * not reserve (PRINT, LEN), neither a keyword proper, an operator, nor the
 * name of a run-time procedure, which is a name like any other.
 *
 * @param type  the token's type
 * @return      true for such a keyword
 */
static bool quirk_keyword(token_type_t type) {
    return type >= TOK_KEYWORD_FIRST && !token_reserved(type) && !token_operator(type)
           && !token_runtime(type);
}

/**
 * Takes an element's name if one is next: a name, or a quirk keyword
 * (quirk_keyword) outside any block or procedure; in one, that is
 * DUPLICATED DEFINITION, as fbc says.
 *
 * @param p     the parser
 * @param name  gets the name's token
 * @return      false if no name is next
 */
static bool element_name(parser_t *p, token_t *name) {
    token_t t = lexer_peek(&p->lx);
    if (t.type != TOK_IDENTIFIER && !token_runtime(t.type) && !quirk_keyword(t.type)) {
        return false;
    }
    if (quirk_keyword(t.type) && p->depth > 0) {
        parser_raise(p, BASIC_ERR_DUPLICATED_DEFINITION, t.line);
    }
    *name = lexer_next(&p->lx);
    return true;
}

/**
 * The value of an element written without one: the last value written
 * plus how many elements on it is, or that count alone if none was
 * written yet. Naming the element whose value was written keeps a long
 * ENUM quick to work out.
 *
 * @param p      the parser
 * @param last   the DECL of the last element written with a value, or NULL
 * @param count  how many elements on from it (from the first, without one)
 * @param line   the line, for the nodes
 * @return       the value's expression
 */
static ast_node_t *implicit_value(parser_t *p, const ast_node_t *last, int64_t count,
                                  uint32_t line) {
    ast_node_t *number = parser_node(p, AST_NUMBER, line);
    number->numeric    = TOK_INTEGER;
    number->whole      = count;
    number->number     = (double)count;
    if (!last) {
        return number;
    }

    ast_node_t *name = parser_node(p, AST_NAME, line);
    name->text       = last->text;
    name->length     = last->length;

    ast_node_t *sum = parser_node(p, AST_BINARY, line);
    sum->op         = TOK_PLUS;
    sum->a          = name;
    sum->b          = number;
    return sum;
}

/* Where the elements read so far leave off, for the next one's value. */
typedef struct {
    ast_list_t  list;
    ast_node_t *last;  /* the last element written with a value, or NULL */
    int64_t     count; /* how many elements on from it */
} elements_t;

/**
 * Reads one element: its name, and "=" and its value if written (EXPECTED
 * CONSTANT where no value follows the "="). A name with "$" loses it, as
 * fbc drops it.
 *
 * @param p     the parser
 * @param node  the ENUM
 * @param e     the elements so far, which get it
 * @param name  its name's token
 */
static void element(parser_t *p, const ast_node_t *node, elements_t *e, token_t name) {
    ast_node_t *decl = parser_node(p, AST_DECL, name.line);
    decl->text       = p->lx.source + name.offset;
    decl->length     = name.length;
    decl->op         = node->op;
    decl->c          = node->c;
    decl->flags      = AST_CONSTANT;

    /* A value written restarts the count; else it goes on. */
    if (lexer_optional_match(&p->lx, TOK_EQUAL, NULL)) {
        if (parser_at_statement_end(p) || lexer_peek(&p->lx).type == TOK_COMMA) {
            parser_raise(p, BASIC_ERR_EXPECTED_CONSTANT, name.line);
        }
        decl->b  = rule_expression(p);
        e->last  = decl;
        e->count = 0;
    } else {
        decl->b = implicit_value(p, e->last, e->count, name.line);
    }
    e->count++;
    ast_list_add(&e->list, decl);
}

/**
 * Reads the elements of an ENUM, line by line, up to the END of its END
 * ENUM. A line's elements are separated by commas, and the line must end
 * after them (EXPECTED END-OF-LINE); the source must not end first
 * (EXPECTED 'END ENUM', where the ENUM starts, as for any block here).
 *
 * @param p     the parser
 * @param node  the ENUM, which gets the elements in a
 */
static void enum_body(parser_t *p, ast_node_t *node) {
    elements_t e = { .last = NULL, .count = 0 };
    ast_list_init(&e.list);
    for (;;) {
        parser_skip_separators(p);
        token_t t = lexer_peek(&p->lx);
        if (t.type == TOK_SOURCE_END) {
            parser_raise(p, BASIC_ERR_EXPECTED_END_ENUM, node->line);
        }
        if (t.type == TOK_END) {
            break;
        }

        /* Elements up to the line's end. */
        token_t name;
        while (element_name(p, &name)) {
            element(p, node, &e, name);
            if (!lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
                break;
            }
        }
        if (!parser_at_statement_end(p)) {
            parser_raise(p, BASIC_ERR_EXPECTED_END_OF_LINE, lexer_peek(&p->lx).line);
        }
    }
    node->a = e.list.first;
}

/**
 * Reads END ENUM, after the elements: END of anything else is EXPECTED
 * 'END ENUM', and an ENUM must have an element (AN ENUM, TYPE OR UNION
 * CANNOT BE EMPTY), as fbc says there.
 *
 * @param p     the parser
 * @param node  the ENUM, which gets the line of its END ENUM in number
 */
static void enum_end(parser_t *p, ast_node_t *node) {
    token_t end = lexer_match(&p->lx, TOK_END);
    if (lexer_peek(&p->lx).type != TOK_ENUM) {
        parser_raise(p, BASIC_ERR_EXPECTED_END_ENUM, end.line);
    }
    lexer_next(&p->lx);
    node->number = end.line;
    if (!node->a) {
        parser_raise(p, BASIC_ERR_EMPTY_TYPE, end.line);
    }
}

/**
 * Whether EXPLICIT is next: a name of that spelling, which fbc does not
 * reserve.
 *
 * @param p  the parser
 * @return   true if it is
 */
static bool explicit_next(const parser_t *p) {
    static const ast_node_t word = { .text = "EXPLICIT", .length = 8 };
    token_t                 t    = lexer_peek(&p->lx);
    return t.type == TOK_IDENTIFIER && parser_same_name(&word, p->lx.source + t.offset, t.length);
}

/**
 * Reads an ENUM, up to its END ENUM: its name, if it has one (a name or a
 * keyword FreeBASIC does not reserve, rule_is_type_name), ALIAS "name",
 * which changes nothing here, and EXPLICIT, which a name of that spelling
 * is when no other name comes first. Anything else on its line is SYNTAX,
 * as fbc says.
 *
 * @param p  the parser
 * @return   its ENUM node
 */
ast_node_t *rule_enum(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    if (p->prompt) {
        parser_raise(p, BASIC_ERR_BLOCK_NOT_ALLOWED_AT_READY, t.line);
    }
    ast_node_t *node = parser_node(p, AST_ENUM, t.line);
    node->op         = TOK_INTEGER;
    if (rule_is_type_name(lexer_peek(&p->lx).type)) {
        node->c      = rule_type_name(p, AST_NAME);
        node->text   = node->c->text;
        node->length = node->c->length;
    } else {
        node->c = parser_node(p, AST_NAME, t.line); /* no name: none finds it */
    }

    /* ALIAS "name", then EXPLICIT. */
    token_t alias;
    rule_alias(p, &alias);
    if (explicit_next(p)) {
        lexer_next(&p->lx);
        node->flags |= AST_EXPLICIT;
    }
    if (!parser_at_statement_end(p)) {
        parser_raise(p, BASIC_ERR_SYNTAX, lexer_peek(&p->lx).line);
    }

    enum_body(p, node);
    enum_end(p, node);
    return node;
}
