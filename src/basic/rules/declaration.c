/*
 * The declaration rules: DIM, STATIC, REDIM, VAR, CONST, the parameters
 * of SUBs and FUNCTIONs, and TYPE ... END TYPE (docs/basic.md, "Declaring
 * variables", "Arrays", "SUBs and FUNCTIONs", "Records"). Each declared
 * name, and each field of a TYPE, becomes a DECL node.
 */
#include "basic/rules/rules.h"
#include "basic/numeric.h"
#include "basic/semantic.h"

/* The type names: STRING, ZSTRING, BOOLEAN and FreeBASIC's numeric types (numeric.h). */
static const token_type_t types[] = {
    TOK_DOUBLE, TOK_SINGLE,  TOK_STRING,  TOK_INTEGER,  TOK_LONG,  TOK_LONGINT,
    TOK_SHORT,  TOK_BYTE,    TOK_UBYTE,   TOK_UINTEGER, TOK_ULONG, TOK_ULONGINT,
    TOK_USHORT, TOK_BOOLEAN, TOK_ZSTRING, TOK_UNSIGNED,
};

/**
 * Whether a token is a type's keyword.
 *
 * @param type  the token type
 * @return      true for one of types
 */
static bool is_type_keyword(token_type_t type) {
    for (size_t i = 0; i < sizeof types / sizeof types[0]; i++) {
        if (types[i] == type) {
            return true;
        }
    }
    return false;
}

/**
 * Whether a token is a type's keyword (INTEGER, STRING ...), for the other
 * rules.
 *
 * @param type  the token type
 * @return      true if it is
 */
bool rule_is_type_keyword(token_type_t type) {
    return is_type_keyword(type);
}

/**
 * Whether a token may start a type: CONST, a type's keyword or a TYPE's
 * name (rule_is_type_name).
 *
 * @param type  the token type
 * @return      true if it may
 */
bool rule_starts_type(token_type_t type) {
    return type == TOK_CONST || type == TOK_TYPEOF || is_type_keyword(type)
           || rule_is_type_name(type);
}

/**
 * Reads the length of STRING * n or ZSTRING * n, after the "*": an
 * expression in which "=" compares only in parentheses, as in fbc. A
 * number of 0 or less is SYNTAX at once, as fbc says; check_types checks
 * any other once its value is known.
 *
 * @param p  the parser
 * @return   the length's expression
 */
static ast_node_t *fixed_length(parser_t *p) {
    ast_node_t *length = p->angled ? rule_expression_above_comparison(p) /* TYPE<STRING * 3> */
                                   : rule_expression_before_equal(p);
    const ast_node_t *number = length;
    if (number->kind == AST_UNARY && number->op == TOK_MINUS) {
        number = number->a;
    }
    if (number->kind == AST_NUMBER && (number != length || number->number <= 0)) {
        parser_raise(p, BASIC_ERR_SYNTAX, length->line);
    }
    return length;
}

/**
 * Reads the type UNSIGNED makes unsigned, as fbc's cSymbolType reads it:
 * BYTE, SHORT, INTEGER, LONG or LONGINT; anything else is SYNTAX.
 *
 * @param p  the parser, after UNSIGNED
 * @return   the unsigned type
 */
static token_type_t unsigned_type(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (t.type != TOK_BYTE && t.type != TOK_SHORT && t.type != TOK_INTEGER && t.type != TOK_LONG
        && t.type != TOK_LONGINT) {
        parser_raise(p, BASIC_ERR_SYNTAX, t.line);
    }
    lexer_next(&p->lx);
    return numeric_signedness(t.type, true);
}

/**
 * Reads the size of INTEGER<bits> or UINTEGER<bits>, after the "<": a
 * constant up to the ">" (which compares only in parentheses there), as
 * in fbc. A size known now gives its type (INVALID SIZE for one of no
 * type); a CONST's waits in a BITS for resolve_symbols, where name may
 * take it (EXPECTED CONSTANT where not).
 *
 * @param p     the parser, at the "<"
 * @param type  TOK_INTEGER or TOK_UINTEGER
 * @param name  gets the BITS, or NULL
 * @return      the type
 */
static token_type_t sized_integer(parser_t *p, token_type_t type, ast_node_t **name) {
    lexer_next(&p->lx);
    ast_node_t *bits = rule_expression_above_comparison(p);
    double      value;
    bool        known = bits->kind != AST_STRING && semantic_fold(bits, &value);
    if (known && numeric_sized(value, type == TOK_UINTEGER) == TOK_NONE) {
        parser_raise(p, BASIC_ERR_INVALID_SIZE, bits->line); /* before the ">", as fbc */
    }
    if (!lexer_optional_match(&p->lx, TOK_GREATER, NULL)) {
        parser_raise(p, BASIC_ERR_EXPECTED_GREATER, lexer_line(&p->lx));
    }

    if (known) {
        return numeric_sized(value, type == TOK_UINTEGER);
    }
    if (bits->kind == AST_STRING || !name) {
        parser_raise(p, BASIC_ERR_EXPECTED_CONSTANT, bits->line);
    }
    *name      = parser_node(p, AST_BITS, bits->line);
    (*name)->a = bits;
    return type;
}

/**
 * Reads TYPEOF(type or expression), the type of what is in parentheses,
 * as in fbc: a type stands for itself (TYPEOF(INTEGER)); an expression's
 * type waits in a TYPEOF node for resolve_symbols (resolve_typeof).
 *
 * @param p         the parser, after TYPEOF
 * @param name      gets the TYPEOF node, or what a type gives it
 * @param readonly  gets whether TYPEOF(CONST type) was written, or NULL
 * @return          the type's keyword, or TOK_TYPEOF
 */
static token_type_t type_of(parser_t *p, ast_node_t **name, bool *readonly) {
    if (!lexer_optional_match(&p->lx, TOK_PAREN_OPEN, NULL)) {
        parser_raise(p, BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, lexer_line(&p->lx));
    }
    token_type_t next = lexer_peek(&p->lx).type;
    token_type_t type;
    if (next == TOK_CONST || is_type_keyword(next)) {
        type = rule_type(p, name, readonly);
    } else {
        type       = TOK_TYPEOF;
        *name      = parser_node(p, AST_TYPEOF, lexer_line(&p->lx));
        (*name)->a = rule_expression(p);
    }
    lexer_match(&p->lx, TOK_PAREN_CLOSE);
    return type;
}

/**
 * Takes the name of a TYPE, or of an ENUM inside one, Type.Enum: its
 * NAME, with the NAME of the TYPE it is inside, if any, in b.
 *
 * @param p  the parser
 * @return   the NAME
 */
static ast_node_t *qualified_type_name(parser_t *p) {
    ast_node_t *name = rule_type_name(p, AST_NAME);
    while (lexer_peek(&p->lx).type == TOK_DOT && rule_is_type_name(lexer_lookahead(&p->lx))) {
        lexer_next(&p->lx);
        ast_node_t *inner = rule_type_name(p, AST_NAME);
        inner->b          = name;
        name              = inner;
    }
    return name;
}

static token_type_t base_type_of(parser_t *p, ast_node_t **name, bool *readonly);
static ast_node_t  *parameter_list(parser_t *p, bool signature);

/**
 * Reads a procedure pointer's type, SUB(parameters) or FUNCTION(parameters)
 * AS type: a POINTEE of op TOK_SUB or TOK_FUNCTION, the SIGNATURE in its
 * body (no walk goes there: its parameters are no variables), the result
 * type the SIGNATURE's as a FUNCTION's is. The parameters may be unnamed.
 *
 * @param p  the parser, at SUB or FUNCTION
 * @return   the POINTEE
 */
static ast_node_t *procedure_type(parser_t *p) {
    token_t     t         = lexer_next(&p->lx);
    ast_node_t *pointee   = parser_node(p, AST_POINTEE, t.line);
    ast_node_t *signature = parser_node(p, AST_SIGNATURE, t.line);
    pointee->op           = t.type;
    pointee->body         = signature;
    signature->a          = parameter_list(p, true);
    bool result           = lexer_optional_match(&p->lx, TOK_AS, NULL);
    if (t.type == TOK_SUB && result) {
        parser_raise(p, BASIC_ERR_SYNTAX, t.line); /* SUB() AS INTEGER, as fbc says */
    }
    if (t.type == TOK_FUNCTION && !result) {
        parser_raise(p, BASIC_ERR_EXPECTED_RESULT_TYPE, t.line);
    }
    if (result) {
        rule_result_type(p, signature);
    }
    return pointee;
}

