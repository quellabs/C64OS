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
#include "basic/numeric.h"
#include "basic/rules/rules.h"
#include "lib/lib.h"

/**
 * Makes the NAME of what a procedure's name is inside, from the name read
 * so far: a TYPE's or a namespace's, inside the one before it, if any.
 *
 * @param p      the parser
 * @param named  the node with the name read so far
 * @param outer  the NAME of what that is inside, or NULL
 * @return       the NAME, with outer in b
 */
static ast_node_t *qualifier(parser_t *p, const ast_node_t *named, ast_node_t *outer) {
    ast_node_t *name = parser_node(p, AST_NAME, named->line);
    name->text       = named->text;
    name->length     = named->length;
    name->b          = outer;
    return name;
}

/**
 * Raises fbc's error if no name follows SUB, FUNCTION or DECLARE SUB:
 * EXPECTED IDENTIFIER (SUB (), DECLARE FUNCTION 5), or DUPLICATED
 * DEFINITION for a keyword (SUB print, SUB defined); a run-time
 * procedure's name is one (parser_name_token).
 *
 * @param p  the parser, before the name
 */
static void expect_procedure_name(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (t.type != TOK_IDENTIFIER && t.type < TOK_KEYWORD_FIRST) {
        parser_raise(p, BASIC_ERR_EXPECTED_IDENTIFIER, t.line);
    }
    if (t.type >= TOK_KEYWORD_FIRST && !token_runtime(t.type)) {
        parser_raise(p, BASIC_ERR_DUPLICATED_DEFINITION, t.line);
    }
}

/**
 * Reads the name of a SUB or FUNCTION: its own, or Type.name for a member
 * procedure, whose TYPE's name then goes to d; Space.name for one of a
 * namespace's, or Space.Type.name, where d has the namespace's NAME in b. One of file.bi's functions,
 * once it is included, has a DECLARE there it does not match, as fbc says.
 *
 * @param p        the parser
 * @param keyword  SUB, FUNCTION or PROPERTY: a FUNCTION's node is a
 *                 FUNCTION, any other's a SUB
 * @return         the node
 */
static ast_node_t *procedure_name(parser_t *p, token_type_t keyword) {
    ast_kind_t kind = keyword == TOK_FUNCTION ? AST_FUNCTION : AST_SUB;
    token_t    t    = lexer_peek(&p->lx);
    if (token_declared(t.type)) {
        parser_raise(p, BASIC_ERR_RETURN_TYPE_MISMATCH, t.line); /* SUB filelen */
    }
    expect_procedure_name(p);
    parser_expect_unmarked(p, BASIC_ERR_DUPLICATED_DEFINITION);
    ast_node_t *node = parser_name(p, kind);
    while (lexer_optional_match(&p->lx, TOK_DOT, NULL)) {
        node->d = qualifier(p, node, node->d);

        /* A member's name takes no suffix either (SUB T.m%); it may be a
         * quirk keyword (SUB T.get). */
        rule_expect_unsuffixed(p, keyword);
        token_t name = parser_member_token(p);
        node->text   = p->lx.source + name.offset;
        node->length = name.length;
    }
    return node;
}

/**
 * Reads ALIAS "name" after a procedure's name, if it is there: the name
 * the linker would know it by, which here only has to match its DECLARE's
 * (collect_procedures). It may not be empty (ALIAS NAME STRING IS EMPTY).
 *
 * @param p     the parser
 * @param node  the SUB, FUNCTION or DECLARE, whose b it fills in
 */
static void alias_attribute(parser_t *p, ast_node_t *node) {
    token_t name;
    if (rule_alias(p, &name)) {
        node->b->text   = p->lx.source + name.offset;
        node->b->length = name.length;
    }
}

/**
 * Reads ALIAS "name", if it is there, as fbc does (cAliasAttribute): the
 * name must be a string (SYNTAX), and not empty (ALIAS NAME STRING IS
 * EMPTY).
 *
 * @param p     the parser
 * @param name  gets the string's token
 * @return      false if no ALIAS is next
 */
bool rule_alias(parser_t *p, token_t *name) {
    if (!lexer_optional_match(&p->lx, TOK_ALIAS, NULL)) {
        return false;
    }
    *name = lexer_peek(&p->lx);
    if (name->type != TOK_STRING_LITERAL) {
        parser_raise(p, BASIC_ERR_SYNTAX, name->line);
    }
    lexer_next(&p->lx);
    if (name->length == 0) {
        parser_raise(p, BASIC_ERR_EMPTY_ALIAS, name->line);
    }
    return true;
}

