/*
 * The procedure rule: SUB name [(parameters)] ... END SUB, and FUNCTION
 * name [(parameters)] AS type ... END FUNCTION (docs/basic.md, "SUBs and
 * FUNCTIONs"). They stand in the program itself, never inside a block, and
 * cannot be typed at READY. A member procedure is written SUB Type.name,
 * after DECLARE SUB name in the TYPE.
 */
#include "basic/rules/rules.h"

/**
 * Reads the name of a SUB or FUNCTION: its own, or Type.name for a member
 * procedure, whose TYPE's name then goes to d.
 *
 * @param p     the parser
 * @param kind  AST_SUB or AST_FUNCTION
 * @return      the node
 */
static ast_node_t *procedure_name(parser_t *p, ast_kind_t kind) {
    ast_node_t *node = parser_name(p, kind);
    if (!lexer_optional_match(&p->lx, TOK_DOT, NULL)) {
        return node;
    }
    ast_node_t *owner = parser_node(p, AST_NAME, node->line);
    owner->text       = node->text;
    owner->length     = node->length;

    token_t t    = lexer_match(&p->lx, TOK_IDENTIFIER);
    node->text   = p->lx.source + t.offset;
    node->length = t.length;
    node->d      = owner;
    return node;
}

/**
 * Reads DECLARE CONSTRUCTOR [(parameters)] or DECLARE DESTRUCTOR [()] in a
 * TYPE, after the keyword. A destructor takes no parameters.
 *
 * @param p  the parser
 * @param t  the keyword, already taken
 * @return   its DECLARE node, named after the keyword
 */
static ast_node_t *special_declaration(parser_t *p, token_t t) {
    ast_node_t *node = parser_node(p, AST_DECLARE, t.line);
    node->text       = p->lx.source + t.offset;
    node->length     = t.length;
    node->flags      = t.type == TOK_CONSTRUCTOR ? AST_CONSTRUCTOR : AST_DESTRUCTOR;
    node->a          = rule_parameters(p);
    if (node->a && t.type == TOK_DESTRUCTOR) {
        parser_raise(p, BASIC_ERR_DESTRUCTOR_PARAMETERS, t.line);
    }
    return node;
}

/**
 * Reads DECLARE SUB name [(parameters)] or DECLARE FUNCTION name
 * [(parameters)] AS type in a TYPE: a member procedure, defined later as
 * SUB Type.name; or DECLARE CONSTRUCTOR or DESTRUCTOR.
 *
 * @param p  the parser
 * @return   its DECLARE node
 */
ast_node_t *rule_member_declaration(parser_t *p) {
    lexer_match(&p->lx, TOK_DECLARE);
    token_t t = lexer_peek(&p->lx);
    if (t.type != TOK_SUB && t.type != TOK_FUNCTION && t.type != TOK_CONSTRUCTOR
        && t.type != TOK_DESTRUCTOR) {
        parser_unexpected(p);
    }
    lexer_next(&p->lx);
    if (t.type == TOK_CONSTRUCTOR || t.type == TOK_DESTRUCTOR) {
        return special_declaration(p, t);
    }

    /* A keyword proper is no name for it (FreeBASIC: DUPLICATED DEFINITION). */
    token_t name = lexer_peek(&p->lx);
    if (token_reserved(name.type)) {
        parser_raise(p, BASIC_ERR_DUPLICATED_DEFINITION, name.line);
    }
    ast_node_t *node = parser_name(p, AST_DECLARE);
    node->a          = rule_parameters(p);
    if (t.type == TOK_FUNCTION) {
        lexer_match(&p->lx, TOK_AS);
        node->op = rule_type(p, &node->c);
    }
    return node;
}

/**
 * Reads the head of CONSTRUCTOR Type [(parameters)] or DESTRUCTOR Type
 * [()], after the keyword: a SUB named after the TYPE, whose name is also
 * its owner (d).
 *
 * @param p  the parser
 * @param t  the keyword, already taken
 * @return   its SUB node
 */
static ast_node_t *special_head(parser_t *p, token_t t) {
    ast_node_t *node = parser_name(p, AST_SUB);
    node->line       = t.line;
    node->flags      = t.type == TOK_CONSTRUCTOR ? AST_CONSTRUCTOR : AST_DESTRUCTOR;
    node->d          = parser_node(p, AST_NAME, t.line);
    node->d->text    = node->text;
    node->d->length  = node->length;
    node->a          = rule_parameters(p);
    if (node->a && t.type == TOK_DESTRUCTOR) {
        parser_raise(p, BASIC_ERR_DESTRUCTOR_PARAMETERS, t.line);
    }
    return node;
}

/**
 * The block end and the error for a missing one of a procedure.
 *
 * @param type   its keyword: TOK_SUB, TOK_FUNCTION, TOK_CONSTRUCTOR or
 *               TOK_DESTRUCTOR
 * @param error  gets the error for a missing end
 * @return       its block end
 */
static block_end_t procedure_end(token_type_t type, basic_error_code_t *error) {
    switch (type) {
    case TOK_SUB:
        *error = BASIC_ERR_EXPECTED_END_SUB;
        return BLOCK_END_SUB;
    case TOK_FUNCTION:
        *error = BASIC_ERR_EXPECTED_END_FUNCTION;
        return BLOCK_END_FUNCTION;
    case TOK_CONSTRUCTOR:
        *error = BASIC_ERR_EXPECTED_END_CONSTRUCTOR;
        return BLOCK_END_CONSTRUCTOR;
    default:
        *error = BASIC_ERR_EXPECTED_END_DESTRUCTOR;
        return BLOCK_END_DESTRUCTOR;
    }
}

/**
 * Finds a TYPE read so far by its name.
 *
 * @param p     the parser
 * @param name  the name (a NAME)
 * @return      the TYPE, or NULL if none of the name is above
 */
static const ast_node_t *owner_type(const parser_t *p, const ast_node_t *name) {
    for (const parser_type_t *t = p->types; t; t = t->next) {
        if (parser_same_name(t->type, name->text, name->length)) {
            return t->type;
        }
    }
    return NULL;
}

/**
 * Reads a SUB, FUNCTION, CONSTRUCTOR or DESTRUCTOR, up to its END SUB or
 * the like.
 *
 * @param p  the parser
 * @return   its SUB or FUNCTION node
 */
ast_node_t *rule_procedure(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    parser_top_level(p, t.line);

    /* The name, the parameters, and a FUNCTION's result type. */
    ast_node_t *node;
    if (t.type == TOK_CONSTRUCTOR || t.type == TOK_DESTRUCTOR) {
        node = special_head(p, t);
    } else {
        node       = procedure_name(p, t.type == TOK_SUB ? AST_SUB : AST_FUNCTION);
        node->line = t.line;
        node->a    = rule_parameters(p);
    }
    if (t.type == TOK_FUNCTION) {
        lexer_match(&p->lx, TOK_AS);
        node->op = rule_type(p, &node->c);
    }

    /* The statements, up to the matching END; a member procedure's see
     * its TYPE's fields (parser_own_field). */
    basic_error_code_t unclosed;
    block_end_t        end = procedure_end(t.type, &unclosed);
    p->owner               = node->d ? owner_type(p, node->d) : NULL;
    node->body             = parser_body(p, BLOCK_ENDS(end));
    p->owner               = NULL;
    parser_end_block(p, end, unclosed, node->line);
    return node;
}