/**
 * Takes the PTRs (or POINTERs) after a type, if any: the type becomes a
 * pointer to it, TOK_PTR, whose POINTEE holds the type, and so on for
 * each PTR.
 *
 * @param p         the parser
 * @param type      the type's keyword
 * @param name      the type's name or length; gets the outermost POINTEE
 * @param readonly  whether CONST was written before the type
 * @return          the type's keyword, or TOK_PTR
 */
static token_type_t pointers(parser_t *p, token_type_t type, ast_node_t **name, bool readonly) {
    while (lexer_peek(&p->lx).type == TOK_PTR || lexer_peek(&p->lx).type == TOK_POINTER) {
        token_t     t       = lexer_next(&p->lx);
        ast_node_t *pointee = parser_node(p, AST_POINTEE, t.line);
        rule_set_type(pointee, type, *name, readonly);
        readonly = false;
        *name    = pointee;
        type     = TOK_PTR;
    }
    return type;
}

/**
 * Whether PTR or POINTER follows, which makes a type a pointer.
 *
 * @param p  the parser
 * @return   true if it does
 */
static bool pointer_follows(const parser_t *p) {
    token_type_t next = lexer_peek(&p->lx).type;
    return next == TOK_PTR || next == TOK_POINTER;
}

/**
 * Takes a type's name: a keyword, or where name is given also the name of
 * a TYPE ... END TYPE, either maybe after CONST, which says that what has
 * the type may not be changed (once only: a second CONST is no type's
 * name, EXPECTED IDENTIFIER as fbc says). STRING and ZSTRING may have a
 * length, * n, which name gets; a ZSTRING must (EXPECTED POINTER, as fbc
 * says: it has no pointers) unless a reference has it, and no other type
 * may (SYNTAX). PTR after it makes a pointer to it (pointers), ANY PTR
 * one to nothing known.
 *
 * @param p         the parser
 * @param name      gets the TYPE's NAME node, or the length's expression;
 *                  NULL where only keywords may stand
 * @param readonly  gets whether CONST was written; NULL where it may not be
 * @return          its keyword, such as TOK_DOUBLE, TOK_IDENTIFIER for a
 *                  TYPE, or TOK_PTR; raises SYNTAX if no type is next
 */
token_type_t rule_type(parser_t *p, ast_node_t **name, bool *readonly) {
    ast_node_t  *own  = NULL;
    token_type_t type = base_type_of(p, name, readonly);
    bool         kept = readonly && *readonly;
    type              = pointers(p, type, name ? name : &own, kept);

    /* CONST INTEGER PTR: what it points to may not be changed, it may. */
    if (type == TOK_PTR && readonly) {
        *readonly = false;
    }
    return type;
}

/**
 * Takes a type's name, as rule_type does, without the PTRs after it.
 *
 * @param p         the parser
 * @param name      gets the TYPE's NAME node, or the length's expression
 * @param readonly  gets whether CONST was written; NULL where it may not be
 * @return          its keyword
 */
static token_type_t base_type_of(parser_t *p, ast_node_t **name, bool *readonly) {
    if (readonly) {
        *readonly = lexer_optional_match(&p->lx, TOK_CONST, NULL);
    }
    token_type_t next = lexer_peek(&p->lx).type;
    token_t      t;
    bool         of = next == TOK_TYPEOF && name && !(readonly && *readonly);
    if (of) {
        t      = lexer_next(&p->lx); /* CONST TYPEOF: EXPECTED IDENTIFIER below */
        t.type = type_of(p, name, readonly);
        if (t.type == TOK_TYPEOF) {
            if (lexer_optional_match(&p->lx, TOK_STAR, NULL)) {
                (*name)->b = fixed_length(p); /* a string's new length */
            }
            return TOK_TYPEOF;
        }
    } else if (name && (next == TOK_SUB || next == TOK_FUNCTION)) {
        *name = procedure_type(p);
        return TOK_PTR;
    } else if (name && rule_is_type_name(next)) {
        *name = qualified_type_name(p); /* TYPE left: no word FreeBASIC reserves */
        t     = (token_t){ .type = TOK_IDENTIFIER, .line = (*name)->line };
    } else {
        t = lexer_next(&p->lx);
        if (t.type == TOK_ANY && pointer_follows(p)) {
            return TOK_ANY;
        }
        if (!is_type_keyword(t.type)) {
            parser_raise(p, name ? BASIC_ERR_EXPECTED_IDENTIFIER : BASIC_ERR_SYNTAX, t.line);
        }
    }
    if (t.type == TOK_UNSIGNED) {
        t.type = unsigned_type(p);
    }
    if ((t.type == TOK_INTEGER || t.type == TOK_UINTEGER) && lexer_peek(&p->lx).type == TOK_LESS) {
        return sized_integer(p, t.type, name);
    }

    /* The length of a STRING * n or ZSTRING * n. */
    bool sized = t.type == TOK_STRING || t.type == TOK_ZSTRING;
    if (lexer_peek(&p->lx).type == TOK_STAR) {
        if (!sized) {
            parser_raise(p, BASIC_ERR_SYNTAX, t.line);
        }
        lexer_next(&p->lx);
        ast_node_t *length = fixed_length(p);
        if (name) {
            *name = length;
        }
    } else if (t.type == TOK_ZSTRING && !p->reference && !of && !pointer_follows(p)) {
        parser_raise(p, BASIC_ERR_EXPECTED_POINTER, t.line);
    }
    return t.type;
}

/**
 * Whether a token may be a TYPE's name, as fbc allows: a name, or a
 * keyword it does not reserve, neither a keyword proper (token_reserved)
 * nor an operator (TYPE print, DIM x AS print).
 *
 * @param type  the token's type
 * @return      true if it may
 */
bool rule_is_type_name(token_type_t type) {
    return type == TOK_IDENTIFIER
           || (type >= TOK_KEYWORD_FIRST && !token_reserved(type) && !token_operator(type));
}

/**
 * Takes a TYPE's name where one is declared or used as a type
 * (rule_is_type_name); anything else is EXPECTED IDENTIFIER, as fbc says.
 *
 * @param p     the parser
 * @param kind  the node's kind
 * @return      the node, its text the name
 */
ast_node_t *rule_type_name(parser_t *p, ast_kind_t kind) {
    token_t t = lexer_peek(&p->lx);
    if (!rule_is_type_name(t.type)) {
        parser_raise(p, BASIC_ERR_EXPECTED_IDENTIFIER, t.line);
    }
    if (t.type == TOK_IDENTIFIER || token_runtime(t.type)) {
        return parser_name(p, kind);
    }
    return parser_field_name(p, kind); /* a keyword taken as it is written */
}

/**
 * Gives a node its type: op its keyword, a ZSTRING's TOK_STRING with
 * AST_ZSTRING; c the TYPE's name, or a STRING * n's length; AST_READONLY
 * for one written CONST.
 *
 * @param node      the DECL, FUNCTION, alias TYPE or other that has a type
 * @param type      the keyword rule_type read
 * @param name      what rule_type gave name, or NULL
 * @param readonly  true if CONST was written
 */
void rule_set_type(ast_node_t *node, token_type_t type, ast_node_t *name, bool readonly) {
    node->op = type == TOK_ZSTRING ? TOK_STRING : type;
    node->c  = name;
    if (type == TOK_ZSTRING) {
        node->flags |= AST_ZSTRING;
    }
    if (readonly) {
        node->flags |= AST_READONLY;
    }
}

/**
 * Reads a type into the node that has it (rule_set_type).
 *
 * @param p     the parser
 * @param node  the DECL, FUNCTION, alias TYPE or other that has a type
 */
void rule_typed(parser_t *p, ast_node_t *node) {
    ast_node_t  *name     = NULL;
    bool         readonly = false;
    token_type_t type     = rule_type(p, &name, &readonly);
    rule_set_type(node, type, name, readonly);
}