/**
 * Reads what may follow a procedure's name, in fbc's order: a calling
 * convention (CDECL, STDCALL or PASCAL), OVERLOAD, in a DECLARE LIB
 * "name" (rule_lib), and ALIAS "name". The
 * first and the last go to b, a STRING: op the convention (TOK_NONE if
 * none is written), text the ALIAS. OVERLOAD lets other SUBs and
 * FUNCTIONs of the name follow, each taking other parameters
 * (collect_procedures); a member procedure is overloaded without it.
 *
 * @param p     the parser
 * @param node  the SUB, FUNCTION or DECLARE
 */
static void procedure_attributes(parser_t *p, ast_node_t *node) {
    node->b     = parser_node(p, AST_STRING, node->line);
    node->b->op = TOK_NONE;
    token_t t   = lexer_peek(&p->lx);
    if (t.type == TOK_CDECL || t.type == TOK_STDCALL || t.type == TOK_PASCAL) {
        node->b->op = t.type;
        lexer_next(&p->lx);
    }
    if (lexer_optional_match(&p->lx, TOK_OVERLOAD, NULL)) {
        node->flags |= AST_OVERLOAD;
    }
    if (node->kind == AST_DECLARE) {
        rule_lib(p);
    }
    alias_attribute(p, node);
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
 * Checks that the parameters fbc checks of an OPERATOR or PROPERTY have
 * no value to pass when left out (PARAMETER CANNOT BE OPTIONAL): all of a
 * PROPERTY's; an OPERATOR's operands, but of a member one only the first
 * after its record, and none of LET's (hCheckOpOvlParams counts the
 * record as the first parameter).
 *
 * @param p     the parser
 * @param node  the DECLARE, SUB or FUNCTION, its parameters read
 */
static void expect_required(parser_t *p, const ast_node_t *node) {
    uint32_t checked = UINT32_MAX;
    if (node->flags & AST_SELF) {
        checked = node->oper == TOK_LET ? 0 : 1;
    } else if (node->flags & AST_OPERATOR) {
        checked = 2;
    }
    for (const ast_node_t *param = node->a; param && checked--; param = param->next) {
        if (param->b) {
            parser_raise(p, BASIC_ERR_PARAMETER_NOT_OPTIONAL, node->line);
        }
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
        rule_result_type(p, node);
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
    expect_required(p, node);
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
    procedure_attributes(p, node);
    node->a = rule_parameters(p);
    operator_tail(p, node);
    return node;
}

/**
 * Reads what follows a constructor's or destructor's keyword (and TYPE's
 * name), and marks it as one: OVERLOAD, then the parameters. A destructor
 * takes none.
 *
 * @param p     the parser
 * @param node  the DECLARE or SUB
 * @param t     the keyword
 */
static void special_parameters(parser_t *p, ast_node_t *node, token_t t) {
    node->flags |= t.type == TOK_CONSTRUCTOR ? AST_CONSTRUCTOR : AST_DESTRUCTOR;
    procedure_attributes(p, node);
    node->a = rule_parameters(p);
    if (node->a && t.type == TOK_DESTRUCTOR) {
        parser_raise(p, BASIC_ERR_DESTRUCTOR_PARAMETERS, t.line);
    }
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
    special_parameters(p, node, t);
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
        rule_result_type(p, node);
        if (node->kind == AST_SUB) {
            node->kind = AST_FUNCTION;
        }
        if (count > 1) {
            parser_raise(p, BASIC_ERR_PROPERTY_GET_PARAMETERS, line);
        }
    } else if (count < 1 || count > 2) {
        parser_raise(p, BASIC_ERR_PROPERTY_SET_PARAMETERS, line);
    }
    expect_required(p, node);
}

/**
 * Reads ABSTRACT or VIRTUAL before a member procedure's keyword, if one
 * is there: only in a TYPE that extends OBJECT, whose records know their
 * TYPE (METHOD DECLARED VIRTUAL, BUT UDT DOES NOT EXTEND OBJECT).
 *
 * @param p     the parser
 * @param rtti  true in a TYPE that extends OBJECT
 * @return      AST_VIRTUAL, with AST_ABSTRACT for ABSTRACT; 0 for none
 */
