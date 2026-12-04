/*
 * The declaration rules: DIM, STATIC, REDIM, VAR, CONST, the parameters
 * of SUBs and FUNCTIONs, and TYPE ... END TYPE (docs/basic.md, "Declaring
 * variables", "Arrays", "SUBs and FUNCTIONs", "Records"). Each declared
 * name, and each field of a TYPE, becomes a DECL node.
 */
#include "basic/rules/rules.h"

/* The type names: DOUBLE and STRING, and FreeBASIC's whole-number types,
 * which are accepted and stored as DOUBLE for now. */
static const token_type_t types[] = {
    TOK_DOUBLE, TOK_STRING, TOK_INTEGER,  TOK_LONG,  TOK_LONGINT,  TOK_SHORT,
    TOK_BYTE,   TOK_UBYTE,  TOK_UINTEGER, TOK_ULONG, TOK_ULONGINT, TOK_USHORT,
};

/**
 * Takes a type's name: a keyword, or where name is given also the name of
 * a TYPE ... END TYPE.
 *
 * @param p     the parser
 * @param name  gets the TYPE's NAME node; NULL where only keywords may stand
 * @return      its keyword, such as TOK_DOUBLE, or TOK_IDENTIFIER for a
 *              TYPE; raises SYNTAX if no type is next
 */
token_type_t rule_type(parser_t *p, ast_node_t **name) {
    if (name && lexer_peek(&p->lx).type == TOK_IDENTIFIER) {
        *name = parser_name(p, AST_NAME);
        return TOK_IDENTIFIER;
    }

    token_t t = lexer_next(&p->lx);
    for (size_t i = 0; i < sizeof types / sizeof types[0]; i++) {
        if (types[i] == t.type) {
            return t.type;
        }
    }
    parser_raise(p, BASIC_ERR_SYNTAX, t.line);
}

/**
 * Reads one dimension of an array: "upper", "lower TO upper", or ANY for
 * one sized later.
 *
 * @param p  the parser
 * @return   its RANGE node; without bounds for ANY
 */
static ast_node_t *dimension(parser_t *p) {
    ast_node_t *range = parser_node(p, AST_RANGE, lexer_line(&p->lx));
    if (lexer_optional_match(&p->lx, TOK_ANY, NULL)) {
        return range;
    }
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
 * 1 TO 8)", or "()" or "(ANY, ANY)" for an array sized later. ANY stands
 * for every dimension or for none.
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

    for (const ast_node_t *range = decl->a; range; range = range->next) {
        if (!range->b != !decl->a->b) {
            parser_raise(p, BASIC_ERR_SYNTAX, decl->line);
        }
    }
}

/**
 * Whether the parentheses that follow are the indexes of a record before
 * a ".", as in "rooms(i).list(5)", not an array's dimensions.
 *
 * @param p  the parser, before the "("
 * @return   true if a "." follows the ")"
 */
static bool indexes_follow(parser_t *p) {
    lexer_state_t at    = lexer_save(&p->lx);
    int           depth = 0;
    token_type_t  t;
    do {
        t = lexer_next(&p->lx).type;
        depth += (t == TOK_PAREN_OPEN) - (t == TOK_PAREN_CLOSE);
    } while (depth > 0 && t != TOK_SOURCE_END);
    bool dot = lexer_peek(&p->lx).type == TOK_DOT;
    lexer_restore(&p->lx, at);
    return dot;
}

/**
 * Whether a record's indexes or a "." come next, so a field follows.
 *
 * @param p  the parser
 * @return   true if they do
 */
static bool field_follows(parser_t *p) {
    token_type_t next = lexer_peek(&p->lx).type;
    return next == TOK_DOT || (next == TOK_PAREN_OPEN && indexes_follow(p));
}

/**
 * Reads what a REDIM sizes, up to its dimensions: an array's name, or a
 * record's array field, "rooms(i).list" or ".list" inside a WITH, which
 * the DECL keeps in d (a MEMBER without indexes) and whose name it takes.
 *
 * @param p  the parser
 * @return   the DECL
 */
static ast_node_t *redim_target(parser_t *p) {
    ast_node_t *decl;
    ast_node_t *field;
    if (lexer_peek(&p->lx).type == TOK_DOT) {
        field = rule_with_record(p);
        decl  = parser_node(p, AST_DECL, field->line);
    } else {
        decl = parser_name(p, AST_DECL);
        if (!field_follows(p)) {
            return decl;
        }
        field         = parser_node(p, AST_NAME, decl->line);
        field->text   = decl->text;
        field->length = decl->length;
    }

    /* The record: the name with its indexes, then every field but the last. */
    do {
        field->a = rule_arguments(p, &field->flags);
        lexer_match(&p->lx, TOK_DOT);
        ast_node_t *next = parser_name(p, AST_MEMBER);
        next->b          = field;
        field            = next;
    } while (field_follows(p));

    decl->text   = field->text;
    decl->length = field->length;
    decl->d      = field;
    return decl;
}

