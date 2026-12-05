/*
 * The procedure rule: SUB name [(parameters)] ... END SUB, and FUNCTION
 * name [(parameters)] AS type ... END FUNCTION (docs/basic.md, "SUBs and
 * FUNCTIONs"). They stand in the program itself, never inside a block, and
 * cannot be typed at READY. A member procedure is written SUB Type.name,
 * after DECLARE SUB name in the TYPE; a PROPERTY Type.name is a member SUB
 * (a setter) or, with a result type, a member FUNCTION (a getter).
 *
 * An OPERATOR op (parameters) [AS type] is a FUNCTION, or a SUB without a
 * result type, named after its operator (docs/basic.md, "Operator
 * overloading"). The operators that change their record (+= and the other
 * self versions, LET, CAST, FOR, STEP, NEXT) are members, OPERATOR
 * Type.+= (...), declared in the TYPE; the others stand on their own.
 * The checks fbc makes on the head alone are made here
 * (parser-proc.bas, hCheckOpOvlParams); those that need the types, later.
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
 * Whether a token is an operator of two operands that has a self version
 * (FreeBASIC's cOperator): + and the others, MOD, the logical ones.
 *
 * @param type  the token
 * @return      true for such an operator
 */
static bool binary_operator(token_type_t type) {
    switch (type) {
    case TOK_PLUS:
    case TOK_MINUS:
    case TOK_STAR:
    case TOK_SLASH:
    case TOK_BACKSLASH:
    case TOK_CARET:
    case TOK_AMPERSAND:
    case TOK_MOD:
    case TOK_SHL:
    case TOK_SHR:
    case TOK_AND:
    case TOK_OR:
    case TOK_XOR:
    case TOK_EQV:
    case TOK_IMP:
    case TOK_ANDALSO:
    case TOK_ORELSE:
        return true;
    default:
        return false;
    }
}

/**
 * Whether a token is an operator without a self version: a comparison,
 * NOT, or a function fbc counts as an operator (ABS, LEN and the others).
 *
 * @param type  the token
 * @return      true for such an operator
 */
static bool plain_operator(token_type_t type) {
    switch (type) {
    case TOK_EQUAL:
    case TOK_UNEQUAL:
    case TOK_LESS:
    case TOK_GREATER:
    case TOK_LESS_EQUAL:
    case TOK_GREATER_EQUAL:
    case TOK_NOT:
        return true;
    default:
        return token_operator_function(type);
    }
}

/**
 * The length of a NUL-terminated name.
 *
 * @param text  the name
 * @return      its length
 */
static uint32_t name_length(const char *text) {
    uint32_t n = 0;
    while (text[n]) {
        n++;
    }
    return n;
}

/**
 * Reads the operator an OPERATOR is named by, which names its node: "+",
 * "+=" for a self version (op followed by "="), "LET". A self operator
 * must be a member, any other must not be (OPERATOR MUST BE A MEMBER
 * FUNCTION, OPERATOR CANNOT BE ...); ANDALSO and ORELSE cannot be
 * overloaded (EXPECTED OPERATOR).
 *
 * @param p       the parser
 * @param node    the DECLARE, SUB or FUNCTION
 * @param member  true in a TYPE, or after Type.
 */
static void operator_name(parser_t *p, ast_node_t *node, bool member) {
    token_t t   = lexer_next(&p->lx);
    bool self   = t.type == TOK_LET || t.type == TOK_CAST || t.type == TOK_FOR || t.type == TOK_STEP
                  || t.type == TOK_NEXT;
    bool binary = binary_operator(t.type);
    if (!self && !binary && !plain_operator(t.type)) {
        parser_raise(p, BASIC_ERR_EXPECTED_OPERATOR, t.line);
    }
    if (binary) {
        self = lexer_optional_match(&p->lx, TOK_EQUAL, NULL);
    }
    if (t.type == TOK_ANDALSO || t.type == TOK_ORELSE) {
        parser_raise(p, BASIC_ERR_EXPECTED_OPERATOR, t.line);
    }
    if (self != member) {
        parser_raise(p,
                     self ? BASIC_ERR_OPERATOR_MUST_BE_MEMBER : BASIC_ERR_OPERATOR_CANNOT_BE_MEMBER,
                     t.line);
    }

    node->flags |= AST_OPERATOR | (self ? AST_SELF : 0);
    node->oper   = t.type;
    node->text   = self && binary ? token_self_name(t.type) : token_name(t.type);
    node->length = name_length(node->text);
}