static uint32_t virtual_attribute(parser_t *p, bool rtti) {
    token_t t = lexer_peek(&p->lx);
    if (t.type != TOK_VIRTUAL && t.type != TOK_ABSTRACT) {
        return 0;
    }
    lexer_next(&p->lx);
    bool abstract = t.type == TOK_ABSTRACT;
    if (!rtti) {
        parser_raise(p, abstract ? BASIC_ERR_ABSTRACT_WITHOUT_RTTI : BASIC_ERR_VIRTUAL_WITHOUT_RTTI,
                     t.line);
    }
    return abstract ? AST_VIRTUAL | AST_ABSTRACT : AST_VIRTUAL;
}

/**
 * Checks VIRTUAL, ABSTRACT and CONST against the procedure they are
 * written on, as in FreeBASIC (hDisallowVirtualCtor and the others): no
 * constructor may be VIRTUAL or ABSTRACT, no destructor ABSTRACT; neither
 * is CONST, as each must change its record (CONST USED ON CONSTRUCTOR
 * (NOT NEEDED) and the like).
 *
 * @param p      the parser
 * @param flags  AST_VIRTUAL, AST_ABSTRACT and AST_CONST_SELF as written
 * @param t      the procedure's keyword
 */
static void expect_virtual_allowed(parser_t *p, uint32_t flags, token_t t) {
    bool abstract = flags & AST_ABSTRACT;
    if ((flags & AST_VIRTUAL) && t.type == TOK_CONSTRUCTOR) {
        parser_raise(p, abstract ? BASIC_ERR_ABSTRACT_CONSTRUCTOR : BASIC_ERR_VIRTUAL_CONSTRUCTOR,
                     t.line);
    }
    if (abstract && t.type == TOK_DESTRUCTOR) {
        parser_raise(p, BASIC_ERR_ABSTRACT_DESTRUCTOR, t.line);
    }
    if ((flags & AST_CONST_SELF) && (t.type == TOK_CONSTRUCTOR || t.type == TOK_DESTRUCTOR)) {
        parser_raise(
            p, t.type == TOK_CONSTRUCTOR ? BASIC_ERR_CONST_CONSTRUCTOR : BASIC_ERR_CONST_DESTRUCTOR,
            t.line);
    }
}

/**
 * Reads OVERRIDE after a member procedure's DECLARE, if it is there: a
 * word FreeBASIC does not reserve, which says the procedure overrides a
 * VIRTUAL one of a base (checked by collect_types).
 *
 * @param p  the parser
 * @return   AST_OVERRIDE, or 0 if it is not there
 */
static uint32_t override_attribute(parser_t *p) {
    static const char word[] = "OVERRIDE";
    token_t           t      = lexer_peek(&p->lx);
    if (t.type != TOK_IDENTIFIER || t.length != sizeof word - 1) {
        return 0;
    }
    for (uint32_t i = 0; i < t.length; i++) {
        char c = p->lx.source[t.offset + i];
        if ((c >= 'a' && c <= 'z' ? (char)(c - 32) : c) != word[i]) {
            return 0;
        }
    }
    lexer_next(&p->lx);
    return AST_OVERRIDE;
}

/**
 * Raises fbc's error for a SUB or FUNCTION named with "$" (f$): INVALID
 * CHARACTER for a SUB; for a FUNCTION, which "$" would give its type,
 * SYNTAX at an AS that gives one, else DEFAULT TYPES OR SUFFIXES ....
 *
 * @param p        the parser, before the name
 * @param keyword  the procedure's keyword
 */
void rule_expect_unsuffixed(parser_t *p, token_type_t keyword) {
    token_t name = lexer_peek(&p->lx);
    if (!name.suffixed || (keyword != TOK_SUB && keyword != TOK_FUNCTION)) {
        return;
    }
    if (keyword == TOK_SUB) {
        parser_raise(p, BASIC_ERR_INVALID_CHARACTER, name.line);
    }
    lexer_next(&p->lx);
    rule_parameters(p);
    token_t after = lexer_peek(&p->lx);
    parser_raise(p, after.type == TOK_AS ? BASIC_ERR_SYNTAX : BASIC_ERR_DEFAULT_TYPES, after.line);
}