/**
 * Reads one name of a DIM or STATIC, with its dimensions, its type unless
 * the statement gave it, and its starting value if any.
 *
 * @param p     the parser
 * @param type  the type given by "DIM AS type", or TOK_NONE
 * @param name  that type's NAME, for a TYPE's name
 * @return      its DECL node
 */
static ast_node_t *dim_name(parser_t *p, token_type_t type, ast_node_t *name) {
    ast_node_t *decl = parser_name(p, AST_DECL);
    dimensions(p, decl);

    /* "DIM AS type a, b" gives the type once; else each name has its own. */
    if (type == TOK_NONE) {
        lexer_match(&p->lx, TOK_AS);
        type = rule_type(p, &name);
    }
    decl->op = type;
    decl->c  = name;
    if (lexer_optional_match(&p->lx, TOK_EQUAL, NULL)) {
        decl->b = rule_expression(p);
    }
    return decl;
}

/**
 * Reads the names of a DIM, or of a TYPE's field statement, in either
 * form: "a AS DOUBLE, b AS STRING" or "AS DOUBLE a, b".
 *
 * @param p  the parser
 * @return   their DECLs, as a list
 */
static ast_node_t *dim_names(parser_t *p) {
    token_type_t type = TOK_NONE;
    ast_node_t  *name = NULL;
    if (lexer_optional_match(&p->lx, TOK_AS, NULL)) {
        type = rule_type(p, &name);
    }

    ast_list_t list;
    ast_list_init(&list);
    do {
        ast_list_add(&list, dim_name(p, type, name));
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    return list.first;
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
    node->a = dim_names(p);
    return node;
}

/**
 * Reads REDIM [PRESERVE] names(dimensions) [AS type], ..., where a name
 * may be a record's array field.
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
        ast_node_t *decl = redim_target(p);
        if (lexer_peek(&p->lx).type != TOK_PAREN_OPEN) {
            parser_unexpected(p);
        }
        dimensions(p, decl);
        if (decl->a && !decl->a->b) {
            parser_raise(p, BASIC_ERR_SYNTAX, decl->line);
        }
        if (lexer_optional_match(&p->lx, TOK_AS, NULL)) {
            decl->op = rule_type(p, &decl->c);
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
            decl->op = rule_type(p, &decl->c);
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
 * Reads one parameter: [BYREF | BYVAL] name [()] AS type. An array is
 * always passed BYREF, and takes neither word (as in FreeBASIC).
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
        if (flags) {
            parser_raise(p, BASIC_ERR_SYNTAX, decl->line);
        }
        decl->flags |= AST_ARRAY;
    }
    lexer_match(&p->lx, TOK_AS);
    decl->op = rule_type(p, &decl->c);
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

/**
 * Reads one statement of a TYPE's fields, in either of DIM's forms:
 * "name [(dimensions)] AS type [= value], ..." or "AS type name [= value],
 * ...". An array field has its bounds, and no starting value.
 *
 * @param p  the parser
 * @return   the fields' DECLs, as a list
 */
static ast_node_t *fields(parser_t *p) {
    ast_node_t *list = dim_names(p);
    for (const ast_node_t *decl = list; decl; decl = decl->next) {
        if ((decl->flags & AST_ARRAY) && (!decl->a || decl->b)) {
            parser_raise(p, BASIC_ERR_SYNTAX, decl->line);
        }
    }
    if (!parser_at_statement_end(p)) {
        parser_unexpected(p);
    }
    return list;
}

/**
 * Adds a list of nodes to the end of another list.
 *
 * @param list   the list
 * @param nodes  the first of the nodes, chained through next
 */
static void add_all(ast_list_t *list, ast_node_t *nodes) {
    while (nodes) {
        ast_node_t *next = nodes->next;
        nodes->next      = NULL;
        ast_list_add(list, nodes);
        nodes = next;
    }
}

/**
 * Reads TYPE name, its fields, and END TYPE; or TYPE name AS type, another
 * name for a type. Like a SUB, a TYPE stands in the program itself, never
 * inside a block, and cannot be typed at READY.
 *
 * @param p  the parser
 * @return   its TYPE node
 */
ast_node_t *rule_type_declaration(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    parser_top_level(p, t.line);
    ast_node_t *node = parser_name(p, AST_TYPE);
    node->line       = t.line;
    if (lexer_optional_match(&p->lx, TOK_AS, NULL)) {
        node->op = rule_type(p, &node->c);
        return node;
    }

    /* The fields, up to END TYPE; a TYPE has at least one. */
    ast_list_t list;
    ast_list_init(&list);
    for (;;) {
        parser_skip_separators(p);
        token_type_t next = lexer_peek(&p->lx).type;
        if (next == TOK_END && lexer_lookahead(&p->lx) == TOK_TYPE) {
            break;
        }
        if (next == TOK_SOURCE_END) {
            parser_raise(p, BASIC_ERR_EXPECTED_END_TYPE, node->line);
        }
        add_all(&list, fields(p));
    }
    if (!list.first) {
        parser_unexpected(p);
    }
    lexer_next(&p->lx);
    lexer_next(&p->lx);
    node->a = list.first;
    return node;
}
