/*
 * The declaration rules: DIM, STATIC, REDIM, VAR, CONST, and the parameters
 * of SUBs and FUNCTIONs (docs/basic.md, "Declaring variables", "Arrays",
 * "SUBs and FUNCTIONs"). Each declared name becomes a DECL node.
 */
#include "basic/rules/rules.h"

/* The type names: DOUBLE and STRING, and FreeBASIC's whole-number types,
 * which are accepted and stored as DOUBLE for now. */
static const token_type_t types[] = {
    TOK_DOUBLE, TOK_STRING, TOK_INTEGER,  TOK_LONG,  TOK_LONGINT,  TOK_SHORT,
    TOK_BYTE,   TOK_UBYTE,  TOK_UINTEGER, TOK_ULONG, TOK_ULONGINT, TOK_USHORT,
};

/**
 * Takes a type's name.
 *
 * @param p  the parser
 * @return   its keyword, such as TOK_DOUBLE; raises SYNTAX if none is next
 */
token_type_t rule_type(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    for (size_t i = 0; i < sizeof types / sizeof types[0]; i++) {
        if (types[i] == t.type) {
            return t.type;
        }
    }
    parser_raise(p, BASIC_ERR_SYNTAX, t.line);
}

/**
 * Reads one dimension of an array: "upper" or "lower TO upper".
 *
 * @param p  the parser
 * @return   its RANGE node
 */
static ast_node_t *dimension(parser_t *p) {
    ast_node_t *range = parser_node(p, AST_RANGE, lexer_line(&p->lx));
    ast_node_t *bound = rule_expression(p);
    if (lexer_optional_match(&p->lx, TOK_TO, NULL)) {
        range->a = bound;
        bound    = rule_expression(p);
    }
    range->b = bound;
    return range;
}

/**
 * Reads an array's dimensions if they follow a name: "(10)", "(1 TO 8,
 * 1 TO 8)", or "()" for an array sized later.
 *
 * @param p     the parser
 * @param decl  the DECL they belong to: gets them, and AST_ARRAY
 */
static void dimensions(parser_t *p, ast_node_t *decl) {
    ast_list_t list;
    ast_list_init(&list);
    if (!lexer_optional_match(&p->lx, TOK_PAREN_OPEN, NULL)) {
        return;
    }
    decl->flags |= AST_ARRAY;

    if (!lexer_optional_match(&p->lx, TOK_PAREN_CLOSE, NULL)) {
        do {
            ast_list_add(&list, dimension(p));
        } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
        lexer_match(&p->lx, TOK_PAREN_CLOSE);
    }
    decl->a = list.first;
}

/**
 * Reads one name of a DIM or STATIC, with its dimensions, its type unless
 * the statement gave it, and its starting value if any.
 *
 * @param p     the parser
 * @param type  the type given by "DIM AS type", or TOK_NONE
 * @return      its DECL node
 */
static ast_node_t *dim_name(parser_t *p, token_type_t type) {
    ast_node_t *decl = parser_name(p, AST_DECL);
    dimensions(p, decl);

    /* "DIM AS type a, b" gives the type once; else each name has its own. */
    if (type == TOK_NONE) {
        lexer_match(&p->lx, TOK_AS);
        type = rule_type(p);
    }
    decl->op = type;
    if (lexer_optional_match(&p->lx, TOK_EQUAL, NULL)) {
        decl->b = rule_expression(p);
    }
    return decl;
}

/**
 * Reads DIM [SHARED] or STATIC, in either form: "DIM a AS DOUBLE, b AS
 * STRING" or "DIM AS DOUBLE a, b".
 *
 * @param p  the parser
 * @return   its DIM node
 */
ast_node_t *rule_dim(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_DIM, t.line);
    if (t.type == TOK_STATIC) {
        node->flags |= AST_STATIC;
    } else if (lexer_optional_match(&p->lx, TOK_SHARED, NULL)) {
        node->flags |= AST_SHARED;
    }

    /* The type once for all names, or with each name. */
    token_type_t type = TOK_NONE;
    if (lexer_optional_match(&p->lx, TOK_AS, NULL)) {
        type = rule_type(p);
    }
    ast_list_t list;
    ast_list_init(&list);
    do {
        ast_list_add(&list, dim_name(p, type));
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    node->a = list.first;
    return node;
}