/**
 * How many parameters an OPERATOR takes, as fbc counts them (a member's
 * record not among them): two for an operator of two operands, one for +
 * and - written as signs; one for the self versions and LET; none for
 * CAST; FOR and STEP take the step or not, NEXT the end and maybe the
 * step.
 *
 * @param node  the OPERATOR
 * @param min   gets the fewest
 * @param max   gets the most
 */
static void operator_parameters(const ast_node_t *node, uint32_t *min, uint32_t *max) {
    token_type_t oper       = node->oper;
    bool         self       = node->flags & AST_SELF;
    bool         comparison = oper >= TOK_EQUAL && oper <= TOK_GREATER_EQUAL;
    *min = *max = 1;
    if (oper == TOK_CAST) {
        *min = *max = 0;
    } else if (oper == TOK_FOR || oper == TOK_STEP) {
        *min = 0;
    } else if (oper == TOK_NEXT) {
        *max = 2;
    } else if (!self && (binary_operator(oper) || comparison)) {
        *min = (oper == TOK_PLUS || oper == TOK_MINUS) ? 1 : 2;
        *max = 2;
    }
}

/**
 * Reads what follows an OPERATOR's parameters: the result type, which
 * makes it a FUNCTION; and checks the parameters' count. The self
 * versions, LET, FOR and STEP have none (EXPECTED END-OF-LINE); every
 * other must say it (EXPECTED EXPLICIT RESULT TYPE), NEXT an INTEGER
 * (INVALID RESULT TYPE FOR THIS OPERATOR).
 *
 * @param p     the parser
 * @param node  the DECLARE, SUB or FUNCTION, its parameters read
 */
static void operator_tail(parser_t *p, ast_node_t *node) {
    bool valued = !(node->flags & AST_SELF) || node->oper == TOK_CAST || node->oper == TOK_NEXT;
    bool typed  = lexer_peek(&p->lx).type == TOK_AS;
    if (typed && !valued) {
        parser_raise(p, BASIC_ERR_EXPECTED_END_OF_LINE, node->line);
    }
    if (!typed && valued) {
        parser_raise(p, BASIC_ERR_EXPECTED_RESULT_TYPE, node->line);
    }
    if (typed) {
        lexer_next(&p->lx);
        node->op = rule_type(p, &node->c);
        if (node->kind == AST_SUB) {
            node->kind = AST_FUNCTION;
        }
    }

    uint32_t min, max, count = ast_list_count(node->a);
    operator_parameters(node, &min, &max);
    if (count < min || count > max) {
        parser_raise(p, BASIC_ERR_ARGUMENT_COUNT_MISMATCH, node->line);
    }
    if (node->oper == TOK_NEXT && node->op != TOK_INTEGER) {
        parser_raise(p, BASIC_ERR_INVALID_RESULT_TYPE, node->line);
    }
}

/**
 * Reads DECLARE OPERATOR op [(parameters)] [AS type], after OPERATOR. No
 * member OPERATOR may be STATIC (THIS OPERATOR CANNOT BE STATIC).
 *
 * @param p          the parser
 * @param t          OPERATOR, already taken
 * @param member     true in a TYPE
 * @param is_static  true after DECLARE STATIC
 * @return        its DECLARE node
 */