/**
 * Reads the type of a FUNCTION's, PROPERTY's or OPERATOR's result, which
 * may not be a STRING * n (FIXED-LEN STRINGS CANNOT BE RETURNED FROM
 * FUNCTIONS, as fbc says).
 *
 * @param p     the parser
 * @param node  the FUNCTION or DECLARE
 */
void rule_result_type(parser_t *p, ast_node_t *node) {
    rule_typed(p, node);
    if (node->op == TOK_STRING && node->c) {
        parser_raise(p, BASIC_ERR_FIXED_STRING_RESULT, node->line);
    }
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
    return parser_after_group(p) == TOK_DOT;
}

/**
 * Reads the name a DIM, REDIM or VAR declares. A keyword there is
 * DUPLICATED DEFINITION, as fbc says, with "$" too; but a run-time
 * procedure's name with "$" and "=" after it (DIM left$ = 1) is DEFAULT
 * TYPES OR SUFFIXES ... (parser_name_token).
 *
 * @param p  the parser
 * @return   its DECL node
 */
static ast_node_t *declared_name(parser_t *p) {
    parser_expect_unmarked(p, BASIC_ERR_DUPLICATED_DEFINITION);
    token_t t        = lexer_peek(&p->lx);
    bool    suffixed = token_runtime(t.type) && t.suffixed && lexer_lookahead(&p->lx) == TOK_EQUAL;
    if (p->member && !suffixed && !parser_own_field(p, t)) {
        parser_expect_free_name(p); /* a member procedure's may hide a run-time one */
    }
    if (t.type >= TOK_KEYWORD_FIRST && !suffixed && !parser_own_field(p, t)) {
        parser_raise(p, BASIC_ERR_DUPLICATED_DEFINITION, t.line);
    }
    return parser_name(p, AST_DECL);
}

/**
 * Whether a record's indexes or a "." come next, so a field follows.
 *
 * @param p  the parser
 * @return   true if they do
 */
static bool field_follows(parser_t *p) {
    token_type_t next = lexer_peek(&p->lx).type;
    return next == TOK_DOT || next == TOK_ARROW || (next == TOK_PAREN_OPEN && indexes_follow(p));
}

/**
 * Reads what a REDIM sizes, up to its dimensions: an array's name, or a
 * record's array field, "rooms(i).list", "p->list" or ".list" inside a
 * WITH, which the DECL keeps in d (a MEMBER without indexes) and whose
 * name it takes.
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
        decl = declared_name(p);
        if (!field_follows(p)) {
            return decl;
        }
        field         = parser_node(p, AST_NAME, decl->line);
        field->text   = decl->text;
        field->length = decl->length;
    }

    /* The record: the name with its indexes, then every field but the
     * last; after "->", the record its pointer points to. */
    do {
        field->a           = rule_arguments(p, &field->flags);
        ast_node_t *record = field;
        token_t     operator= lexer_peek(&p->lx);
        if (lexer_optional_match(&p->lx, TOK_ARROW, NULL)) {
            record     = parser_node(p, AST_DEREF, operator.line);
            record->op = TOK_ARROW;
            record->a  = field;
        } else {
            lexer_match(&p->lx, TOK_DOT);
        }
        ast_node_t *next = parser_field_name(p, AST_MEMBER);
        next->b          = record;
        field            = next;
    } while (field_follows(p));

    decl->text   = field->text;
    decl->length = field->length;
    decl->d      = field;
    return decl;
}

/**
 * Reads the rest of Type.name in a DIM, which defines a TYPE's STATIC
 * field, or Space.Type.name for a namespace's TYPE: the DECL takes the
 * field's name, and the TYPE's NAME in d, with the namespace's in its b.
 *
 * @param p     the parser, at the "."
 * @param decl  the DECL, named after the TYPE so far
 */
static void qualify(parser_t *p, ast_node_t *decl) {
    ast_node_t *type = NULL;
    while (lexer_optional_match(&p->lx, TOK_DOT, NULL)) {
        ast_node_t *outer = type;
        type              = parser_node(p, AST_NAME, decl->line);
        type->text        = decl->text;
        type->length      = decl->length;
        type->b           = outer;

        const ast_node_t *name = parser_name(p, AST_NAME);
        decl->text             = name->text;
        decl->length           = name->length;
    }
    decl->d = type;
}

/**
 * Reads a reference's type, as fbc's hSymbolType does for one: a ZSTRING
 * needs no length, ANY is no type (INVALID DATA TYPES).
 *
 * @param p         the parser
 * @param name      gets the TYPE's NAME node, or the length's expression
 * @param readonly  gets whether CONST was written
 * @return          its keyword
 */
static token_type_t reference_type(parser_t *p, ast_node_t **name, bool *readonly) {
    if (lexer_peek(&p->lx).type == TOK_ANY) {
        parser_raise(p, BASIC_ERR_INVALID_DATA_TYPES, lexer_line(&p->lx));
    }
    p->reference      = true;
    token_type_t type = rule_type(p, name, readonly);
    p->reference      = false;
    return type;
}

/**
 * Reads what a reference refers to, as fbc's cVarOrDeref: a variable, an
 * element or a field, maybe in parentheses, read as an expression's
 * operand, so that an operator after it ends the statement (EXPECTED
 * END-OF-LINE); a sign, or nothing, is EXPECTED IDENTIFIER. check_types
 * checks that it is a variable of the reference's type.
 *
 * @param p  the parser
 * @return   its node
 */
static ast_node_t *referred(parser_t *p) {
    token_type_t next = lexer_peek(&p->lx).type;
    if (parser_at_statement_end(p) || next == TOK_MINUS || next == TOK_PLUS || next == TOK_NOT
        || next == TOK_COMMA) {
        parser_raise(p, BASIC_ERR_EXPECTED_IDENTIFIER, lexer_line(&p->lx));
    }
    return rule_primary(p);
}

/**
 * Gives a reference's DECL its mark and checks its type: no STRING * n or
 * ZSTRING * n, which fbc cannot refer to (FIXED-LENGTH STRING COMBINED
 * WITH BYREF).
 *
 * @param p     the parser
 * @param decl  the DECL, typed
 */
static void mark_reference(parser_t *p, ast_node_t *decl) {
    decl->flags |= AST_BYREF;
    if (decl->op == TOK_STRING && decl->c) {
        parser_raise(p, BASIC_ERR_BYREF_FIXED_STRING, decl->line);
    }
}

/**
 * Reads a bit field's size after a TYPE field's name, ": bits", as fbc's
 * hArrayOrBitfield does: a ":" before a number literal is one, a ":"
 * before anything else ends the statement. A size of 0, or one for an
 * array field, is SYNTAX ERROR; one past the field's type is checked once
 * the type is known (collect_types).
 *
 * @param p     the parser
 * @param decl  the field's DECL; its whole becomes the size
 */
static void bit_size(parser_t *p, ast_node_t *decl) {
    if (lexer_peek(&p->lx).type != TOK_COLON || lexer_lookahead(&p->lx) != TOK_NUMBER) {
        return;
    }
    lexer_next(&p->lx);
    token_t size = lexer_next(&p->lx);

    /* fbc takes the literal's whole part (CLNG of its text). */
    double bits =
        size.kind == TOK_DOUBLE || size.kind == TOK_SINGLE ? size.number : (double)size.whole;
    if (bits < 1 || (decl->flags & AST_ARRAY)) {
        parser_raise(p, BASIC_ERR_SYNTAX, size.line);
    }
    decl->whole = bits > 255 ? 255 : (int64_t)bits;
}

/**
 * Reads one name of a DIM or STATIC, with its dimensions, its type unless
 * the statement gave it, and its starting value if any (rule_initializer);
 * for a reference (DIM BYREF), what it refers to, and no dimensions
 * (ARRAY OF REFERENCES - NOT SUPPORTED YET, as fbc says). One of EXTERN
 * may have ALIAS "name" after its dimensions, the linker's name for it,
 * of no use here, and no value (EXTERN OR COMMON VARIABLES CANNOT BE
 * INITIALIZED): it is given where the variable is defined.
 *
 * @param p         the parser
 * @param type      the type given by "DIM AS type", or TOK_NONE
 * @param name      that type's NAME, for a TYPE's name
 * @param readonly  true if "DIM AS CONST type" gave it
 * @param field     true for a TYPE's field, which may be named as a keyword
 * @param byref     true for a reference
 * @return          its DECL node
 */