/**
 * Takes the AS before a FUNCTION's result type. Anything else there is
 * DEFAULT TYPES OR SUFFIXES ..., as fbc says of a FUNCTION without a
 * type (FUNCTION f ~ too).
 *
 * @param p  the parser
 */
static void result_as(parser_t *p) {
    token_type_t next = lexer_peek(&p->lx).type;
    if (!lexer_halted(&p->lx) && next != TOK_AS && next != TOK_BAD) {
        parser_raise(p, BASIC_ERR_DEFAULT_TYPES, lexer_line(&p->lx));
    }
    lexer_match(&p->lx, TOK_AS);
}

/**
 * Reads the rest of DECLARE SUB name [(parameters)], DECLARE FUNCTION name
 * [(parameters)] AS type or DECLARE PROPERTY name [(parameters)] [AS
 * type], after the keyword.
 *
 * @param p       the parser
 * @param t       the keyword, already taken
 * @param member  true in a TYPE, where a quirk keyword may be the name
 *                (parser_at_member_keyword)
 * @return        its DECLARE node
 */
static ast_node_t *named_declaration(parser_t *p, token_t t, bool member) {
    /* A keyword proper is no name for it (FreeBASIC: DUPLICATED DEFINITION),
     * nor is one of file.bi's functions once declared (runtime_declaration). */
    token_t name = lexer_peek(&p->lx);
    if (token_reserved(name.type) || (!member && token_declared(name.type))) {
        parser_raise(p, BASIC_ERR_DUPLICATED_DEFINITION, name.line);
    }
    rule_expect_unsuffixed(p, t.type);
    if (!member || !parser_at_member_keyword(p)) {
        expect_procedure_name(p);
        parser_expect_unmarked(p, BASIC_ERR_EXPECTED_IDENTIFIER);
    }
    name             = parser_member_token(p);
    ast_node_t *node = parser_node(p, AST_DECLARE, name.line);
    node->text       = p->lx.source + name.offset;
    node->length     = name.length;
    procedure_attributes(p, node);
    node->a = rule_parameters(p);
    if (t.type == TOK_PROPERTY) {
        property_tail(p, node, t.line);
    } else if (t.type == TOK_FUNCTION) {
        result_as(p);
        rule_result_type(p, node);
    }
    return node;
}

/**
 * Whether a DECLARE is FreeBASIC's own of one of file.bi's functions: a
 * FUNCTION of that name whose ALIAS is the run-time library's name for it,
 * as file.bi has them (DECLARE FUNCTION FileCopy ALIAS "fb_FileCopy" ...).
 * In fbc that makes the library's function known; here it makes the
 * built-in one a keyword from then on (lexer_declare). Declared again, it
 * is a DUPLICATED DEFINITION, as in fbc (named_declaration).
 *
 * @param p     the parser
 * @param t     SUB or FUNCTION
 * @param node  the DECLARE, as read
 * @return      true if it is one: the DECLARE has done its work
 */
static bool runtime_declaration(parser_t *p, token_t t, const ast_node_t *node) {
    token_type_t type  = token_keyword(node->text, node->length);
    const char  *alias = token_runtime_alias(type);
    if (!alias || t.type != TOK_FUNCTION || node->b->length != strlen(alias)
        || memcmp(node->b->text, alias, node->b->length) != 0) {
        return false;
    }
    lexer_declare(&p->lx, type);
    return true;
}

/**
 * Reads DECLARE SUB name [(parameters)], DECLARE FUNCTION name
 * [(parameters)] AS type, DECLARE PROPERTY name [(parameters)] [AS type]
 * or DECLARE OPERATOR op [(parameters)] [AS type]; in a TYPE, a member
 * procedure, defined later as SUB Type.name, or DECLARE CONSTRUCTOR or
 * DESTRUCTOR. A member SUB or FUNCTION may be STATIC (flag STATIC): it
 * has no THIS. A PROPERTY, constructor or destructor cannot be (MEMBER
 * CANNOT BE STATIC). One that is not STATIC may be CONST (flag
 * CONST_SELF: its THIS is CONST), then VIRTUAL or ABSTRACT, in that
 * order (fbc's cMethodAttributes: SYNTAX for any other), and be followed
 * by OVERRIDE.
 *
 * @param p       the parser
 * @param member  true in a TYPE
 * @param rtti    true in a TYPE that extends OBJECT
 * @return        its DECLARE node; NULL for one of file.bi's functions
 *                (runtime_declaration)
 */