static ast_node_t *operator_declaration(parser_t *p, token_t t, bool member, bool is_static) {
    ast_node_t *node = parser_node(p, AST_DECLARE, t.line);
    operator_name(p, node, member);
    if (is_static) {
        parser_raise(p, BASIC_ERR_OPERATOR_CANNOT_BE_STATIC, t.line);
    }
    node->a = rule_parameters(p);
    operator_tail(p, node);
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
 * Reads a PROPERTY's result type, if it has one, which makes it a getter,
 * and checks its parameter count: a getter takes none, or one if indexed;
 * a setter one, or two if indexed (FreeBASIC's hCheckPropParams).
 *
 * @param p     the parser
 * @param node  the DECLARE, SUB or FUNCTION, its parameters read
 * @param line  the line of its keyword, for errors
 */
static void property_tail(parser_t *p, ast_node_t *node, uint32_t line) {
    node->flags |= AST_PROPERTY;
    uint32_t count = ast_list_count(node->a);
    if (lexer_optional_match(&p->lx, TOK_AS, NULL)) {
        node->op = rule_type(p, &node->c);
        if (node->kind == AST_SUB) {
            node->kind = AST_FUNCTION;
        }
        if (count > 1) {
            parser_raise(p, BASIC_ERR_PROPERTY_GET_PARAMETERS, line);
        }
    } else if (count < 1 || count > 2) {
        parser_raise(p, BASIC_ERR_PROPERTY_SET_PARAMETERS, line);
    }
}

/**
 * Reads DECLARE SUB name [(parameters)], DECLARE FUNCTION name
 * [(parameters)] AS type, DECLARE PROPERTY name [(parameters)] [AS type]
 * or DECLARE OPERATOR op [(parameters)] [AS type]; in a TYPE, a member
 * procedure, defined later as SUB Type.name, or DECLARE CONSTRUCTOR or
 * DESTRUCTOR. A member SUB or FUNCTION may be STATIC (flag STATIC): it
 * has no THIS. A PROPERTY, constructor or destructor cannot be (MEMBER
 * CANNOT BE STATIC).
 *
 * @param p       the parser
 * @param member  true in a TYPE
 * @return        its DECLARE node
 */
static ast_node_t *declaration(parser_t *p, bool member) {
    lexer_match(&p->lx, TOK_DECLARE);
    bool    is_static = member && lexer_optional_match(&p->lx, TOK_STATIC, NULL);
    token_t t         = lexer_peek(&p->lx);
    if (t.type != TOK_SUB && t.type != TOK_FUNCTION && t.type != TOK_CONSTRUCTOR
        && t.type != TOK_DESTRUCTOR && t.type != TOK_PROPERTY && t.type != TOK_OPERATOR) {
        parser_unexpected(p);
    }
    if (is_static
        && (t.type == TOK_CONSTRUCTOR || t.type == TOK_DESTRUCTOR || t.type == TOK_PROPERTY)) {
        parser_raise(p, BASIC_ERR_MEMBER_CANNOT_BE_STATIC, t.line);
    }
    lexer_next(&p->lx);
    if (t.type == TOK_CONSTRUCTOR || t.type == TOK_DESTRUCTOR) {
        return special_declaration(p, t);
    }
    if (t.type == TOK_OPERATOR) {
        return operator_declaration(p, t, member, is_static);
    }

    /* A keyword proper is no name for it (FreeBASIC: DUPLICATED DEFINITION). */
    token_t name = lexer_peek(&p->lx);
    if (token_reserved(name.type)) {
        parser_raise(p, BASIC_ERR_DUPLICATED_DEFINITION, name.line);
    }
    ast_node_t *node = parser_name(p, AST_DECLARE);
    node->a          = rule_parameters(p);
    if (t.type == TOK_PROPERTY) {
        property_tail(p, node, t.line);
    } else if (t.type == TOK_FUNCTION) {
        lexer_match(&p->lx, TOK_AS);
        node->op = rule_type(p, &node->c);
    }
    node->flags |= is_static ? AST_STATIC : 0;
    return node;
}

/**
 * Reads a member procedure's DECLARE in a TYPE.
 *
 * @param p  the parser
 * @return   its DECLARE node
 */
ast_node_t *rule_member_declaration(parser_t *p) {
    return declaration(p, true);
}

/**
 * Reads DECLARE SUB name [(parameters)], DECLARE FUNCTION name
 * [(parameters)] AS type or DECLARE OPERATOR op (...) in the program
 * itself: a SUB, FUNCTION or OPERATOR defined later, maybe after it is
 * called.
 *
 * @param p  the parser
 * @return   its DECLARE node
 */
ast_node_t *rule_declare(parser_t *p) {
    if (p->prompt) {
        parser_raise(p, BASIC_ERR_BLOCK_NOT_ALLOWED_AT_READY, lexer_peek(&p->lx).line);
    }
    token_type_t t = lexer_lookahead(&p->lx);
    if (t != TOK_SUB && t != TOK_FUNCTION && t != TOK_OPERATOR) {
        lexer_next(&p->lx);
        parser_unexpected(p);
    }
    return declaration(p, false);
}

/**
 * Whether a keyword starts a procedure: SUB, FUNCTION, PROPERTY,
 * OPERATOR, CONSTRUCTOR or DESTRUCTOR.
 *
 * @param type  the keyword's token type
 * @return      true if it does
 */
bool rule_is_procedure(token_type_t type) {
    return type == TOK_SUB || type == TOK_FUNCTION || type == TOK_PROPERTY || type == TOK_OPERATOR
           || type == TOK_CONSTRUCTOR || type == TOK_DESTRUCTOR;
}

/**
 * Reads PRIVATE or PUBLIC before a SUB, FUNCTION or other procedure, a
 * TYPE, DIM, REDIM, STATIC, VAR or CONST: in FreeBASIC it says whether
 * other modules see the name, which one program alone never shows. As
 * there, it stands only in the main program, outside any block.
 *
 * @param p  the parser
 * @return   the statement's node
 */
ast_node_t *rule_linkage(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    if (p->depth > 0) {
        parser_raise(p,
                     p->procedure ? BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS
                                  : BASIC_ERR_ILLEGAL_INSIDE_COMPOUND,
                     t.line);
    }
    token_type_t next = lexer_peek(&p->lx).type;
    if (rule_is_procedure(next)) {
        return rule_procedure(p);
    }
    switch (next) {
    case TOK_TYPE:
    case TOK_DIM:
    case TOK_REDIM:
    case TOK_STATIC:
    case TOK_VAR:
    case TOK_CONST:
        return parser_statement(p);
    default:
        parser_unexpected(p);
    }
}

/**
 * Reads the head of OPERATOR [Type.]op [(parameters)] [AS type], after
 * the keyword: a SUB, or a FUNCTION with a result type, whose TYPE's name
 * for a member goes to d.
 *
 * @param p  the parser
 * @param t  OPERATOR, already taken
 * @return   its node
 */
static ast_node_t *operator_head(parser_t *p, token_t t) {
    ast_node_t *node = parser_node(p, AST_SUB, t.line);
    if (lexer_peek(&p->lx).type == TOK_IDENTIFIER) {
        node->d = parser_name(p, AST_NAME);
        lexer_match(&p->lx, TOK_DOT);
    }
    operator_name(p, node, node->d != NULL);
    node->a = rule_parameters(p);
    operator_tail(p, node);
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
 * @param type   its keyword: TOK_SUB, TOK_FUNCTION, TOK_CONSTRUCTOR,
 *               TOK_DESTRUCTOR, TOK_PROPERTY or TOK_OPERATOR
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
    case TOK_PROPERTY:
        *error = BASIC_ERR_EXPECTED_END_PROPERTY;
        return BLOCK_END_PROPERTY;
    case TOK_OPERATOR:
        *error = BASIC_ERR_EXPECTED_END_OPERATOR;
        return BLOCK_END_OPERATOR;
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
 * Reads a SUB, FUNCTION, CONSTRUCTOR, DESTRUCTOR, PROPERTY or OPERATOR, up
 * to its END SUB or the like. One written STATIC must be a member
 * procedure (STATIC USED ON NON-MEMBER PROCEDURE), and gets flag STATIC.
 *
 * @param p          the parser
 * @param is_static  true after STATIC
 * @return           its SUB or FUNCTION node
 */
static ast_node_t *procedure(parser_t *p, bool is_static) {
    token_t t = lexer_next(&p->lx);
    parser_top_level(p, t.line);

    /* The name, the parameters, and a FUNCTION's result type. */
    ast_node_t *node;
    if (t.type == TOK_CONSTRUCTOR || t.type == TOK_DESTRUCTOR) {
        node = special_head(p, t);
    } else if (t.type == TOK_OPERATOR) {
        node = operator_head(p, t);
    } else {
        node       = procedure_name(p, t.type == TOK_FUNCTION ? AST_FUNCTION : AST_SUB);
        node->line = t.line;
        node->a    = rule_parameters(p);
    }
    if (t.type == TOK_FUNCTION) {
        lexer_match(&p->lx, TOK_AS);
        node->op = rule_type(p, &node->c);
    } else if (t.type == TOK_PROPERTY) {
        property_tail(p, node, t.line);
    }
    if (is_static && !node->d) {
        parser_raise(p, BASIC_ERR_STATIC_NON_MEMBER, t.line);
    }
    node->flags |= is_static ? AST_STATIC : 0;

    /* The statements, up to the matching END; a member procedure's see
     * its TYPE's fields (parser_own_field). */
    basic_error_code_t unclosed;
    block_end_t        end = procedure_end(t.type, &unclosed);
    p->owner               = node->d ? owner_type(p, node->d) : NULL;
    p->procedure           = true;
    node->body             = parser_body(p, BLOCK_ENDS(end));
    p->procedure           = false;
    p->owner               = NULL;
    parser_end_block(p, end, unclosed, node->line);
    return node;
}

/**
 * Reads a SUB, FUNCTION, CONSTRUCTOR, DESTRUCTOR, PROPERTY or OPERATOR, up
 * to its END SUB or the like.
 *
 * @param p  the parser
 * @return   its SUB or FUNCTION node
 */
ast_node_t *rule_procedure(parser_t *p) {
    return procedure(p, false);
}

/**
 * Reads STATIC SUB Type.name ... END SUB, or another member procedure
 * after STATIC: one its TYPE declares STATIC.
 *
 * @param p  the parser
 * @return   its SUB or FUNCTION node
 */
ast_node_t *rule_static_procedure(parser_t *p) {
    lexer_match(&p->lx, TOK_STATIC);
    return procedure(p, true);
}