static ast_node_t *dim_name(parser_t *p, token_type_t type, ast_node_t *name, bool readonly,
                            bool field, bool byref) {
    if (field && lexer_peek(&p->lx).suffixed) {
        parser_raise(p, BASIC_ERR_SYNTAX, lexer_line(&p->lx)); /* a$ AS INTEGER */
    }
    ast_node_t *decl = field ? parser_field_name(p, AST_DECL) : declared_name(p);
    if (!field && lexer_peek(&p->lx).type == TOK_DOT) {
        qualify(p, decl);
    }
    if (byref && lexer_peek(&p->lx).type == TOK_PAREN_OPEN) {
        parser_raise(p, BASIC_ERR_ARRAY_OF_REFERENCES, decl->line);
    }
    dimensions(p, decl);
    if (field) {
        bit_size(p, decl);
    }
    token_t alias;
    if (p->external) {
        rule_alias(p, &alias);
    }

    /* "DIM AS type a, b" gives the type once; else each name has its own
     * (fbc: DEFAULT TYPES ... without it). */
    if (type == TOK_NONE && !field && lexer_peek(&p->lx).type != TOK_AS) {
        parser_raise(p, BASIC_ERR_DEFAULT_TYPES, decl->line);
    }
    if (type == TOK_NONE) {
        lexer_match(&p->lx, TOK_AS);
        type = byref ? reference_type(p, &name, &readonly) : rule_type(p, &name, &readonly);
    }
    rule_set_type(decl, type, name, readonly);
    if (byref) {
        mark_reference(p, decl);
    }
    if (p->external && lexer_peek(&p->lx).type == TOK_EQUAL) {
        parser_raise(p, BASIC_ERR_EXTERN_INITIALIZED, decl->line);
    }
    if (lexer_optional_match(&p->lx, TOK_EQUAL, NULL)) {
        decl->b = byref ? referred(p) : rule_initializer(p);
    }
    return decl;
}

/* Reads one name of a list of them (dim_name, redim_name). */
typedef ast_node_t *(*name_rule_t)(parser_t *p, token_type_t type, ast_node_t *name, bool readonly,
                                   bool flag, bool byref);

/**
 * Reads the BYREF that may start a name of a DIM's or REDIM's list after
 * the first: one that the statement's BYREF made a reference already, or
 * a second BYREF, is DUPLICATED DEFINITION, as fbc says.
 *
 * @param p      the parser
 * @param byref  true if the name is a reference already
 * @return       true if it is one
 */
static bool name_byref(parser_t *p, bool byref) {
    if (lexer_peek(&p->lx).type != TOK_BYREF) {
        return byref;
    }
    if (byref) {
        parser_raise(p, BASIC_ERR_DUPLICATED_DEFINITION, lexer_line(&p->lx));
    }
    lexer_next(&p->lx);
    return true;
}

/**
 * Reads the names of a DIM, REDIM or TYPE's field statement, in either
 * form: "a AS DOUBLE, b AS STRING" or "AS DOUBLE a, b". Where references
 * may be declared, BYREF makes one, as in fbc: "BYREF AS type a, b" all
 * the names, "BYREF a AS type" only that one, as BYREF before another.
 *
 * @param p     the parser
 * @param rule  the rule that reads one name
 * @param flag  what the rule is told: for a DIM's, true for a TYPE's
 *              fields; for a REDIM's, true for REDIM SHARED
 * @param refs  true where BYREF may be written (not in a TYPE)
 * @return      their DECLs, as a list
 */
static ast_node_t *names(parser_t *p, name_rule_t rule, bool flag, bool refs) {
    token_type_t type     = TOK_NONE;
    ast_node_t  *name     = NULL;
    bool         readonly = false;
    if (parser_at_statement_end(p)) {
        parser_raise(p, BASIC_ERR_EXPECTED_IDENTIFIER, lexer_line(&p->lx)); /* DIM alone */
    }
    bool byref = refs && lexer_optional_match(&p->lx, TOK_BYREF, NULL);
    bool all   = byref && lexer_peek(&p->lx).type == TOK_AS;
    if (lexer_optional_match(&p->lx, TOK_AS, NULL)) {
        type = all ? reference_type(p, &name, &readonly) : rule_type(p, &name, &readonly);
    }

    ast_list_t list;
    ast_list_init(&list);
    do {
        byref = refs ? name_byref(p, byref) : false;
        ast_list_add(&list, rule(p, type, name, readonly, flag, byref));
        byref = all;
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    return list.first;
}

/**
 * Reads the names of a DIM, or of a TYPE's field statement.
 *
 * @param p      the parser
 * @param field  true for a TYPE's fields, which may be named as keywords
 * @return       their DECLs, as a list
 */
static ast_node_t *dim_names(parser_t *p, bool field) {
    return names(p, dim_name, field, !field);
}

/**
 * Reads DIM [SHARED] or STATIC [SHARED], in either form: "DIM a AS
 * DOUBLE, b AS STRING" or "DIM AS DOUBLE a, b". STATIC SHARED is DIM
 * SHARED, as in fbc: a variable of the program, seen in its procedures.
 *
 * @param p  the parser
 * @return   its DIM node
 */
ast_node_t *rule_dim(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_DIM, t.line);
    if (t.type == TOK_STATIC || p->all_static) {
        node->flags |= AST_STATIC;
    }
    if (lexer_optional_match(&p->lx, TOK_SHARED, NULL)) {
        node->flags = (node->flags & ~AST_STATIC) | AST_SHARED;
    }
    node->a = dim_names(p, false);
    return node;
}

/**
 * Reads EXTERN name AS type, ..., in either form, as DIM's names: the
 * variables a program uses before it defines them, with DIM, STATIC, VAR
 * or REDIM (resolve_symbols), seen in its procedures as SHARED ones are.
 *
 * @param p     the parser, past EXTERN
 * @param line  EXTERN's line
 * @return      its DIM, flagged EXTERN
 */
ast_node_t *rule_extern_names(parser_t *p, uint32_t line) {
    ast_node_t *node = parser_node(p, AST_DIM, line);
    node->flags |= AST_EXTERN | AST_SHARED;
    p->external = true;
    node->a     = dim_names(p, false);
    p->external = false;
    return node;
}

/**
 * Reads one name of a REDIM with its dimensions, and its type: the one
 * "REDIM AS type" gave (type not TOK_NONE), else its own "AS type", which
 * REDIM SHARED needs (fbc: DEFAULT TYPES). A reference cannot have
 * dimensions (ARRAY OF REFERENCES - NOT SUPPORTED YET, as fbc says).
 *
 * @param p         the parser
 * @param type      the type given by "REDIM AS type", or TOK_NONE
 * @param name      that type's NAME, for a TYPE's name
 * @param readonly  true if "REDIM AS CONST type" gave it
 * @param shared    true for REDIM SHARED
 * @param byref     true if written BYREF
 * @return          its DECL node
 */
static ast_node_t *redim_name(parser_t *p, token_type_t type, ast_node_t *name, bool readonly,
                              bool shared, bool byref) {
    if (parser_at_statement_end(p)) {
        parser_raise(p, BASIC_ERR_EXPECTED_IDENTIFIER, lexer_line(&p->lx)); /* REDIM alone */
    }
    ast_node_t *decl = redim_target(p);
    if (byref) {
        parser_raise(p, BASIC_ERR_ARRAY_OF_REFERENCES, decl->line);
    }

    /* Only an array is sized, as fbc says: a name needs its dimensions,
     * and REDIM SHARED makes a variable, not a field. */
    if (decl->d && shared) {
        parser_raise(p, BASIC_ERR_EXPECTED_ARRAY, decl->line);
    }
    if (lexer_peek(&p->lx).type != TOK_PAREN_OPEN) {
        parser_raise(p, decl->d ? BASIC_ERR_EXPECTED_VAR_LEN_ARRAY : BASIC_ERR_EXPECTED_ARRAY,
                     decl->line);
    }
    dimensions(p, decl);
    if (decl->a && !decl->a->b) {
        parser_raise(p, BASIC_ERR_SYNTAX, decl->line);
    }

    if (type != TOK_NONE) {
        rule_set_type(decl, type, name, readonly);
    } else if (lexer_optional_match(&p->lx, TOK_AS, NULL)) {
        rule_typed(p, decl);
    } else if (shared) {
        parser_raise(p, BASIC_ERR_DEFAULT_TYPES, decl->line);
    }
    return decl;
}