static ast_node_t *declaration(parser_t *p, bool member, bool rtti) {
    lexer_match(&p->lx, TOK_DECLARE);
    bool     is_static = member && lexer_optional_match(&p->lx, TOK_STATIC, NULL);
    bool     is_const  = member && !is_static && lexer_optional_match(&p->lx, TOK_CONST, NULL);
    uint32_t flags     = member && !is_static ? virtual_attribute(p, rtti) : 0;
    token_t  t         = lexer_peek(&p->lx);
    flags |= is_const ? AST_CONST_SELF : 0;
    if (t.type != TOK_SUB && t.type != TOK_FUNCTION && t.type != TOK_CONSTRUCTOR
        && t.type != TOK_DESTRUCTOR && t.type != TOK_PROPERTY && t.type != TOK_OPERATOR) {
        parser_unexpected(p);
    }
    if (is_static
        && (t.type == TOK_CONSTRUCTOR || t.type == TOK_DESTRUCTOR || t.type == TOK_PROPERTY)) {
        parser_raise(p, BASIC_ERR_MEMBER_CANNOT_BE_STATIC, t.line);
    }
    expect_virtual_allowed(p, flags, t);
    lexer_next(&p->lx);

    /* The head, as its keyword has it, then what follows it; its
     * parameters are a prototype's (parameter_name). */
    ast_node_t *node;
    p->prototype = true;
    if (t.type == TOK_CONSTRUCTOR || t.type == TOK_DESTRUCTOR) {
        node = special_declaration(p, t);
    } else if (t.type == TOK_OPERATOR) {
        node = operator_declaration(p, t, member, is_static);
    } else {
        node = named_declaration(p, t, member);
    }
    p->prototype = false;
    if (t.type != TOK_CONSTRUCTOR && t.type != TOK_DESTRUCTOR && t.type != TOK_OPERATOR && !member
        && runtime_declaration(p, t, node)) {
        return NULL;
    }
    node->flags |= flags | (is_static ? AST_STATIC : 0) | (member ? override_attribute(p) : 0);
    return node;
}

/**
 * Reads a member procedure's DECLARE in a TYPE.
 *
 * @param p     the parser
 * @param rtti  true in a TYPE that extends OBJECT
 * @return      its DECLARE node
 */
ast_node_t *rule_member_declaration(parser_t *p, bool rtti) {
    p->member        = true;
    ast_node_t *node = declaration(p, true, rtti);
    p->member        = false;
    p->hidden        = NULL;
    return node;
}

