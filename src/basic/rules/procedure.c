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
 * Reads DECLARE SUB name [(parameters)] or DECLARE FUNCTION name
 * [(parameters)] AS type in a TYPE: a member procedure, defined later as
 * SUB Type.name.
 *
 * @param p  the parser
 * @return   its DECLARE node
 */
ast_node_t *rule_member_declaration(parser_t *p) {
    lexer_match(&p->lx, TOK_DECLARE);
    token_type_t kind = lexer_peek(&p->lx).type;
    if (kind != TOK_SUB && kind != TOK_FUNCTION) {
        parser_unexpected(p);
    }
    lexer_next(&p->lx);

    ast_node_t *node = parser_name(p, AST_DECLARE);
    node->a          = rule_parameters(p);
    if (kind == TOK_FUNCTION) {
        lexer_match(&p->lx, TOK_AS);
        node->op = rule_type(p, &node->c);
    }
    return node;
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
 * Reads a SUB or FUNCTION, up to its END SUB or END FUNCTION.
 *
 * @param p  the parser
 * @return   its SUB or FUNCTION node
 */
ast_node_t *rule_procedure(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    parser_top_level(p, t.line);

    /* The name, the parameters, and a FUNCTION's result type. */
    bool        sub  = t.type == TOK_SUB;
    ast_node_t *node = procedure_name(p, sub ? AST_SUB : AST_FUNCTION);
    node->line       = t.line;
    node->a          = rule_parameters(p);
    if (!sub) {
        lexer_match(&p->lx, TOK_AS);
        node->op = rule_type(p, &node->c);
    }

    /* The statements, up to the matching END; a member procedure's see
     * its TYPE's fields (parser_own_field). */
    p->owner        = node->d ? owner_type(p, node->d) : NULL;
    block_end_t end = sub ? BLOCK_END_SUB : BLOCK_END_FUNCTION;
    node->body      = parser_body(p, BLOCK_ENDS(end));
    p->owner        = NULL;
    parser_end_block(p, end, sub ? BASIC_ERR_EXPECTED_END_SUB : BASIC_ERR_EXPECTED_END_FUNCTION,
                     node->line);
    return node;
}