/**
 * Reads REDIM [PRESERVE] [SHARED] names(dimensions) [AS type], ..., or
 * with the type first, "REDIM AS type names(dimensions), ...", where a
 * name may be a record's array field.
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
    if (lexer_optional_match(&p->lx, TOK_SHARED, NULL)) {
        node->flags |= AST_SHARED;
    }
    node->flags |= p->all_static ? AST_STATIC : 0; /* the array it may declare is */

    node->a = names(p, redim_name, node->flags & AST_SHARED, true);
    return node;
}

/**
 * Raises fbc's error if no value can start after a CONST's or VAR's "=":
 * EXPECTED CONSTANT, EXPECTED INITIALIZER.
 *
 * @param p     the parser, after the "="
 * @param kind  AST_CONST or AST_VAR
 * @param decl  the name's DECL
 */
static void expect_value(parser_t *p, ast_kind_t kind, const ast_node_t *decl) {
    if (lexer_halted(&p->lx) || rule_starts_operand(p)) {
        return;
    }
    parser_raise(p,
                 kind == AST_CONST ? BASIC_ERR_EXPECTED_CONSTANT : BASIC_ERR_EXPECTED_INITIALIZER,
                 decl->line);
}

/* The type "CONST AS type" gives all its names, as rule_type reads it. */
typedef struct {
    token_type_t type; /* TOK_NONE if the statement gives none */
    ast_node_t  *name;
    bool         readonly;
} shared_type_t;

/**
 * Reads the type that may follow CONST, for all its names ("CONST AS LONG
 * a = 1, b = 2", as fbc's fblimits.bi has them); a STRING * n cannot be
 * one (INVALID DATA TYPES, as fbc says).
 *
 * @param p     the parser, after CONST
 * @param kind  AST_VAR or AST_CONST: only a CONST has one
 * @return      the type, TOK_NONE if none is written
 */
static shared_type_t shared_const_type(parser_t *p, ast_kind_t kind) {
    shared_type_t shared = { TOK_NONE, NULL, false };
    if (kind != AST_CONST || !lexer_optional_match(&p->lx, TOK_AS, NULL)) {
        return shared;
    }
    shared.type = rule_type(p, &shared.name, &shared.readonly);
    if (shared.type == TOK_STRING && shared.name) {
        parser_raise(p, BASIC_ERR_INVALID_DATA_TYPES, lexer_line(&p->lx));
    }
    return shared;
}

/**
 * Gives a CONST's name its type: the one "CONST AS type" gave all of
 * them, after which a name's own AS is EXPECTED '=' (as fbc says), else
 * its own if it has one.
 *
 * @param p       the parser, after the name
 * @param kind    AST_VAR or AST_CONST: only a CONST's names have types
 * @param shared  the statement's type, if it gave one
 * @param decl    the name's DECL
 */
static void const_type(parser_t *p, ast_kind_t kind, const shared_type_t *shared,
                       ast_node_t *decl) {
    if (shared->type != TOK_NONE) {
        rule_set_type(decl, shared->type, shared->name, shared->readonly);
        return;
    }
    if (kind == AST_CONST && lexer_optional_match(&p->lx, TOK_AS, NULL)) {
        rule_typed(p, decl);
        if (decl->op == TOK_STRING && decl->c) {
            parser_raise(p, BASIC_ERR_INVALID_DATA_TYPES, decl->line); /* STRING * n */
        }
    }
}

/**
 * Reads VAR [SHARED] or CONST: names, each with a value; CONST's may
 * have a type, each its own or one for all ("CONST AS type a = 1, ...").
 * A VAR's name written BYREF is a reference to the variable its value
 * names, of that variable's type; VAR SHARED's are the program's, seen in
 * its procedures, as DIM SHARED's.
 *
 * @param p     the parser
 * @param kind  AST_VAR or AST_CONST
 * @return      its node
 */