/**
 * Reads DECLARE SUB name [(parameters)], DECLARE FUNCTION name
 * [(parameters)] AS type or DECLARE OPERATOR op (...) in the program
 * itself: a SUB, FUNCTION or OPERATOR defined later, maybe after it is
 * called.
 *
 * @param p  the parser
 * @return   its DECLARE node; NULL for one of file.bi's functions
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
    return declaration(p, false, false);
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
    while (lexer_peek(&p->lx).type == TOK_IDENTIFIER) {
        ast_node_t *name = parser_name(p, AST_NAME);
        name->b          = node->d; /* Space.Type.+= */
        node->d          = name;
        lexer_match(&p->lx, TOK_DOT);
    }
    operator_name(p, node, node->d != NULL);
    procedure_attributes(p, node);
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
    ast_node_t *node  = parser_name(p, AST_SUB);
    ast_node_t *outer = NULL;
    while (lexer_peek(&p->lx).type == TOK_DOT && lexer_lookahead(&p->lx) == TOK_IDENTIFIER) {
        lexer_next(&p->lx);
        outer        = qualifier(p, node, outer); /* CONSTRUCTOR Space.Type */
        token_t name = parser_name_token(p);
        node->text   = p->lx.source + name.offset;
        node->length = name.length;
    }
    node->line  = t.line;
    node->flags = t.type == TOK_CONSTRUCTOR ? AST_CONSTRUCTOR : AST_DESTRUCTOR;
    node->d     = qualifier(p, node, outer);
    p->member   = true;
    special_parameters(p, node, t);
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
 * Checks that a procedure written STATIC, CONST, VIRTUAL or ABSTRACT is a
 * member procedure (STATIC USED ON NON-MEMBER PROCEDURE and the like, in
 * fbc's order), and which one VIRTUAL, ABSTRACT or CONST may be written
 * on.
 *
 * @param p       the parser
 * @param node    the SUB or FUNCTION, its head read
 * @param prefix  AST_STATIC, AST_CONST_SELF, AST_VIRTUAL and AST_ABSTRACT
 *                as written
 * @param t       its keyword
 */
static void expect_member(parser_t *p, const ast_node_t *node, uint32_t prefix, token_t t) {
    if (prefix && !node->d) {
        parser_raise(p,
                     (prefix & AST_STATIC)       ? BASIC_ERR_STATIC_NON_MEMBER
                     : (prefix & AST_CONST_SELF) ? BASIC_ERR_CONST_NON_MEMBER
                     : (prefix & AST_ABSTRACT)   ? BASIC_ERR_ABSTRACT_NON_MEMBER
                                                 : BASIC_ERR_VIRTUAL_NON_MEMBER,
                     t.line);
    }
    expect_virtual_allowed(p, prefix, t);
}

/**
 * Reads what makes a SUB one that runs before the program or after it, as
 * fbc's cProcStmtBegin does: CONSTRUCTOR or DESTRUCTOR after its
 * parameters, then maybe a priority, a whole number from 101 to 65535
 * (INVALID PRIORITY ATTRIBUTE). Only a SUB may be one (SYNTAX ERROR for a
 * FUNCTION), without parameters (ARGUMENT COUNT MISMATCH), and not one
 * for a DLL (EXPORT after it: SYNTAX ERROR). Whether a member procedure
 * is a STATIC one, as it must be, collect_procedures checks.
 *
 * @param p     the parser, past the parameters
 * @param node  the procedure
 * @param kind  its keyword's token: SUB, FUNCTION or another
 */
static void startup_attribute(parser_t *p, ast_node_t *node, token_type_t kind) {
    token_t t = lexer_peek(&p->lx);
    if (t.type != TOK_CONSTRUCTOR && t.type != TOK_DESTRUCTOR) {
        return;
    }
    if (kind != TOK_SUB) {
        parser_raise(p, BASIC_ERR_SYNTAX, t.line);
    }
    if (node->a) {
        parser_raise(p, BASIC_ERR_ARGUMENT_COUNT_MISMATCH, t.line);
    }
    lexer_next(&p->lx);
    node->flags |= t.type == TOK_CONSTRUCTOR ? AST_STARTUP : AST_SHUTDOWN;

    /* The priority: the lower runs first, of the constructors. */
    token_t prio = lexer_peek(&p->lx);
    if (prio.type == TOK_NUMBER) {
        lexer_next(&p->lx);
        if (!numeric_whole(prio.kind) || prio.whole < 101 || prio.whole > 65535) {
            parser_raise(p, BASIC_ERR_INVALID_PRIORITY, prio.line);
        }
        node->whole = prio.whole;
    }
    if (lexer_peek(&p->lx).type == TOK_EXPORT) {
        parser_raise(p, BASIC_ERR_SYNTAX, prio.line);
    }
}

/**
 * Checks that a CONSTRUCTOR, DESTRUCTOR or PROPERTY outside a TYPE goes on
 * with a name: the TYPE's, then after a "." each a name too (a member
 * keyword after the last, PROPERTY T.len). fbc reads no such procedure
 * without a TYPE to own it (EXPECTED CLASS OR UDT IDENTIFIER: CONSTRUCTOR(),
 * CONSTRUCTOR print, PROPERTY x.()).
 *
 * @param p     the parser, just past the keyword
 * @param type  the keyword
 */
static void expect_class_name(parser_t *p, token_type_t type) {
    if (type != TOK_CONSTRUCTOR && type != TOK_DESTRUCTOR && type != TOK_PROPERTY) {
        return;
    }
    lexer_state_t at    = lexer_save(&p->lx);
    token_t       first = lexer_next(&p->lx);
    bool          named = first.type == TOK_IDENTIFIER;
    while (named && lexer_peek(&p->lx).type == TOK_DOT) {
        lexer_next(&p->lx);
        named = lexer_peek(&p->lx).type == TOK_IDENTIFIER || parser_at_member_keyword(p);
        lexer_next(&p->lx);
    }
    lexer_restore(&p->lx, at);
    if (!named) {
        parser_raise(p, BASIC_ERR_EXPECTED_CLASS_IDENTIFIER, first.line);
    }
}

/**
 * Reads a SUB, FUNCTION, CONSTRUCTOR, DESTRUCTOR, PROPERTY or OPERATOR, up
 * to its END SUB or the like. One written STATIC, VIRTUAL or ABSTRACT
 * must be a member procedure, and gets the flag.
 *
 * @param p       the parser
 * @param prefix  AST_STATIC after STATIC, AST_VIRTUAL after VIRTUAL, with
 *                AST_ABSTRACT after ABSTRACT; else 0
 * @return        its SUB or FUNCTION node
 */
static ast_node_t *procedure(parser_t *p, uint32_t prefix) {
    token_t t = lexer_next(&p->lx);
    parser_top_level(p, t.line);
    expect_class_name(p, t.type);

    /* The name, the parameters, and a FUNCTION's result type. */
    ast_node_t *node;
    if (t.type == TOK_CONSTRUCTOR || t.type == TOK_DESTRUCTOR) {
        node = special_head(p, t);
    } else if (t.type == TOK_OPERATOR) {
        node = operator_head(p, t);
    } else {
        rule_expect_unsuffixed(p, t.type);
        node       = procedure_name(p, t.type);
        node->line = t.line;
        p->member  = node->d && parser_find_type(p, node->d); /* SUB T.m's parameters */
        procedure_attributes(p, node);
        node->a = rule_parameters(p);
    }
    if (t.type == TOK_FUNCTION) {
        result_as(p);
        rule_result_type(p, node);
    } else if (t.type == TOK_PROPERTY) {
        property_tail(p, node, t.line);
    }
    expect_member(p, node, prefix, t);
    node->flags |= prefix;
    if (override_attribute(p)) {
        parser_raise(p, BASIC_ERR_EXPECTED_END_OF_LINE, t.line); /* only after a DECLARE */
    }
    startup_attribute(p, node, t.type);

    /* After STATIC its variables keep their values from call to call.
     * EXPORT, for a DLL's, changes nothing here. */
    p->all_static = lexer_optional_match(&p->lx, TOK_STATIC, NULL);
    lexer_optional_match(&p->lx, TOK_EXPORT, NULL);

    /* The statements, up to the matching END; a member procedure's see
     * its TYPE's fields (parser_own_field). */
    basic_error_code_t unclosed;
    block_end_t        end = procedure_end(t.type, &unclosed);
    p->owner               = node->d ? parser_find_type(p, node->d) : NULL;
    p->procedure           = true;
    p->routine             = node;
    node->body             = parser_body(p, BLOCK_ENDS(end));
    p->procedure           = false;
    p->routine             = NULL;
    p->all_static          = false;
    p->owner               = NULL;
    p->member              = false;
    p->hidden              = NULL;
    node->number           = lexer_peek(&p->lx).line; /* where fbc reports what it lacks */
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
    return procedure(p, 0);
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
    return procedure(p, AST_STATIC);
}

/**
 * Reads VIRTUAL SUB Type.name ... END SUB, or another member procedure
 * after VIRTUAL or ABSTRACT, maybe after CONST: one its TYPE declares so
 * (checked by collect_procedures).
 *
 * @param p  the parser
 * @return   its SUB or FUNCTION node
 */
ast_node_t *rule_virtual_procedure(parser_t *p) {
    uint32_t prefix = lexer_optional_match(&p->lx, TOK_CONST, NULL) ? AST_CONST_SELF : 0;
    token_t  t      = lexer_peek(&p->lx);
    if (t.type == TOK_VIRTUAL || t.type == TOK_ABSTRACT) {
        lexer_next(&p->lx);
        prefix |= t.type == TOK_ABSTRACT ? AST_VIRTUAL | AST_ABSTRACT : AST_VIRTUAL;
    }
    if (!rule_is_procedure(lexer_peek(&p->lx).type)) {
        parser_unexpected(p);
    }
    return procedure(p, prefix);
}

/**
 * Whether a CONST starts a procedure rather than declaring constants:
 * when SUB, FUNCTION or another procedure's keyword, or VIRTUAL or
 * ABSTRACT, follows it (fbc's cDeclaration).
 *
 * @param p  the parser, at CONST
 * @return   true if it does
 */
bool rule_is_const_procedure(parser_t *p) {
    token_type_t next = lexer_lookahead(&p->lx);
    return rule_is_procedure(next) || next == TOK_VIRTUAL || next == TOK_ABSTRACT;
}