/**
 * Reads REDIM [PRESERVE] names(dimensions) [AS type], ...
 *
 * @param p  the parser
 * @return   its REDIM node
 */
ast_node_t *rule_redim(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_REDIM, t.line);
    if (lexer_optional_match(&p->lx, TOK_PRESERVE, NULL)) {
        node->flags |= AST_PRESERVE;
    }

    ast_list_t list;
    ast_list_init(&list);
    do {
        ast_node_t *decl = parser_name(p, AST_DECL);
        if (lexer_peek(&p->lx).type != TOK_PAREN_OPEN) {
            parser_unexpected(p);
        }
        dimensions(p, decl);
        if (lexer_optional_match(&p->lx, TOK_AS, NULL)) {
            decl->op = rule_type(p);
        }
        ast_list_add(&list, decl);
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    node->a = list.first;
    return node;
}

/**
 * Reads VAR or CONST: names, each with a value; CONST's may have a type.
 *
 * @param p     the parser
 * @param kind  AST_VAR or AST_CONST
 * @return      its node
 */
static ast_node_t *valued(parser_t *p, ast_kind_t kind) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, kind, t.line);

    ast_list_t list;
    ast_list_init(&list);
    do {
        ast_node_t *decl = parser_name(p, AST_DECL);
        if (kind == AST_CONST && lexer_optional_match(&p->lx, TOK_AS, NULL)) {
            decl->op = rule_type(p);
        }
        lexer_match(&p->lx, TOK_EQUAL);
        decl->b = rule_expression(p);
        ast_list_add(&list, decl);
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    node->a = list.first;
    return node;
}

/**
 * Reads VAR name = value, ...
 *
 * @param p  the parser
 * @return   its VAR node
 */
ast_node_t *rule_var(parser_t *p) {
    return valued(p, AST_VAR);
}

/**
 * Reads CONST name [AS type] = value, ...
 *
 * @param p  the parser
 * @return   its CONST node
 */
ast_node_t *rule_const(parser_t *p) {
    return valued(p, AST_CONST);
}

/**
 * Reads one parameter: [BYREF | BYVAL] name [()] AS type.
 *
 * @param p  the parser
 * @return   its DECL node
 */
static ast_node_t *parameter(parser_t *p) {
    uint32_t flags = 0;
    if (lexer_optional_match(&p->lx, TOK_BYREF, NULL)) {
        flags = AST_BYREF;
    } else if (lexer_optional_match(&p->lx, TOK_BYVAL, NULL)) {
        flags = AST_BYVAL;
    }

    /* An array parameter is written with empty parentheses: list(). */
    ast_node_t *decl = parser_name(p, AST_DECL);
    decl->flags      = flags;
    if (lexer_optional_match(&p->lx, TOK_PAREN_OPEN, NULL)) {
        lexer_match(&p->lx, TOK_PAREN_CLOSE);
        decl->flags |= AST_ARRAY;
    }
    lexer_match(&p->lx, TOK_AS);
    decl->op = rule_type(p);
    return decl;
}

/**
 * Reads a SUB's or FUNCTION's parameters in parentheses, if there are any.
 *
 * @param p  the parser
 * @return   their DECLs, as a list (NULL if there are none)
 */
ast_node_t *rule_parameters(parser_t *p) {
    ast_list_t list;
    ast_list_init(&list);
    if (!lexer_optional_match(&p->lx, TOK_PAREN_OPEN, NULL)) {
        return NULL;
    }

    if (!lexer_optional_match(&p->lx, TOK_PAREN_CLOSE, NULL)) {
        do {
            ast_list_add(&list, parameter(p));
        } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
        lexer_match(&p->lx, TOK_PAREN_CLOSE);
    }
    return list.first;
}