static ast_node_t *valued(parser_t *p, ast_kind_t kind) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, kind, t.line);
    node->flags |= kind == AST_VAR && p->all_static ? AST_STATIC : 0;
    if (kind == AST_VAR && lexer_optional_match(&p->lx, TOK_SHARED, NULL)) {
        node->flags = (node->flags & ~AST_STATIC) | AST_SHARED;
    }
    if (kind == AST_VAR && parser_at_statement_end(p)) {
        parser_raise(p, BASIC_ERR_EXPECTED_IDENTIFIER, t.line); /* VAR alone */
    }

    shared_type_t shared = shared_const_type(p, kind);
    ast_list_t    list;
    ast_list_init(&list);
    do {
        bool byref = kind == AST_VAR && lexer_optional_match(&p->lx, TOK_BYREF, NULL);
        parser_expect_free_name(p);
        parser_expect_unmarked(p, BASIC_ERR_DUPLICATED_DEFINITION);
        ast_node_t *decl = kind == AST_VAR ? declared_name(p) : parser_name(p, AST_DECL);
        const_type(p, kind, &shared, decl);
        lexer_match(&p->lx, TOK_EQUAL);
        expect_value(p, kind, decl);
        decl->b = byref ? referred(p) : rule_expression(p);
        decl->flags |= byref ? AST_BYREF : 0; /* VAR BYREF: a reference */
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
 * Reads CONST name [AS type] = value, ... or CONST AS type name = value,
 * ...
 *
 * @param p  the parser
 * @return   its CONST node
 */
ast_node_t *rule_const(parser_t *p) {
    return valued(p, AST_CONST);
}

/**
 * Reads what may follow a parameter: "= value", the value a call that
 * leaves the argument out passes, read as a starting value is. An array
 * takes none, only "= ANY", which says nothing (ILLEGAL SPECIFICATION
 * for anything else, as fbc says).
 *
 * @param p     the parser
 * @param decl  the parameter's DECL, its type read
 */
static void parameter_default(parser_t *p, ast_node_t *decl) {
    if (!lexer_optional_match(&p->lx, TOK_EQUAL, NULL)) {
        return;
    }
    if (!(decl->flags & AST_ARRAY)) {
        decl->b = rule_initializer(p);
        return;
    }
    if (!lexer_optional_match(&p->lx, TOK_ANY, NULL)) {
        parser_raise(p, BASIC_ERR_ILLEGAL_SPECIFICATION, decl->line);
    }
}

/**
 * Checks a parameter's type: a STRING * n cannot be passed, as fbc cannot
 * say "* n" of what a parameter refers to: FIXED-LENGTH STRING COMBINED
 * WITH BYREF, or ILLEGAL SPECIFICATION for one BYVAL or an array of them.
 * An array of ZSTRING * n may be passed.
 *
 * @param p     the parser
 * @param decl  the parameter's DECL, its type read
 */
static void expect_passable(parser_t *p, const ast_node_t *decl) {
    if (decl->op != TOK_STRING || !decl->c) {
        return;
    }
    if (decl->flags & AST_ARRAY) {
        if (!(decl->flags & AST_ZSTRING)) {
            parser_raise(p, BASIC_ERR_ILLEGAL_SPECIFICATION, decl->line);
        }
        return;
    }
    parser_raise(
        p, decl->flags & AST_BYVAL ? BASIC_ERR_ILLEGAL_SPECIFICATION : BASIC_ERR_BYREF_FIXED_STRING,
        decl->line);
}

/**
 * Reads a parameter's name, which a procedure pointer's type or a DECLARE
 * may leave out (SUB(AS INTEGER), DECLARE SUB f(BYVAL AS LONG, () AS
 * INTEGER)), as fbc allows it there; a SUB's or FUNCTION's own head may
 * not (ILLEGAL SPECIFICATION, as fbc says). A DECLARE's parameter may be
 * named as a function a header has declared, as datetime.bi names
 * MONTHNAME's "month": its names declare nothing.
 *
 * @param p          the parser
 * @param signature  true in a procedure pointer's type
 * @return           its DECL node, without a name if none is written
 */
static ast_node_t *parameter_name(parser_t *p, bool signature) {
    token_t t = lexer_peek(&p->lx);
    if (t.type == TOK_AS || (t.type == TOK_PAREN_OPEN && !signature)) {
        if (!signature && !p->prototype) {
            parser_raise(p, BASIC_ERR_ILLEGAL_SPECIFICATION, t.line);
        }
        ast_node_t *decl = parser_node(p, AST_DECL, t.line);
        decl->text       = "";
        return decl;
    }

    /* Neither a name nor its leaving out: f(BYVAL), f(x AS LONG, ), f(3). */
    if (t.type == TOK_PAREN_CLOSE || t.type == TOK_COMMA || t.type == TOK_NUMBER
        || t.type == TOK_STRING_LITERAL) {
        parser_raise(p, BASIC_ERR_ILLEGAL_SPECIFICATION, t.line);
    }
    if (p->prototype && token_declared(t.type) && !t.suffixed) {
        lexer_next(&p->lx);
        ast_node_t *decl = parser_node(p, AST_DECL, t.line);
        decl->text       = p->lx.source + t.offset;
        decl->length     = t.length;
        return decl;
    }
    parser_expect_free_name(p);
    parser_expect_unmarked(p, BASIC_ERR_DUPLICATED_DEFINITION);
    return parser_name(p, AST_DECL);
}

/**
 * Reads one parameter: [BYREF | BYVAL] name [()] AS type [= value]. An
 * array is always passed BYREF, and takes neither word (as in FreeBASIC).
 * One without AS is DEFAULT TYPES OR SUFFIXES ..., as fbc says.
 *
 * @param p          the parser
 * @param signature  true in a procedure pointer's type
 * @return           its DECL node
 */
static ast_node_t *parameter(parser_t *p, bool signature) {
    uint32_t flags = 0;
    if (lexer_optional_match(&p->lx, TOK_BYREF, NULL)) {
        flags = AST_BYREF;
    } else if (lexer_optional_match(&p->lx, TOK_BYVAL, NULL)) {
        flags = AST_BYVAL;
    }

    /* An array parameter is written with empty parentheses: list(). */
    ast_node_t *decl = parameter_name(p, signature);
    decl->flags      = flags;
    if (lexer_optional_match(&p->lx, TOK_PAREN_OPEN, NULL)) {
        lexer_match(&p->lx, TOK_PAREN_CLOSE);
        if (flags) {
            parser_raise(p, BASIC_ERR_SYNTAX, decl->line);
        }
        decl->flags |= AST_ARRAY;
    }

    /* Without AS, a type would come from the name: not in fbc's -lang fb. */
    if (lexer_peek(&p->lx).type != TOK_AS) {
        parser_raise(p, BASIC_ERR_DEFAULT_TYPES, decl->line);
    }
    lexer_next(&p->lx);
    token_type_t type = lexer_peek(&p->lx).type;
    bool any_ptr      = type == TOK_ANY && lexer_lookahead(&p->lx) == TOK_PTR; /* f(a AS ANY PTR) */
    if (!rule_starts_type(type) && type != TOK_SUB && type != TOK_FUNCTION && !any_ptr) {
        parser_raise(p, BASIC_ERR_ILLEGAL_SPECIFICATION, decl->line); /* f(a AS TO) */
    }
    rule_typed(p, decl);
    expect_passable(p, decl);
    parameter_default(p, decl);
    return decl;
}

/**
 * Reads a SUB's or FUNCTION's parameters in parentheses, if there are any.
 *
 * @param p  the parser
 * @return   their DECLs, as a list (NULL if there are none)
 */
ast_node_t *rule_parameters(parser_t *p) {
    return parameter_list(p, false);
}

/**
 * Reads parameters in parentheses, if there are any.
 *
 * @param p          the parser
 * @param signature  true in a procedure pointer's type
 * @return           their DECLs, as a list (NULL if there are none)
 */
static ast_node_t *parameter_list(parser_t *p, bool signature) {
    ast_list_t list;
    ast_list_init(&list);
    if (!lexer_optional_match(&p->lx, TOK_PAREN_OPEN, NULL)) {
        return NULL;
    }

    if (!lexer_optional_match(&p->lx, TOK_PAREN_CLOSE, NULL)) {
        do {
            ast_list_add(&list, parameter(p, signature));
        } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
        lexer_match(&p->lx, TOK_PAREN_CLOSE);
    }
    return list.first;
}

/**
 * Reads one statement of a TYPE's fields, in either of DIM's forms:
 * "name [(dimensions)] AS type [= value], ..." or "AS type name [= value],
 * ...", maybe after DIM. An array field has its bounds or ANY.
 *
 * @param p  the parser
 * @return   the fields' DECLs, as a list
 */
static ast_node_t *fields(parser_t *p) {
    lexer_optional_match(&p->lx, TOK_DIM, NULL);
    ast_node_t *list = dim_names(p, true);
    for (const ast_node_t *decl = list; decl; decl = decl->next) {
        if ((decl->flags & AST_ARRAY) && !decl->a) {
            parser_raise(p, BASIC_ERR_SYNTAX, decl->line);
        }
    }
    if (!parser_at_statement_end(p)) {
        parser_junk(p);
    }
    return list;
}

/**
 * Reads STATIC name [(dimensions)] AS type, ... in a TYPE: variables of
 * the TYPE itself, not of its records, each defined once by DIM
 * Type.name. They take no starting value here (EXTERN OR COMMON VARIABLES
 * CANNOT BE INITIALIZED, as fbc says) and are no bit fields (fbc reads
 * the ":" as the end of a name without a type: DEFAULT TYPES).
 *
 * @param p  the parser
 * @return   their DECLs, flag STATIC, as a list
 */
static ast_node_t *static_fields(parser_t *p) {
    lexer_match(&p->lx, TOK_STATIC);
    ast_node_t *list = dim_names(p, true);
    for (ast_node_t *decl = list; decl; decl = decl->next) {
        if (decl->whole) {
            parser_raise(p, BASIC_ERR_DEFAULT_TYPES, decl->line); /* fbc reads no bits there */
        }
        if (decl->b) {
            parser_raise(p, BASIC_ERR_EXTERN_INITIALIZED, decl->line);
        }
        decl->flags |= AST_STATIC;
    }
    if (!parser_at_statement_end(p)) {
        parser_junk(p);
    }
    return list;
}

/**
 * Reads REDIM name(bounds) AS type, ... in a TYPE: array fields sized
 * later, as ANY ones are, but made with these bounds first. Each must be
 * an array (EXPECTED ARRAY) with bounds (EXPECTED EXPRESSION).
 *
 * @param p  the parser
 * @return   their DECLs, flag REDIM, as a list
 */
static ast_node_t *redim_fields(parser_t *p) {
    lexer_match(&p->lx, TOK_REDIM);
    ast_node_t *list = dim_names(p, true);
    for (ast_node_t *decl = list; decl; decl = decl->next) {
        if (!(decl->flags & AST_ARRAY)) {
            parser_raise(p, BASIC_ERR_EXPECTED_ARRAY, decl->line);
        }
        if (!decl->a) {
            parser_raise(p, BASIC_ERR_EXPECTED_EXPRESSION, decl->line);
        }
        if (decl->b) {
            parser_raise(p, BASIC_ERR_VAR_LEN_ARRAY_INITIALIZED, decl->line);
        }
        decl->flags |= AST_REDIM_FIELD;
    }
    if (!parser_at_statement_end(p)) {
        parser_junk(p);
    }
    return list;
}

/**
 * Reads CONST name [AS type] = value, ... in a TYPE: constants of the
 * TYPE, named Type.name outside it.
 *
 * @param p  the parser
 * @return   their DECLs, flag CONSTANT, as a list
 */
static ast_node_t *type_constants(parser_t *p) {
    ast_node_t *list = valued(p, AST_CONST)->a;
    for (ast_node_t *decl = list; decl; decl = decl->next) {
        decl->flags |= AST_CONSTANT;
    }
    if (!parser_at_statement_end(p)) {
        parser_junk(p);
    }
    return list;
}

/**
 * Whether the TYPE's fields end here: at END, unless it is a field named
 * END (followed by AS, "(" or ":"), as FreeBASIC tells them apart. An
 * inner TYPE comes later: until then it is an error, not a field.
 *
 * @param p  the parser
 * @return   true at the END of END TYPE
 */
static bool fields_end(parser_t *p) {
    token_type_t next  = lexer_peek(&p->lx).type;
    token_type_t after = lexer_lookahead(&p->lx);
    if (next == TOK_TYPE && after != TOK_AS) {
        parser_unexpected(p);
    }
    return next == TOK_END && after != TOK_AS && after != TOK_PAREN_OPEN && after != TOK_COLON;
}

/**
 * Notes a TYPE, or an alias, as read: member procedures defined below it
 * find their TYPE (parser_own_field), a TYPE below may extend it.
 *
 * @param p     the parser
 * @param node  the TYPE
 */
static void note_type(parser_t *p, const ast_node_t *node) {
    parser_type_t *seen = ast_alloc(p->arena, sizeof(parser_type_t), node->line);
    *seen               = (parser_type_t){ node, p->types };
    p->types            = seen;
}

/**
 * Reads TYPE AS type name, name, ...: several names for one type at once.
 *
 * @param p     the parser
 * @param line  the line of TYPE
 * @return      a TYPE node for each name, chained through next
 */
static ast_node_t *aliases(parser_t *p, uint32_t line) {
    ast_node_t  *name     = NULL;
    bool         readonly = false;
    token_type_t type     = rule_type(p, &name, &readonly);

    ast_list_t list;
    ast_list_init(&list);
    do {
        parser_expect_unmarked(p, BASIC_ERR_DUPLICATED_DEFINITION);
        ast_node_t *node = rule_type_name(p, AST_TYPE);
        node->line       = line;
        rule_set_type(node, type, name, readonly);
        ast_list_add(&list, node);
        note_type(p, node);
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    return list.first;
}

/**
 * Reads PRIVATE:, PUBLIC: or PROTECTED: in a TYPE, which sets who may use
 * the fields and member procedures below it. The ":" must follow (EXPECTED
 * ':' else), as in FreeBASIC.
 *
 * @param p  the parser
 * @return   AST_PRIVATE, AST_PROTECTED, or 0 for PUBLIC
 */
static uint32_t access(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    if (lexer_peek(&p->lx).type != TOK_COLON) {
        parser_raise(p, BASIC_ERR_EXPECTED_COLON, t.line);
    }
    return t.type == TOK_PRIVATE ? AST_PRIVATE : t.type == TOK_PROTECTED ? AST_PROTECTED : 0;
}

/**
 * Marks the nodes of a list with who may use them.
 *
 * @param list   the field DECLs or a DECLARE
 * @param flags  AST_PRIVATE, AST_PROTECTED or 0
 * @return       the list
 */
static ast_node_t *mark(ast_node_t *list, uint32_t flags) {
    for (ast_node_t *node = list; node; node = node->next) {
        node->flags |= flags;
    }
    return list;
}

/* Where the fields being read go: a TYPE's, or a group of them in it. */
typedef struct {
    ast_list_t *list;     /* the TYPE's fields */
    ast_node_t *group;    /* the UNION or TYPE without a name they are in; NULL: the TYPE */
    bool        overlaid; /* the group is a UNION's member after its first */
    bool        is_union; /* the group, or the TYPE, is a UNION */
    bool        first;    /* no member is read yet */
    uint32_t    access;   /* PRIVATE and the others */
} members_t;

static void read_member(parser_t *p, members_t *m);

/**
 * Checks a field inside a UNION, as fbc does: no STRING (VAR-LEN STRINGS
 * CANNOT BE PART OF UNION'S ...), and no starting value (FIELDS WITH
 * CONSTRUCTORS CANNOT BE PART OF UNION'S ...): the members share their
 * memory. A record of a TYPE that needs a constructor check_types finds.
 *
 * @param p     the parser
 * @param decl  the field's DECL
 */
static void expect_union_field(parser_t *p, const ast_node_t *decl) {
    if (decl->op == TOK_STRING && !decl->c && !(decl->flags & AST_ZSTRING)) {
        parser_raise(p, BASIC_ERR_STRING_IN_UNION, decl->line);
    }
    if (decl->b) {
        parser_raise(p, BASIC_ERR_CONSTRUCTOR_IN_UNION, decl->line);
    }
}

/**
 * Notes on the fields one statement declares the group they are in (the
 * DECL's body, which no walk goes into); in a UNION, each after its first
 * member is OVERLAID: a record's values pass over it.
 *
 * @param p     the parser
 * @param m     where they go
 * @param list  the fields' DECLs
 */
static void group_fields(parser_t *p, members_t *m, ast_node_t *list) {
    for (ast_node_t *decl = list; decl; decl = decl->next) {
        decl->body = m->group;
        if (m->overlaid || (m->is_union && !m->first)) {
            decl->flags |= AST_OVERLAID;
        }
        if (m->group || m->is_union) {
            expect_union_field(p, decl);
        }
        m->first = false;
    }
}

/**
 * Reads a UNION or TYPE without a name among a TYPE's fields, up to its
 * END UNION or END TYPE: its fields are the TYPE's, laid out together
 * (size.c), a UNION's on top of each other. A TYPE without a name may
 * stand only in a UNION (SYNTAX, as fbc says).
 *
 * @param p      the parser, at UNION or TYPE
 * @param outer  where the fields around it go
 */
static void field_group(parser_t *p, members_t *outer) {
    token_t     t     = lexer_next(&p->lx);
    ast_node_t *group = parser_node(p, AST_TYPE, t.line);
    group->flags      = t.type == TOK_UNION ? AST_UNION : 0;
    group->d          = outer->group;
    members_t m       = {
        outer->list,         group, outer->overlaid || (outer->is_union && !outer->first),
        t.type == TOK_UNION, true,  outer->access
    };
    for (;;) {
        parser_skip_separators(p);
        if (lexer_peek(&p->lx).type == TOK_SOURCE_END) {
            parser_raise(p, BASIC_ERR_EXPECTED_END_TYPE, t.line);
        }
        if (lexer_peek(&p->lx).type == TOK_END && lexer_lookahead(&p->lx) == t.type) {
            break;
        }
        read_member(p, &m);
    }
    token_t end = lexer_next(&p->lx);
    lexer_next(&p->lx);
    if (m.first) {
        parser_raise(p, BASIC_ERR_EMPTY_TYPE, end.line);
    }
    outer->first = false;
}

/**
 * Reads one member of a TYPE's or a group's fields: a group of its own,
 * UNION or TYPE without a name, or a statement of fields.
 *
 * @param p  the parser
 * @param m  where they go
 */
static void read_member(parser_t *p, members_t *m) {
    token_type_t next = lexer_peek(&p->lx).type;
    bool group = lexer_lookahead(&p->lx) != TOK_AS && lexer_lookahead(&p->lx) != TOK_PAREN_OPEN;
    if (next == TOK_UNION && group) {
        field_group(p, m);
        return;
    }
    if (next == TOK_TYPE && group) {
        if (!m->is_union) {
            parser_unexpected(p); /* TYPE ... END TYPE outside a UNION */
        }
        field_group(p, m);
        return;
    }
    if (next == TOK_END
        && (lexer_lookahead(&p->lx) == TOK_TYPE || lexer_lookahead(&p->lx) == TOK_UNION)) {
        token_t end = lexer_next(&p->lx);
        parser_raise(p, BASIC_ERR_EXPECTED_END_TYPE, end.line); /* END TYPE in a UNION */
    }
    ast_node_t *list = mark(fields(p), m->access);
    group_fields(p, m, list);
    ast_list_add(m->list, list);
}

/**
 * Whether a TYPE's list holds a field of its records, not only STATIC
 * fields and CONSTs.
 *
 * @param list  the DECLs
 * @return      true if it does
 */
static bool has_fields(const ast_node_t *list) {
    for (const ast_node_t *decl = list; decl; decl = decl->next) {
        if (!(decl->flags & (AST_STATIC | AST_CONSTANT))) {
            return true;
        }
    }
    return false;
}

/**
 * Whether a TYPE's records know their TYPE when the program runs (RTTI,
 * which VIRTUAL procedures and IS need): those of a TYPE that extends
 * OBJECT, or one that does, and so on.
 *
 * @param p     the parser
 * @param type  the TYPE, its base's name in d if it has one
 * @return      true if they do
 */
static bool has_rtti(const parser_t *p, const ast_node_t *type) {
    for (const ast_node_t *t = type; t && t->d; t = parser_find_type(p, t->d)) {
        if (parser_same_name(t->d, "OBJECT", 6)) {
            return true;
        }
    }
    return false;
}

/**
 * Reads the base of TYPE name EXTENDS base: OBJECT, or a TYPE written
 * above or an alias of one (EXPECTED IDENTIFIER else, as fbc finds no
 * such TYPE); a type's keyword is NOT EXTENDING A TYPE/UNION.
 *
 * @param p  the parser
 * @return   the base's NAME
 */
static ast_node_t *base_type(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (t.type != TOK_IDENTIFIER) {
        rule_type(p, NULL, NULL);
        parser_raise(p, BASIC_ERR_EXPECTED_CLASS_TYPE, t.line);
    }
    ast_node_t       *name = parser_name(p, AST_NAME);
    const ast_node_t *base = parser_find_type(p, name);
    if (!parser_same_name(name, "OBJECT", 6) && !base) {
        parser_raise(p, BASIC_ERR_EXPECTED_IDENTIFIER, t.line);
    }
    if (base && base->op != TOK_NONE) {
        parser_raise(p, BASIC_ERR_EXPECTED_CLASS_TYPE, t.line); /* an alias of a keyword's type */
    }
    return name;
}

/**
 * Reads a TYPE's fields and member procedures, up to and with END TYPE,
 * with its STATIC fields, REDIM fields and CONSTs among the fields, and
 * its ENUMs apart. A
 * TYPE has at least one field, or a base it extends; one named as a
 * keyword proper (END) only if it has no member procedures, as in
 * FreeBASIC.
 *
 * @param p     the parser
 * @param node  the TYPE, which gets the fields in a, the procedures in b,
 *              the ENUMs in c; its base's name in d if it has one
 */
static void type_body(parser_t *p, ast_node_t *node) {
    bool       rtti = has_rtti(p, node);
    ast_list_t list, methods, enums;
    ast_list_init(&list);
    ast_list_init(&methods);
    ast_list_init(&enums);
    uint32_t  flags  = 0; /* PUBLIC until said otherwise */
    bool      united = node->flags & AST_UNION;
    members_t m      = { &list, NULL, false, united, true, 0 };
    for (;;) {
        parser_skip_separators(p);
        token_type_t next = lexer_peek(&p->lx).type;
        if (next == TOK_SOURCE_END) {
            parser_raise(p, BASIC_ERR_EXPECTED_END_TYPE, node->line);
        }
        if (next == TOK_PRIVATE || next == TOK_PUBLIC || next == TOK_PROTECTED) {
            flags = access(p);
        } else if (next == TOK_DECLARE) {
            ast_list_add(&methods, mark(rule_member_declaration(p, rtti), flags));
            if (!parser_at_statement_end(p)) {
                parser_junk(p);
            }
        } else if (next == TOK_STATIC) {
            ast_list_add(&list, mark(static_fields(p), flags));
        } else if (next == TOK_REDIM) {
            ast_list_add(&list, mark(redim_fields(p), flags));
        } else if (next == TOK_CONST) {
            ast_list_add(&list, mark(type_constants(p), flags));
        } else if (next == TOK_ENUM) {
            ast_list_add(&enums, rule_enum(p));
        } else if (!(united && next == TOK_TYPE) && next != TOK_UNION && fields_end(p)) {
            break;
        } else {
            m.access = flags;
            read_member(p, &m);
        }
    }

    /* END TYPE or END UNION, where fbc tells what is wrong with the whole. */
    token_t end = lexer_match(&p->lx, TOK_END);
    if (lexer_peek(&p->lx).type != (united ? TOK_UNION : TOK_TYPE)) {
        parser_raise(p, BASIC_ERR_EXPECTED_END_TYPE, end.line); /* END IF, END */
    }
    lexer_next(&p->lx);
    node->number = end.line; /* where fbc reports what the TYPE lacks */
    if (!has_fields(list.first) && !node->d) {
        parser_raise(p, BASIC_ERR_EMPTY_TYPE, end.line);
    }
    for (const ast_node_t *field = list.first; field && methods.first; field = field->next) {
        if (field->flags & AST_KEYWORD) {
            parser_raise(p, BASIC_ERR_KEYWORD_FIELDS_IN_CLASS, end.line);
        }
    }
    node->a = list.first;
    node->b = methods.first;
    node->c = enums.first;
}

/**
 * Reads FIELD = n after a TYPE's name (and base), if it is there: how its
 * fields would be packed, which changes nothing here; n must be a number
 * known before the program runs (check_types). It goes to body.
 *
 * @param p     the parser
 * @param node  the TYPE
 */
static void field_alignment(parser_t *p, ast_node_t *node) {
    token_t t;
    if (!lexer_optional_match(&p->lx, TOK_FIELD, &t)) {
        return;
    }
    if (!lexer_optional_match(&p->lx, TOK_EQUAL, NULL)) {
        parser_raise(p, BASIC_ERR_SYNTAX, t.line);
    }
    node->body = rule_expression(p);
}

/**
 * Reads the rest of UNION name [FIELD = n], its members, and END UNION: a
 * TYPE whose fields share their memory (AST_UNION). A UNION extends
 * nothing: EXTENDS is FIELDS WITH CONSTRUCTORS CANNOT BE PART OF UNION'S
 * ..., as fbc says of EXTENDS OBJECT.
 *
 * @param p     the parser, after the name
 * @param node  the TYPE
 * @return      the TYPE
 */
static ast_node_t *union_declaration(parser_t *p, ast_node_t *node) {
    node->flags |= AST_UNION;
    if (lexer_peek(&p->lx).type == TOK_EXTENDS) {
        parser_raise(p, BASIC_ERR_CONSTRUCTOR_IN_UNION, node->line);
    }
    field_alignment(p, node);
    if (!parser_at_statement_end(p)) {
        parser_unexpected(p);
    }
    type_body(p, node);
    note_type(p, node);
    return node;
}

/**
 * Reads TYPE name [EXTENDS base] [FIELD = n], its fields, and END TYPE; or TYPE name
 * AS type, or TYPE AS type name, ..., other names for a type. A TYPE may
 * stand in a block or a procedure, as in FreeBASIC, where only the block
 * sees it (collect_block_types), but cannot be typed at READY.
 *
 * @param p  the parser
 * @return   its TYPE node; for several names, one each, chained
 */
ast_node_t *rule_type_declaration(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    if (lexer_peek(&p->lx).type == TOK_LESS && rule_is_type_keyword(lexer_lookahead(&p->lx))) {
        parser_raise(p, BASIC_ERR_INVALID_DATA_TYPES, t.line); /* TYPE<INTEGER>(n) = 3 */
    }
    if (p->prompt) {
        parser_raise(p, BASIC_ERR_BLOCK_NOT_ALLOWED_AT_READY, t.line);
    }
    if (t.type == TOK_TYPE && lexer_optional_match(&p->lx, TOK_AS, NULL)) {
        return aliases(p, t.line);
    }
    parser_expect_unmarked(p, BASIC_ERR_DUPLICATED_DEFINITION);
    ast_node_t *node = rule_type_name(p, AST_TYPE);
    node->line       = t.line;
    if (t.type == TOK_UNION) {
        return union_declaration(p, node);
    }
    if (lexer_optional_match(&p->lx, TOK_AS, NULL)) {
        rule_typed(p, node);
        note_type(p, node);
        return node;
    }
    if (lexer_optional_match(&p->lx, TOK_EXTENDS, NULL)) {
        node->d = base_type(p);
    }
    field_alignment(p, node);
    if (!parser_at_statement_end(p)) {
        parser_unexpected(p); /* TYPE t FIELD = 1 AS INTEGER: SYNTAX, as fbc says */
    }

    type_body(p, node);
    note_type(p, node);
    return node;
}
