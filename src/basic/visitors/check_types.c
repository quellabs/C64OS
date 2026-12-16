/*
 * The check_types pass: the type of every value (docs/basic.md, "Types"
 * and "Operators"). It notes each expression's type on its node, and
 * raises TYPE MISMATCH where a string stands for a number or the other way
 * round. It also checks the built-in functions' and statements' arguments
 * against their signatures (builtins.h): their number (ARGUMENT COUNT
 * MISMATCH) and types, and that a value is only put into a variable or an
 * array element (CANNOT MODIFY A CONSTANT for a CONST, ARRAY ACCESS, INDEX
 * EXPECTED for a whole array, SYNTAX for anything else).
 *
 * The rules for operators: + adds two numbers or joins two strings; &
 * joins anything as text; comparisons take two of the same type and give
 * a number; every other operator takes numbers. A whole array (written as
 * its name, without indexes) is only an argument: to an array parameter,
 * or to UBOUND and LBOUND.
 *
 * A record (a value of a TYPE) only goes where a value is put or passed
 * as a whole: "=", an argument, a starting value, a FUNCTION's result;
 * there it must be of the same TYPE. Anywhere else, in operators, PRINT,
 * INPUT or a built-in, it is an error, unless an OPERATOR takes it: an
 * operator, a sign or one of the functions fbc counts as operators (ABS,
 * LEN and the others) with a record among its operands calls the
 * OPERATOR that fits them, an assignment to a record its TYPE's LET, a
 * compound one its TYPE's self version (+=), or else is done as the
 * operator and "=": a += b as a = a + b (operator.c). Where a number or
 * a string is wanted, a CAST of the record's TYPE converts it (convert.c):
 * to the type wanted, to the other operand's for an operator, else to the
 * most precise number. The error where none does is fbc's for the place.
 */
#include "basic/builtins.h"
#include "basic/numeric.h"
#include "basic/interpreter/number.h"
#include "basic/visitors/visitors.h"
#include "lib/analyzer.h"

typedef struct {
    ast_visitor_t base;
    semantic_t   *s;
    symbol_t     *procedure; /* the SUB or FUNCTION being checked, or NULL */
} checker_t;

static basic_type_t check_target(semantic_t *s, ast_node_t *node);
static void         check_assign(semantic_t *s, ast_node_t *node);
static basic_type_t is_type(semantic_t *s, ast_node_t *node);
static void         check_initializer(semantic_t *s, ast_node_t *value, const symbol_t *sym,
                                      const ast_node_t *bounds);
static void         check_arguments(semantic_t *s, const symbol_t *sym, ast_node_t *args);
static void         check_declaration(semantic_t *s, const ast_node_t *node);
static void         expect_variable(semantic_t *s, const ast_node_t *t);
static basic_type_t convert_type(semantic_t *s, ast_node_t *node);
static basic_type_t iif_type(semantic_t *s, ast_node_t *node);
static basic_type_t width_type(semantic_t *s, ast_node_t *node);
static basic_type_t view_print_type(semantic_t *s, ast_node_t *node);
static basic_type_t get_put_type(semantic_t *s, ast_node_t *node);
static basic_type_t index_type(semantic_t *s, ast_node_t *node);
static void         expect_starting_value(semantic_t *s, const ast_node_t *node, basic_type_t from);
static basic_type_t new_type(semantic_t *s, ast_node_t *node);
static basic_type_t indirect_type(semantic_t *s, ast_node_t *node, bool statement);
static void check_parameter_defaults(semantic_t *s, const ast_node_t *node, const symbol_t *owner);
static void expect_default_made(semantic_t *s, const symbol_t *record, uint32_t line);

/**
 * Checks that an expression has the given type.
 *
 * @param s     the analysis
 * @param node  the expression
 * @param type  the type it must have
 */
static void expect(semantic_t *s, ast_node_t *node, basic_type_t type) {
    if (check_expression(s, node) != type) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line);
    }
}

/**
 * Converts a record by a CAST of its TYPE where a number or string is
 * wanted; with none that converts it so, it is an error.
 *
 * @param s      the analysis
 * @param node   the value
 * @param want   the type wanted, as for cast_find
 * @param error  the error where none converts it
 */
static void convert(semantic_t *s, ast_node_t *node, token_type_t want, basic_error_code_t error) {
    if (check_expression(s, node) == TYPE_RECORD && !cast_to(s, node, want, NULL)) {
        semantic_raise(s, error, node->line);
    }
}

/**
 * The type as written of what a symbol holds, for a conversion to it.
 *
 * @param sym  the variable, array, field, parameter or FUNCTION
 * @return     its keyword: TOK_STRING or a number's
 */
static token_type_t symbol_keyword(const symbol_t *sym) {
    if (sym->declared != TOK_NONE) {
        return sym->declared;
    }
    return sym->type == TYPE_STRING ? TOK_STRING : TOK_DOUBLE;
}

/**
 * Whether a record of one TYPE goes where one of another is wanted: of
 * the same TYPE, or of one that extends it (only its base part is used).
 *
 * @param have  the record's TYPE
 * @param want  the TYPE wanted
 * @return      true if it does
 */
static bool related(const symbol_t *have, const symbol_t *want) {
    return have == want || symbols_base_level(have, want) > 0;
}

/**
 * Takes the parentheses off a starting value of a number or string:
 * TYPE(...) and (...) make a record of the TYPE wanted where one is
 * wanted, but for a number or string "(5)" is just its value.
 *
 * @param s     the analysis
 * @param node  the value, replaced by what it holds
 * @param type  the type wanted
 */
static void unwrap_value(semantic_t *s, ast_node_t *node, basic_type_t type) {
    while (node->kind == AST_RECORD && !node->symbol && type != TYPE_RECORD
           && (node->flags & AST_INITIALIZER)) {
        if (!node->a) {
            semantic_raise(s, BASIC_ERR_EXPECTED_EXPRESSION, node->line);
        }
        if (node->a->next) {
            semantic_raise(s, BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, node->line); /* = (1, 2) */
        }
        ast_node_t *next = node->next;
        *node            = *node->a;
        node->next       = next;
    }
}

/**
 * Gives a TYPE(...) written without its TYPE the type where its value
 * goes, as fbc's parser does (cAnonType, parser.ctxsym): the record of
 * the TYPE wanted, or for a number or string its one value as it is
 * (EXPECTED EXPRESSION for none, EXPECTED ')' for more, INVALID DATA
 * TYPES for a string where a number goes or the other way round).
 *
 * @param s       the analysis
 * @param node    the TYPE(...)
 * @param type    the type wanted
 * @param record  the TYPE wanted, for a record
 */
static void give_type(semantic_t *s, ast_node_t *node, basic_type_t type, const symbol_t *record) {
    if (type == TYPE_RECORD) {
        node->symbol = (symbol_t *)record;
        return;
    }
    if (!node->a) {
        semantic_raise(s, BASIC_ERR_EXPECTED_EXPRESSION, node->line); /* TYPE() */
    }
    if (node->a->next) {
        semantic_raise(s, BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, node->line);
    }
    basic_type_t value = check_expression(s, node->a);
    if ((value == TYPE_STRING) != (type == TYPE_STRING)) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, node->line);
    }
    ast_node_t *next = node->next;
    *node            = *node->a;
    node->next       = next;
}

/**
 * Gives every TYPE(...) without its TYPE in a value, through its
 * operators and IIF's choices, the type where the value goes
 * (give_type): an assignment's, a starting value's, a FUNCTION's result,
 * a parameter's. Anywhere else it is INCOMPLETE TYPE (record_type).
 *
 * @param s       the analysis
 * @param node    the value
 * @param type    the type wanted
 * @param record  the TYPE wanted, for a record
 */
static void give_context(semantic_t *s, ast_node_t *node, basic_type_t type,
                         const symbol_t *record) {
    if (!node) {
        return;
    }
    switch (node->kind) {
    case AST_RECORD:
        if (!node->symbol && node->op != TOK_IDENTIFIER && !(node->flags & AST_INITIALIZER)) {
            give_type(s, node, type, record);
        }
        break;
    case AST_BINARY:
    case AST_UNARY:
        give_context(s, node->a, type, record);
        give_context(s, node->b, type, record);
        break;
    case AST_IIF:
        give_context(s, node->b, type, record);
        give_context(s, node->c, type, record);
        break;
    default:
        break;
    }
}

/**
 * Checks that a value has the given type and, for a record, the given
 * TYPE or one that extends it.
 *
 * @param s       the analysis
 * @param node    the expression
 * @param type    the type it must have
 * @param record  the TYPE it must have, for a record
 */
static void expect_like(semantic_t *s, ast_node_t *node, basic_type_t type,
                        const symbol_t *record) {
    unwrap_value(s, node, type);
    if (node->kind == AST_RECORD && !node->symbol && type == TYPE_RECORD) {
        node->symbol = (symbol_t *)record;
    }
    expect(s, node, type);
    if (type == TYPE_RECORD && !related(node->symbol->record, record)) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line);
    }
}

/**
 * The field of a TYPE that has a given place in its records: its own, or
 * one of its base's, which come first.
 *
 * @param type  the TYPE
 * @param slot  the place
 * @return      the field
 */
static const symbol_t *field_at(const symbol_t *type, uint32_t slot) {
    while (type->base && slot < type->base->frame) {
        type = type->base;
    }
    const symbol_t *f = type->fields;
    while (f->slot != slot) {
        f = f->next;
    }
    return f;
}

/**
 * Whether a record made on the spot copies its one value, a record of its
 * own TYPE: TYPE<Vec>(v), or (v) as a starting value.
 *
 * @param s     the analysis
 * @param node  the RECORD, its TYPE known
 * @return      true if it does
 */
static bool is_copy(semantic_t *s, ast_node_t *node) {
    const ast_node_t *only = node->a;
    if (!only || only->next || only->kind == AST_LIST
        || (only->kind == AST_RECORD && !only->symbol)) {
        return false;
    }
    return check_expression(s, node->a) == TYPE_RECORD && only->symbol->record == node->symbol;
}

/**
 * Checks that a procedure that runs, a SUB or FUNCTION called or a
 * constructor or destructor, has a definition, not only its DECLARE
 * (UNDEFINED REFERENCE, as the linker says for fbc).
 *
 * @param s     the analysis
 * @param sym   the procedure, or NULL for none
 * @param line  the line it runs for
 */
static void expect_defined(semantic_t *s, const symbol_t *sym, uint32_t line) {
    if (sym && sym->node->kind == AST_DECLARE) {
        semantic_raise(s, BASIC_ERR_UNDEFINED_REFERENCE, line);
    }
}

/**
 * Makes a value into the argument of a constructor that makes the record
 * instead: the node becomes the CONSTRUCT, its old self the argument.
 *
 * @param s     the analysis
 * @param node  the value
 * @param ctor  the constructor
 */
static void wrap_construct(semantic_t *s, ast_node_t *node, symbol_t *ctor) {
    semantic_access(s, ctor, BASIC_ERR_NO_ACCESS_TO_CONSTRUCTOR, node->line);
    expect_defined(s, ctor, node->line);
    ast_node_t *inner = ast_new(s->arena, AST_NAME, node->line);
    *inner            = *node;
    inner->next       = NULL;

    ast_node_t *next = node->next;
    *node            = (ast_node_t){ 0 };
    node->kind       = AST_CONSTRUCT;
    node->line       = inner->line;
    node->symbol     = ctor;
    node->a          = inner;
    node->next       = next;
    check_arguments(s, ctor, node->a);
}

/**
 * Has a value that goes where a record of a TYPE with constructors is
 * made (a starting value, an argument, RETURN) made by one, as FreeBASIC
 * does: a value of another type by a constructor that takes it
 * (DIM r AS T = 5), a record of the TYPE that is copied, a variable's or
 * a FUNCTION's result, by a copy constructor if the TYPE has one. A
 * record of the TYPE made on the spot is the record itself, as is any
 * record of the TYPE for a BYREF parameter.
 *
 * @param s       the analysis
 * @param node    the value
 * @param record  the TYPE wanted, or NULL for a number or string
 * @param byref   true for a BYREF parameter
 */
static void construct_from(semantic_t *s, ast_node_t *node, const symbol_t *record, bool byref) {
    bool made = node->kind == AST_RECORD && (!node->symbol || related(node->symbol, record));
    if (!record || !record->constructors || made || node->kind == AST_LIST
        || node->kind == AST_CONSTRUCT) {
        return;
    }
    bool same = check_expression(s, node) == TYPE_RECORD && related(node->symbol->record, record);
    if (same && byref) {
        return;
    }

    /* A constructor that takes the value alone, if there is one. */
    symbol_t *ctor = select_constructor(s, record, node);
    if (ctor) {
        wrap_construct(s, node, ctor);
    }
}

/**
 * Whether FreeBASIC adds a copy constructor of its making beside a TYPE's
 * one constructor (semantic_copy_made), which then is overloaded: unless
 * that one is a copy constructor itself.
 *
 * @param type  the TYPE, with constructors
 * @return      true if it does
 */
static bool copy_beside(const symbol_t *type) {
    const symbol_t *ctor = type->constructors;
    if (ctor->next || !semantic_copy_made(type)) {
        return false;
    }
    return ctor->parameters != 1 || ctor->node->a->symbol->record != type;
}

/**
 * The error for values given to a record made on the spot of a TYPE that
 * has constructors of FreeBASIC's making only, as fbc gives it: as a
 * starting value, (value) is INVALID DATA TYPES and (values) EXPECTED ')',
 * fbc reading an expression in parentheses. TYPE<T>(values) calls its
 * constructors: a default and a copy one (semantic_copy_made) that none
 * fits, or the default one alone, which takes nothing (EXPECTED ')').
 *
 * @param node   the RECORD
 * @param count  how many values it has
 * @return       the error
 */
static basic_error_code_t made_values_error(const ast_node_t *node, uint32_t count) {
    if (node->flags & AST_INITIALIZER) {
        return count == 1 ? BASIC_ERR_INVALID_DATA_TYPES : BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS;
    }
    return semantic_copy_made(node->symbol) ? overload_unmatched(node->a, 1)
                                            : BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS;
}

/**
 * Checks a record made by one of its TYPE's constructors, TYPE<T>(5) or
 * T(5): the one the arguments fit (it becomes a CONSTRUCT), which runs and
 * so must be defined, as must the destructor. One record of the TYPE that
 * no constructor takes is copied.
 *
 * @param s     the analysis
 * @param node  the RECORD
 * @return      its type, TYPE_RECORD
 */
static basic_type_t constructor_type(semantic_t *s, ast_node_t *node) {
    const symbol_t *type   = node->symbol;
    bool            copy   = node->a && is_copy(s, node);
    bool            beside = copy_beside(type);
    symbol_t *ctor = select_overload(s, type->constructors, type->constructors, node->a, node->line,
                                     copy || beside ? OVERLOAD_OPTIONAL : OVERLOAD_REQUIRED);

    /* With the copy constructor beside it, the TYPE's one is overloaded. */
    if (!ctor && beside && !copy) {
        uint32_t most = type->constructors->parameters > 1 ? type->constructors->parameters : 1;
        semantic_raise(s, overload_unmatched(node->a, most), node->line);
    }
    if (!ctor) {
        node->flags |= AST_COPY;
        return TYPE_RECORD;
    }
    semantic_access(s, ctor, BASIC_ERR_NO_ACCESS_TO_CONSTRUCTOR, node->line);
    expect_defined(s, ctor, node->line);
    expect_defined(s, type->destructor, node->line);
    node->kind   = AST_CONSTRUCT;
    node->symbol = ctor;
    check_arguments(s, ctor, node->a);
    return TYPE_RECORD;
}

/**
 * Whether a TYPE's records start with a part of its base's, with fields.
 *
 * @param type  the TYPE
 * @return      true if they do
 */
static bool has_base_part(const symbol_t *type) {
    return type->base && type->base->frame > 0;
}

/**
 * Whether a value given for a part of a record (its base's part, or a
 * record field) is that part's whole value: (values) or a record; else
 * it is the part's first field's, and the values after it its others'.
 *
 * @param s    the analysis
 * @param arg  the value
 * @return     true if it is
 */
static bool whole_part(semantic_t *s, ast_node_t *arg) {
    if (arg->kind == AST_RECORD || arg->kind == AST_CONSTRUCT) {
        return true;
    }
    return arg->kind != AST_LIST && check_expression(s, arg) == TYPE_RECORD;
}

static ast_node_t *take_values(semantic_t *s, const symbol_t *type, ast_node_t **cursor);

/**
 * Takes the value of a part of a record from a list of values: one whole
 * value, or as many as the part has fields, gathered into a record of
 * the part's TYPE.
 *
 * @param s       the analysis
 * @param type    the part's TYPE
 * @param out     gets the value
 * @param cursor  the values left, moved past those taken
 */
static void take_part(semantic_t *s, const symbol_t *type, ast_list_t *out, ast_node_t **cursor) {
    ast_node_t *arg = *cursor;
    if (whole_part(s, arg)) {
        *cursor   = arg->next;
        arg->next = NULL;
        ast_list_add(out, arg);
        return;
    }
    ast_node_t *part = ast_new(s->arena, AST_RECORD, arg->line);
    part->symbol     = (symbol_t *)type;
    part->flags      = AST_PARENS;
    part->a          = take_values(s, type, cursor);
    ast_list_add(out, part);
}

/**
 * Takes the values of a record of a TYPE from a list of values, as fbc
 * reads them (parser-decl-symb-init.bas, hUDTInit): its base's part first,
 * then a value per field; a part (the base's, a record field) without
 * parentheses of its own takes the values that follow for its fields:
 * TYPE<Derived>(1, 2, 3) is TYPE<Derived>((1, 2), 3).
 *
 * @param s       the analysis
 * @param type    the TYPE
 * @param cursor  the values left, moved past those taken
 * @return        the values taken: the base's part (if the TYPE has one)
 *                and the fields', at most one each
 */
static ast_node_t *take_values(semantic_t *s, const symbol_t *type, ast_node_t **cursor) {
    ast_list_t out;
    ast_list_init(&out);
    uint32_t slot = 0;
    if (has_base_part(type)) {
        if (*cursor) {
            take_part(s, type->base, &out, cursor);
        }
        slot = type->base->frame;
    }
    for (; slot < type->frame && *cursor; slot++) {
        const symbol_t *field = field_at(type, slot);
        if (field->record && field->kind != SYM_ARRAY) {
            take_part(s, field->record, &out, cursor);
            continue;
        }
        ast_node_t *arg = *cursor;
        *cursor         = arg->next;
        arg->next       = NULL;
        ast_list_add(&out, arg);
    }
    return out.first;
}

/**
 * Checks the value of a record's base part: a record of the base's TYPE,
 * or of one that extends it (INVALID DATA TYPES else).
 *
 * @param s     the analysis
 * @param arg   the value
 * @param base  the base TYPE
 */
static void check_part(semantic_t *s, ast_node_t *arg, const symbol_t *base) {
    if (arg->kind == AST_RECORD && !arg->symbol) {
        arg->symbol = (symbol_t *)base;
    }
    if (check_expression(s, arg) != TYPE_RECORD || !related(arg->symbol->record, base)) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, arg->line);
    }
}

/**
 * Checks a record made on the spot: its values go to the TYPE's fields in
 * order, the fields left over keep their starting values. A PRIVATE field
 * given one is ILLEGAL MEMBER ACCESS outside the TYPE's member procedures. One value that
 * is a record of the TYPE itself is copied. Without a TYPE of its own or
 * from where it goes (give_context), TYPE(...) is INCOMPLETE TYPE, and
 * (...) a TYPE MISMATCH; without values, EXPECTED EXPRESSION, as fbc
 * reads none, but for a TYPE with a constructor, its own or of
 * FreeBASIC's making (semantic_initialized; a destructor gives none).
 *
 * @param s     the analysis
 * @param node  the RECORD
 * @return      its type, TYPE_RECORD
 */
static basic_type_t record_type(semantic_t *s, ast_node_t *node) {
    const symbol_t *type     = node->symbol;
    bool            anything = node->flags & AST_INITIALIZER;
    if (!type) {
        semantic_raise(s, anything ? BASIC_ERR_TYPE_MISMATCH : BASIC_ERR_INCOMPLETE_TYPE,
                       node->line);
    }
    semantic_expect_concrete(s, type, node->line);
    if (type->constructors) {
        return constructor_type(s, node);
    }
    if (!node->a && (node->flags & AST_PARENS) && !anything && !semantic_initialized(type)) {
        semantic_raise(s, BASIC_ERR_EXPECTED_EXPRESSION, node->line); /* TYPE<T>() */
    }
    uint32_t count = ast_list_count(node->a);
    if (is_copy(s, node)) {
        node->flags |= AST_COPY;
        return TYPE_RECORD;
    }

    /* A TYPE with a constructor takes no values (FreeBASIC's errors). */
    if (count > 0 && semantic_initialized(type)) {
        semantic_raise(s, made_values_error(node, count), node->line);
    }

    /* The values, a part's gathered (take_values); then the base's part
     * and the fields'. */
    ast_node_t *rest = node->a;
    node->a          = take_values(s, type, &rest);
    if (rest) {
        semantic_raise(s, BASIC_ERR_TOO_MANY_EXPRESSIONS, node->line);
    }
    ast_node_t *arg  = node->a;
    uint32_t    slot = 0;
    if (arg && has_base_part(type)) {
        check_part(s, arg, type->base);
        arg  = arg->next;
        slot = type->base->frame;
    }
    for (; arg; arg = arg->next, slot++) {
        const symbol_t *field = field_at(type, slot);
        semantic_access(s, field, BASIC_ERR_ILLEGAL_MEMBER_ACCESS, node->line);
        check_initializer(s, arg, field, field->node->a);
    }
    return TYPE_RECORD;
}

/**
 * Checks a starting value that is no list: a record for a record, which a
 * number or string is not, and a record converts to a number or string
 * only by a CAST (else INVALID DATA TYPES, as FreeBASIC says here); a
 * string for a number, or a number for a string, is INVALID DATA TYPES
 * too (but TYPE MISMATCH for a string CONST, as fbc says).
 *
 * @param s      the analysis
 * @param value  the value
 * @param sym    the variable, array, field or CONST it starts
 */
static void expect_start(semantic_t *s, ast_node_t *value, const symbol_t *sym) {
    if (sym->kind != SYM_CONST) {
        give_context(s, value, sym->type, sym->record); /* a CONST gives none, as in fbc */
    }
    unwrap_value(s, value, sym->type);
    bool record = value->kind == AST_RECORD || check_expression(s, value) == TYPE_RECORD;
    pointer_choose(s, value, sym->target);
    bool other = record && value->kind != AST_RECORD && value->kind != AST_CONSTRUCT
                 && !related(value->symbol->record, sym->record);
    if (sym->type == TYPE_RECORD && (!record || other)) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, value->line);
    }
    if (sym->type == TYPE_DOUBLE && !sym->target) {
        pointer_byte(s, value); /* AS INTEGER = z[1]: the character's code */
    }
    if (sym->type != TYPE_RECORD && value->kind != AST_RECORD) {
        convert(s, value, symbol_keyword(sym), BASIC_ERR_INVALID_DATA_TYPES);
        /* fbc's errors: a number for a string CONST is a TYPE MISMATCH. */
        bool string_const = sym->kind == SYM_CONST && sym->type == TYPE_STRING;
        if (check_expression(s, value) != sym->type) {
            semantic_raise(s, string_const ? BASIC_ERR_TYPE_MISMATCH : BASIC_ERR_INVALID_DATA_TYPES,
                           value->line); /* AS INTEGER = "a" */
        }
    }
    expect_like(s, value, sym->type, sym->record);
}

/**
 * Checks one dimension of an array's starting values: a list of at most
 * as many values as the dimension has elements, each a list again for the
 * next dimension, or a value of the array's type in the last.
 *
 * @param s      the analysis
 * @param list   the values, a LIST
 * @param array  the array or array field
 * @param range  the dimension's bounds, known before running
 */
static void check_dimension(semantic_t *s, ast_node_t *list, const symbol_t *array,
                            const ast_node_t *range) {
    double lower = 0, upper;
    if (list->kind != AST_LIST) {
        semantic_raise(s, BASIC_ERR_EXPECTED_OPENING_BRACE, list->line);
    }
    if ((range->a && !semantic_fold(range->a, &lower)) || !semantic_fold(range->b, &upper)) {
        semantic_raise(s, BASIC_ERR_VAR_LEN_ARRAY_INITIALIZED, list->line);
    }

    double room = number_round(upper) - number_round(lower) + 1;
    double used = 0;
    for (ast_node_t *value = list->a; value; value = value->next) {
        if (++used > room) {
            semantic_raise(s, BASIC_ERR_EXPECTED_CLOSING_BRACE, value->line);
        }
        if (range->next) {
            check_dimension(s, value, array, range->next);
        } else if (value->kind == AST_LIST) {
            semantic_raise(s, BASIC_ERR_SYNTAX, value->line);
        } else {
            expect_start(s, value, array);
        }
    }
}

/**
 * Checks a starting value against what it starts: a variable or field, or
 * an array or array field, whose values are written {...}.
 *
 * @param s       the analysis
 * @param value   the value (rule_initializer)
 * @param sym     the variable, array or field
 * @param bounds  an array's bounds (its DECL's RANGEs)
 */
static void check_initializer(semantic_t *s, ast_node_t *value, const symbol_t *sym,
                              const ast_node_t *bounds) {
    if (sym->kind != SYM_ARRAY) {
        if (value->kind == AST_LIST) {
            semantic_raise(s, BASIC_ERR_EXPECTED_ARRAY, value->line);
        }
        expect_start(s, value, sym);
        return;
    }
    if (sym->flags & SYM_DYNAMIC) {
        semantic_raise(s, BASIC_ERR_VAR_LEN_ARRAY_INITIALIZED, value->line);
    }
    check_dimension(s, value, sym, bounds);
}

/**
 * Checks an expression that must be a number or a string, not a record.
 *
 * @param s     the analysis
 * @param node  the expression
 * @return      its type
 */
static basic_type_t value_type(semantic_t *s, ast_node_t *node) {
    basic_type_t type = check_expression(s, node);
    if (type == TYPE_RECORD) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line);
    }
    return type;
}

/**
 * Checks an array's constant indexes against its constant bounds, as fbc
 * does when it checks bounds (as -exx): one outside is ARRAY OUT-OF-BOUNDS
 * before the program runs. A dynamic array's bounds are known only as it
 * runs.
 *
 * @param s        the analysis
 * @param array    the array, or a TYPE's array field
 * @param indexes  its indexes, checked
 */
static void expect_in_bounds(semantic_t *s, const symbol_t *array, const ast_node_t *indexes) {
    if (!array->node || (array->flags & SYM_DYNAMIC)) {
        return;
    }
    const ast_node_t *range = array->node->a;
    for (const ast_node_t *n = indexes; n && range && range->b; n = n->next, range = range->next) {
        double index, lower = 0, upper;
        if (semantic_fold(n, &index) && semantic_fold(range->b, &upper)
            && (!range->a || semantic_fold(range->a, &lower))) {
            index = number_round(index);
            if (index < number_round(lower) || index > number_round(upper)) {
                semantic_raise(s, BASIC_ERR_ARRAY_OUT_OF_BOUNDS, n->line);
            }
        }
    }
}

/**
 * Checks that every expression of a list is a number: an array's indexes,
 * where a record converts by a CAST of its TYPE (else INVALID ARRAY INDEX).
 *
 * @param s     the analysis
 * @param list  the expressions
 */
static void expect_numbers(semantic_t *s, ast_node_t *list) {
    for (ast_node_t *n = list; n; n = n->next) {
        convert(s, n, TOK_INTEGER, BASIC_ERR_INVALID_ARRAY_INDEX);
        expect(s, n, TYPE_DOUBLE);
    }
}

/**
 * Whether a node is a whole array: its name without indexes.
 *
 * @param node  the node
 * @return      true if it is
 */
static bool is_whole_array(const ast_node_t *node) {
    bool named = node->kind == AST_NAME || (node->kind == AST_MEMBER && symbols_is_place(node));
    return named && node->symbol && node->symbol->kind == SYM_ARRAY && !node->a;
}

/**
 * Checks a whole array, where one is wanted: an array's name, or a
 * record's array field, whose record is checked too.
 *
 * @param s     the analysis
 * @param node  the node
 * @return      true if it is a whole array
 */
static bool whole_array(semantic_t *s, ast_node_t *node) {
    if (!is_whole_array(node)) {
        return false;
    }
    if (node->kind == AST_MEMBER) {
        check_expression(s, node->b);
    }
    return true;
}

/**
 * Raises fbc's error for an array's name without indexes where an element
 * belongs: a() ends at its "(" (semantic_cut), as fbc reads it; a alone is
 * ARRAY ACCESS, INDEX EXPECTED (and a( cut off by the halt the parse error).
 *
 * @param s     the analysis
 * @param node  the array's NAME or MEMBER
 */
static void expect_indexed(semantic_t *s, const ast_node_t *node) {
    if (node->a) {
        return;
    }
    if ((node->flags & AST_PARENS) && !(node->flags & AST_HALTED)) {
        semantic_cut(s, node, 0);
    }
    semantic_raise(s, BASIC_ERR_ARRAY_INDEX_EXPECTED, node->line);
}

/**
 * Whether a number variable may stand for one of another type, BYREF, as
 * fbc's typeCalcMatch allows it: of the same type, or a whole number or
 * BOOLEAN of the same size, of either sign (INTEGER for LONGINT, BYTE for
 * BOOLEAN).
 *
 * @param want  the type wanted: the parameter's or the reference's
 * @param have  the variable's
 * @return      true if it may
 */
static bool byref_number_fits(token_type_t want, token_type_t have) {
    if (want == have) {
        return true;
    }
    return numeric_whole(want) && numeric_whole(have) && numeric_bits(want) == numeric_bits(have);
}

/**
 * Checks a variable given to a BYREF number parameter, which it stands
 * for (byref_number_fits); any other is a TYPE MISMATCH, as in fbc, and
 * so is a bit field, which has no address. A value that is no variable
 * is passed as a copy.
 *
 * @param s      the analysis
 * @param arg    the argument, a number
 * @param param  the parameter's DECL
 */
static void expect_byref_number(semantic_t *s, const ast_node_t *arg, const ast_node_t *param) {
    bool place = (arg->kind == AST_NAME || arg->kind == AST_MEMBER) && symbols_is_place(arg);
    if (!semantic_byref(param) || !(place || arg->kind == AST_INDEX)) {
        return;
    }
    token_type_t want = param->op == TOK_NONE ? TOK_DOUBLE : pointer_declared(param->op);
    if (symbols_is_bits(arg) || !byref_number_fits(want, numeric_keyword(arg))) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, arg->line);
    }
}

/**
 * Checks that a CONST value is not passed BYREF to a parameter that is
 * not CONST, through which it could be changed (INVALID ASSIGNMENT, as
 * fbc says). An array is always passed so.
 *
 * @param s      the analysis
 * @param arg    the argument, checked
 * @param param  the parameter's DECL
 */
static void expect_changeable_argument(semantic_t *s, const ast_node_t *arg,
                                       const ast_node_t *param) {
    bool byref = semantic_byref(param) || (param->flags & AST_ARRAY);
    if (byref && !(param->flags & AST_READONLY) && semantic_readonly(arg)) {
        semantic_raise(s, BASIC_ERR_INVALID_ASSIGNMENT, arg->line);
    }
}

/**
 * Converts a record given to a record parameter of another, unrelated
 * TYPE by a CAST of its own TYPE to the parameter's, as fbc does when no
 * constructor takes it (hCheckCastOvlEx).
 *
 * @param s       the analysis
 * @param arg     the argument
 * @param record  the parameter's TYPE
 */
static void cast_to_record(semantic_t *s, ast_node_t *arg, const symbol_t *record) {
    if (arg->kind == AST_RECORD || arg->kind == AST_CONSTRUCT
        || check_expression(s, arg) != TYPE_RECORD || related(arg->symbol->record, record)) {
        return;
    }
    cast_to(s, arg, TOK_IDENTIFIER, record);
}

/**
 * A STRING of no name, to hold a copy of a string argument a ZSTRING PTR
 * parameter takes (pass_text): in the frame of the procedure being
 * checked, else global.
 *
 * @param s     the analysis
 * @param line  the argument's line
 * @return      the variable
 */
static symbol_t *text_copy(semantic_t *s, uint32_t line) {
    ast_arena_t *arena = s->procedure ? s->arena : s->symbols->arena; /* as its frame lives */
    symbol_t    *sym   = ast_alloc(arena, sizeof(symbol_t), line);
    *sym               = (symbol_t){ .kind = SYM_VARIABLE, .line = line };
    sym->type          = TYPE_STRING;
    sym->declared      = TOK_STRING;
    symbols_give_slot(s->symbols, s->procedure, sym);
    return sym;
}

/**
 * Gives a ZSTRING PTR parameter a string argument as fbc does
 * (hStrArgToStrPtrParam): the address of its text, STRPTR of it. A STRING
 * passes its own (0 for an empty one), so the procedure may change it; a
 * STRING * n or ZSTRING * n its characters; a literal its place
 * (resolve_literal); any other value a copy in a STRING of no name, the
 * ADDRESS's symbol, of the procedure's frame where there is one (AST_TEXT),
 * as fbc copies it into a temporary STRING.
 *
 * @param s      the analysis
 * @param arg    the argument
 * @param param  the parameter's DECL
 */
static void pass_text(semantic_t *s, ast_node_t *arg, const ast_node_t *param) {
    if (!pointer_takes_text(param) || check_expression(s, arg) != TYPE_STRING) {
        return;
    }
    ast_node_t *text = ast_new(s->arena, arg->kind, arg->line);
    ast_node_t *next = arg->next;
    *text            = *arg;
    text->next       = NULL;
    *arg             = (ast_node_t){ .kind = AST_ADDRESS, .line = text->line, .op = TOK_STRPTR };
    arg->a           = text;
    arg->next        = next;
    if (text->kind == AST_STRING) {
        resolve_literal(s, arg);
    } else if (!symbols_is_place(text)) {
        arg->flags  = AST_TEXT;
        arg->symbol = text_copy(s, arg->line);
    }
    check_expression(s, arg);
}

/**
 * Checks the arguments of a call of a SUB or FUNCTION against its
 * parameters (their number was checked when it was resolved); one left
 * out passes its parameter's value. A string given to a ZSTRING PTR
 * passes its text's address (pass_text).
 *
 * @param s     the analysis
 * @param sym   the SUB or FUNCTION
 * @param args  the arguments
 */
static void check_arguments(semantic_t *s, const symbol_t *sym, ast_node_t *args) {
    const ast_node_t *param = sym->node->a;
    for (ast_node_t *arg = args; arg && param; arg = arg->next, param = param->next) {
        if (arg->kind == AST_OMITTED) {
            continue; /* the parameter's value is passed */
        }
        basic_type_t    type   = semantic_keyword_type(param->op);
        const symbol_t *record = param->symbol->record;
        if (!(param->flags & AST_ARRAY)) {
            pass_text(s, arg, param);
            give_context(s, arg, type, record);
            construct_from(s, arg, record, semantic_byref(param));
            if (type == TYPE_DOUBLE && check_expression(s, arg) == TYPE_DOUBLE) {
                pointer_choose(s, arg, param->symbol->target);
            }
            if (type != TYPE_RECORD && arg->kind != AST_RECORD) {
                convert(s, arg, pointer_declared(param->op), BASIC_ERR_TYPE_MISMATCH);
            }
            if (record) {
                cast_to_record(s, arg, record);
            }
            expect_like(s, arg, type, record);
            if (type == TYPE_DOUBLE) {
                expect_byref_number(s, arg, param);
            }
            expect_changeable_argument(s, arg, param);
            continue;
        }

        /* An array parameter takes a whole array of the same type, a(). */
        if (is_whole_array(arg) && !(arg->flags & AST_PARENS)) {
            semantic_raise(s, BASIC_ERR_ARRAY_INDEX_EXPECTED, arg->line);
        }
        if (!whole_array(s, arg) || arg->symbol->type != type || arg->symbol->record != record) {
            semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, arg->line);
        }
        fixed_expect_array(s, param->symbol, arg);
        expect_changeable_argument(s, arg, param);
        arg->type = type;
    }
}

/**
 * Converts a record given to a built-in by a CAST of its TYPE, raising
 * the error fbc gives there when none does: the type its parameter has
 * in fbc, a STRING or a whole number (for RND a DOUBLE; STRING's
 * character a whole number, else a STRING). Some never take one.
 *
 * @param s        the analysis
 * @param keyword  the built-in's keyword
 * @param index    the argument's place in the signature
 * @param arg      the argument, a record
 * @param letter   its letter in the signature
 */
static void record_argument(semantic_t *s, token_type_t keyword, uint32_t index, ast_node_t *arg,
                            char letter) {
    token_type_t want = letter == 'S' ? TOK_STRING : TOK_INTEGER;
    switch (keyword) {
    case TOK_LEFT:
    case TOK_RIGHT:
    case TOK_VAL:
    case TOK_VALINT:
    case TOK_VALLNG:
    case TOK_VALUINT:
    case TOK_VALULNG:
        /* fbc's overloaded LEFT, RIGHT and VAL functions take a STRING's
         * CAST only. */
        if (index > 0 || !cast_to(s, arg, TOK_STRING, NULL)) {
            semantic_raise(s, BASIC_ERR_NO_MATCHING_OVERLOAD, arg->line);
        }
        return;
    case TOK_STR:
        convert(s, arg, TOK_STRING, BASIC_ERR_INVALID_DATA_TYPES);
        return;
    case TOK_CHR:
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, arg->line);
    case TOK_HEX:
    case TOK_OCT:
    case TOK_BIN:
        if (index == 0) {
            semantic_raise(s, BASIC_ERR_AMBIGUOUS_OVERLOAD, arg->line);
        }
        break;
    case TOK_POKE:
    case TOK_POKE32:
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, arg->line);
    case TOK_RND:
        want = TOK_DOUBLE;
        break;
    default:
        break;
    }
    if (letter == 'X' && cast_to(s, arg, TOK_INTEGER, NULL)) {
        return;
    }
    convert(s, arg, letter == 'X' ? TOK_STRING : want, BASIC_ERR_TYPE_MISMATCH);
}

/**
 * Checks what UBOUND or LBOUND takes, a whole array, as fbc reads it
 * there (cVarOrDeref): only an operation's first operand, so EXPECTED ')'
 * after an array followed by an operator; EXPECTED IDENTIFIER for an
 * operator in front; INVALID DATA TYPES for a number or a numeric CONST;
 * TYPE MISMATCH for an array's element; EXPECTED ARRAY for any other
 * name, call or string.
 *
 * @param s    the analysis
 * @param arg  the argument
 */
static void expect_array(semantic_t *s, ast_node_t *arg) {
    const ast_node_t *first = arg;
    while (first->kind == AST_BINARY) {
        first = first->a;
    }
    if (first->kind == AST_UNARY) {
        semantic_raise_early(s, BASIC_ERR_EXPECTED_IDENTIFIER, arg->line);
    }
    expect_variable(s, first);

    /* The array's name alone, or with "()" that fbc does not read. */
    bool named = first->kind == AST_NAME || (first->kind == AST_MEMBER && symbols_is_place(first));
    if (!named || !first->symbol || first->symbol->kind != SYM_ARRAY) {
        semantic_raise_early(s, BASIC_ERR_EXPECTED_ARRAY, arg->line);
    }
    if (first->a) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, arg->line);
    }
    if (first != arg) {
        semantic_raise_early(s, BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, arg->line);
    }
    if (arg->flags & AST_PARENS) {
        semantic_cut(s, arg, 0);
    }
    whole_array(s, arg);
}

/**
 * Checks a name a file.bi function takes as a ZSTRING PTR, as fbc does:
 * a string, whose text is passed, or a pointer or whole number, the
 * address of the text (fbc warns: PASSING SCALAR AS POINTER); a floating
 * number is INVALID DATA TYPES, anything else TYPE MISMATCH.
 *
 * @param s    the analysis
 * @param arg  the argument
 */
static void expect_name(semantic_t *s, ast_node_t *arg) {
    basic_type_t type = check_expression(s, arg);
    if (type == TYPE_STRING) {
        return;
    }
    if (type != TYPE_DOUBLE) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, arg->line);
    }
    if (!numeric_whole(numeric_keyword(arg))) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, arg->line);
    }
}

/**
 * Checks memory a built-in takes BYREF AS ANY, as fbc's CLEAR does: a
 * variable, element, field or what a pointer points to, of any type, whose
 * address is passed (the argument becomes @ of it); a number is taken for
 * the address itself, as fbc passes it. Anything else is TYPE MISMATCH.
 *
 * @param s    the analysis
 * @param arg  the argument
 */
static void expect_memory(semantic_t *s, ast_node_t *arg) {
    basic_type_t type = check_expression(s, arg);
    if (symbols_is_bits(arg)) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, arg->line); /* it has no address */
    }
    if (!symbols_is_place(arg) && arg->kind != AST_DEREF) {
        if (type != TYPE_DOUBLE) {
            semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, arg->line);
        }
        return;
    }
    ast_node_t *place = ast_new(s->arena, arg->kind, arg->line);
    ast_node_t *next  = arg->next;
    *place            = *arg;
    place->next       = NULL;
    *arg              = (ast_node_t){ .kind = AST_ADDRESS, .line = place->line, .op = TOK_AT };
    arg->a            = place;
    arg->next         = next;
    check_expression(s, arg);
}

static void expect_image(semantic_t *s, ast_node_t *image);

/**
 * Whether a type is one of DIR's out_attrib: a whole number of 4 or 8
 * bytes, as fbc's overloads take LONG and LONGINT, signed or not.
 *
 * @param type  the type's keyword
 * @return      true if it is
 */
static bool attribute_type(token_type_t type) {
    uint32_t bytes = numeric_bytes(type);
    return numeric_whole(type) && (bytes == 4 || bytes == 8);
}

/**
 * Checks an argument a function fills (O), DIR's out_attrib: a variable,
 * as fbc's BYREF overloads take it, or a pointer, or a number that is
 * the address (0: none), as its pointer overloads take one.
 *
 * @param s    the analysis
 * @param arg  the argument
 */
static void expect_filled(semantic_t *s, ast_node_t *arg) {
    if (check_expression(s, arg) != TYPE_DOUBLE) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, arg->line);
    }
    if (arg->target) {
        token_type_t to = arg->target->declared;
        if (to == TOK_ANY) {
            semantic_raise(s, BASIC_ERR_AMBIGUOUS_OVERLOAD, arg->line);
        }
        if (!attribute_type(to)) {
            semantic_raise(s, BASIC_ERR_NO_MATCHING_OVERLOAD, arg->line);
        }
        return;
    }
    if (symbols_is_place(arg)) {
        if (!attribute_type(numeric_keyword(arg))) {
            semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, arg->line);
        }
        check_target(s, arg);
        arg->flags |= AST_OUT;
    }
}

/**
 * Checks one argument of a built-in against its letter in the signature.
 *
 * @param s       the analysis
 * @param arg     the argument
 * @param letter  D, S, X, A, V, T, Z, R, I or O (builtins.h)
 */
static void check_letter(semantic_t *s, ast_node_t *arg, char letter) {
    switch (letter) {
    case 'O':
        expect_filled(s, arg);
        break;
    case 'D':
        expect(s, arg, TYPE_DOUBLE);
        break;
    case 'I':
        expect_image(s, arg);
        break;
    case 'S':
        expect(s, arg, TYPE_STRING);
        break;
    case 'A':
        expect_array(s, arg);
        arg->type = arg->symbol->type;
        break;
    case 'V':
        if (check_target(s, arg) != TYPE_DOUBLE) {
            semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, arg->line);
        }
        break;
    case 'Z':
        expect_name(s, arg);
        break;
    case 'T':
        if (check_target(s, arg) != TYPE_STRING) {
            semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, arg->line);
        }
        break;
    case 'R':
        expect_memory(s, arg);
        break;
    default: /* X: a value of either type */
        value_type(s, arg);
        break;
    }
}

/**
 * The error for a call of a built-in with too few or too many arguments:
 * ARGUMENT COUNT MISMATCH; for CHR, ERR and a run-time procedure of
 * FreeBASIC's or a header's (NOW) without parameters EXPECTED ')', and for
 * an overloaded one NO MATCHING
 * OVERLOADED FUNCTION, as fbc says. fbc reads IMAGECREATE's by its own
 * rule: EXPECTED ',' for too few, EXPECTED ')' for too many.
 *
 * @param sig    the built-in's signature
 * @param count  how many arguments it was given
 * @return       the error
 */
static basic_error_code_t count_error(const builtin_t *sig, uint32_t count) {
    if (sig->keyword == TOK_IMAGECREATE) {
        return count < sig->min ? BASIC_ERR_EXPECTED_COMMA : BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS;
    }
    if (sig->keyword == TOK_CHR) {
        return BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS; /* fbc reads 32 codes at most */
    }
    if (sig->max == 0
        && (token_runtime(sig->keyword) || token_declared(sig->keyword)
            || sig->keyword == TOK_ERR)) {
        return BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS; /* TIMER(1), ERR(1) */
    }
    if (!token_runtime(sig->keyword)) {
        return BASIC_ERR_ARGUMENT_COUNT_MISMATCH;
    }
    return token_overloaded(sig->keyword) ? BASIC_ERR_NO_MATCHING_OVERLOAD
                                          : BASIC_ERR_ARGUMENT_COUNT_MISMATCH;
}

/**
 * Checks an argument of an overloaded run-time procedure (LEFT, HEX ...)
 * against its parameter's type: a string for a number or a number for a
 * string fits none of its overloads (NO MATCHING OVERLOADED FUNCTION).
 * What a ZSTRING PTR points to fits a number's as a UBYTE, as fbc scores
 * it, and so is a TYPE MISMATCH once one is chosen.
 *
 * @param s       the analysis
 * @param sig     the procedure's signature
 * @param arg     the argument, checked
 * @param letter  its parameter's letter
 */
static void expect_overload_fits(semantic_t *s, const builtin_t *sig, const ast_node_t *arg,
                                 char letter) {
    if (!token_runtime(sig->keyword) || !token_overloaded(sig->keyword)) {
        return;
    }
    if (arg->flags & AST_HALTED) {
        semantic_raise_early(s, BASIC_ERR_NO_MATCHING_OVERLOAD, arg->line); /* LEFT("a", */
    }
    if (letter == 'D' && pointer_reaches_zstring(arg)) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, arg->line); /* HEX(*z): fits, then fails */
    }
    if ((letter == 'D' && arg->type == TYPE_STRING)
        || (letter == 'S' && arg->type == TYPE_DOUBLE)) {
        semantic_raise(s, BASIC_ERR_NO_MATCHING_OVERLOAD, arg->line);
    }
}

/**
 * Checks the arguments of a built-in function or statement.
 *
 * @param s     the analysis
 * @param sig   its signature
 * @param args  the arguments
 * @param line  the line, for the error
 */
static void check_builtin(semantic_t *s, const builtin_t *sig, ast_node_t *args, uint32_t line) {
    uint32_t count = ast_list_count(args);
    if ((count < sig->min || count > sig->max) && token_runtime(sig->keyword)) {
        semantic_raise_early(s, count_error(sig, count), line); /* fbc's at the list's end */
    }
    if (count < sig->min || count > sig->max) {
        semantic_raise(s, count_error(sig, count), line);
    }

    /* DIR(out_attrib): the next entry, its attributes in a variable or
     * through a pointer, as fbc's overloads without a pattern take it. */
    if (sig->keyword == TOK_DIR && count == 1 && args && args->kind != AST_OMITTED
        && check_expression(s, args) != TYPE_STRING) {
        expect_filled(s, args);
        return;
    }

    /* INSTR(s, find) leaves out its first argument, INSTR(start, s, find). */
    uint32_t skip = (sig->flags & BUILTIN_OPTIONAL_FIRST) && count < sig->max ? 1 : 0;
    uint32_t i    = 0;
    for (ast_node_t *arg = args; arg; arg = arg->next, i++) {
        if (arg->kind == AST_OMITTED) {
            if (!(sig->flags & BUILTIN_OMIT)) {
                semantic_raise(s, BASIC_ERR_SYNTAX, arg->line);
            }
            continue;
        }
        char letter = sig->args[i + skip];
        if (letter >= 'a' && letter <= 'z') {
            letter = (char)(letter - 'a' + 'A'); /* one that may be left out */
        }
        if (letter != 'A' && letter != 'V' && letter != 'T' && letter != 'R' && letter != 'O'
            && check_expression(s, arg) == TYPE_RECORD) {
            record_argument(s, sig->keyword, i + skip, arg, letter);
        }
        expect_overload_fits(s, sig, arg, letter);
        check_letter(s, arg, letter);
        if (fixed_reads_whole(sig->keyword)) {
            fixed_read_whole(arg);
        }
    }
}

/**
 * Whether the program's SUB or FUNCTION named as an overloaded run-time
 * procedure takes a call's arguments: as many as its parameters, each of
 * its parameter's type (a record of its TYPE or one extending it).
 *
 * @param s     the analysis
 * @param proc  the SUB or FUNCTION
 * @param args  the arguments
 * @return      true if it does: the call is then its
 */
static bool user_overload_fits(semantic_t *s, const symbol_t *proc, ast_node_t *args) {
    if (ast_list_count(args) != proc->parameters) {
        return false;
    }
    const ast_node_t *param = proc->node->a;
    for (ast_node_t *arg = args; arg; arg = arg->next, param = param->next) {
        if (arg->kind == AST_OMITTED || (param->flags & AST_ARRAY) || arg->kind == AST_RECORD) {
            return false;
        }
        basic_type_t type = check_expression(s, arg);
        if (type != semantic_keyword_type(param->op)
            || (type == TYPE_RECORD && !related(arg->symbol->record, param->symbol->record))) {
            return false;
        }
    }
    return true;
}

/**
 * Chooses, for a call of a SUB or FUNCTION that others of its name
 * overload (SUB name OVERLOAD), the one that fits the arguments best, as
 * for a member procedure (select_overload): among those of its scope, the
 * main program's or its namespace's.
 *
 * @param s     the analysis
 * @param node  the NAME or CALL, resolved to one of them
 */
static void choose_procedure(semantic_t *s, ast_node_t *node) {
    const symbol_t *sym = node->symbol;
    if (sym->flags & SYM_OVERLOADED) {
        node->symbol = select_overload(s, sym->home ? sym->home->symbols : s->symbols->main.symbols,
                                       sym, node->a, node->line, OVERLOAD_REQUIRED);
    }
}

/**
 * The program's SUB or FUNCTION named as an overloaded run-time procedure
 * that takes a call's arguments (user_overload_fits): the one resolved,
 * or one of those overloading it.
 *
 * @param s     the analysis
 * @param user  the one resolved; NULL for none
 * @param args  the arguments
 * @return      the one that takes them, or NULL if none does
 */
static const symbol_t *user_overload(semantic_t *s, const symbol_t *user, ast_node_t *args) {
    if (!user || !(user->flags & SYM_OVERLOADED)) {
        return user && user_overload_fits(s, user, args) ? user : NULL;
    }
    for (const symbol_t *m = user->home ? user->home->symbols : s->symbols->main.symbols; m;
         m                 = m->next) {
        if ((m->flags & SYM_OVERLOADED) && symbols_named(m, user->name, user->length)
            && user_overload_fits(s, m, args)) {
            return m;
        }
    }
    return NULL;
}

/**
 * The type of a name used as a value: a variable, an array element, or a
 * FUNCTION's result.
 *
 * @param s     the analysis
 * @param node  the NAME, resolved
 * @return      its type
 */
static basic_type_t name_type(semantic_t *s, ast_node_t *node) {
    if (node->symbol->kind == SYM_FUNCTION) {
        choose_procedure(s, node);
    }
    const symbol_t *sym = node->symbol;
    if (sym->kind == SYM_SUB) {
        semantic_raise(s, BASIC_ERR_SYNTAX, node->line); /* an overload that gives none */
    }
    if (sym->kind == SYM_FUNCTION) {
        expect_defined(s, sym, node->line);
        check_arguments(s, sym, node->a);
    } else if (sym->kind == SYM_ARRAY) {
        expect_indexed(s, node);
        expect_numbers(s, node->a);
        expect_in_bounds(s, sym, node->a);
    }
    return sym->type;
}

/**
 * Whether a member procedure is named after its TYPE's name (Type.name),
 * or by its name alone where there is no THIS, rather than on a record.
 *
 * @param member  the MEMBER, resolved
 * @return        true if it is
 */
static bool type_qualified(const ast_node_t *member) {
    const ast_node_t *base = member->b;
    return base && base->kind == AST_NAME && base->symbol && base->symbol->kind == SYM_TYPE;
}

/**
 * Checks a call of a member procedure: chooses among those of its name by
 * the arguments (select_overload), then checks them. A PRIVATE one is
 * ILLEGAL MEMBER ACCESS outside its TYPE's member procedures, one that is
 * not STATIC MEMBER ISN'T STATIC after the TYPE's name (Type.name), one
 * that is ABSTRACT cannot be called on BASE (NON-VIRTUAL CALL TO ABSTRACT
 * METHOD), and one that is declared but never defined cannot be called
 * (UNDEFINED REFERENCE), unless ABSTRACT: the record's TYPE overrides it.
 * A CONST record only calls CONST ones (semantic_expect_const_self).
 *
 * @param s       the analysis
 * @param member  the MEMBER that names it, resolved
 * @param args    the arguments
 */
static void check_method(semantic_t *s, ast_node_t *member, ast_node_t *args) {
    if (!symbols_is_method(member->symbol)) {
        semantic_raise(s, BASIC_ERR_EXPECTED_EQUAL, member->line); /* r.field as a statement */
    }
    member->symbol = select_overload(s, member->symbol->owner->methods, member->symbol, args,
                                     member->line, OVERLOAD_REQUIRED);
    if (member->b && member->b->kind == AST_BASE && (member->symbol->flags & SYM_ABSTRACT)) {
        semantic_raise(s, BASIC_ERR_CALL_TO_ABSTRACT, member->line);
    }
    semantic_access(s, member->symbol, BASIC_ERR_ILLEGAL_MEMBER_ACCESS, member->line);
    if (type_qualified(member) && !(member->symbol->flags & SYM_STATIC_MEMBER)) {
        semantic_raise(s, BASIC_ERR_MEMBER_NOT_STATIC, member->line);
    }
    if (member->symbol->node->kind == AST_DECLARE && !(member->symbol->flags & SYM_ABSTRACT)) {
        semantic_raise(s, BASIC_ERR_UNDEFINED_REFERENCE, member->line);
    }
    semantic_expect_const_self(s, member->symbol, member->b, member->line);
    check_arguments(s, member->symbol, args);
}

/**
 * The type of a record's field, used as a value or a target, checking the
 * record before it and the field's indexes.
 *
 * @param s     the analysis
 * @param node  the MEMBER, resolved
 * @return      its type
 */
static basic_type_t member_type(semantic_t *s, ast_node_t *node) {
    if (!type_qualified(node)) {
        check_expression(s, node->b);
    }

    /* A CAST's call, which a conversion chose. */
    if ((node->symbol->flags & SYM_OPERATOR) && node->symbol->node->oper == TOK_CAST) {
        return node->symbol->type;
    }

    /* A member FUNCTION's result, or a PROPERTY's getter's; a SUB gives
     * none. */
    if (symbols_is_method(node->symbol)) {
        if (node->symbol->flags & SYM_PROPERTY) {
            property_get(s, node, node->flags & AST_PARENS);
        }
        check_method(s, node, node->a);
        if (node->symbol->kind == SYM_SUB) {
            semantic_raise(s, BASIC_ERR_SYNTAX, node->line);
        }
        return node->symbol->type;
    }

    if (node->symbol->kind == SYM_ARRAY) {
        expect_indexed(s, node);
        expect_numbers(s, node->a);
        expect_in_bounds(s, node->symbol, node->a);
    }
    return node->symbol->type;
}

/**
 * Makes an operation with a record among its operands the call of the
 * OPERATOR that fits them; with none, it is a TYPE MISMATCH.
 *
 * @param s     the analysis
 * @param node  the BINARY, UNARY or BUILTIN, its operands checked
 * @param args  its operands, as a list
 * @return      the call's type
 */
static basic_type_t record_operation(semantic_t *s, ast_node_t *node, ast_node_t *args) {
    symbol_t *op = operator_global(s, node->op, args, node->line);
    if (!op) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line);
    }
    operator_call(s, node, op, args);
    return name_type(s, node);
}

/**
 * Raises TYPE MISMATCH for an operator fbc does not allow on a BOOLEAN
 * (ast-node-bop.bas, ast-node-uop.bas): any but the bitwise ones, "=",
 * "<>", ANDALSO and ORELSE (numeric_boolean_operator), and any sign; NOT
 * takes one.
 *
 * @param s     the analysis
 * @param node  the UNARY or BINARY, or a compound ASSIGN, its operands
 *              numbers
 */
static void expect_boolean_operator(semantic_t *s, const ast_node_t *node) {
    bool unary   = node->kind == AST_UNARY;
    bool boolean = numeric_keyword(node->a) == TOK_BOOLEAN
                   || (!unary && numeric_keyword(node->b) == TOK_BOOLEAN);
    bool allowed = unary ? node->op == TOK_NOT : numeric_boolean_operator(node->op);
    if (boolean && !allowed) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line);
    }
}

/**
 * The type of a sign's or NOT's result, checking its operand: a number,
 * or a record or ENUM an OPERATOR takes (a record without one, its most
 * precise CAST).
 *
 * @param s     the analysis
 * @param node  the UNARY
 * @return      its type
 */
static basic_type_t unary_type(semantic_t *s, ast_node_t *node) {
    basic_type_t type      = check_expression(s, node->a);
    bool         overloads = type == TYPE_RECORD || (type == TYPE_DOUBLE && enum_of(node->a));
    if (overloads && operator_global(s, node->op, node->a, node->line)) {
        return record_operation(s, node, node->a);
    }
    if (type == TYPE_RECORD) {
        convert(s, node->a, TOK_NONE, BASIC_ERR_TYPE_MISMATCH);
        type = check_expression(s, node->a);
    }
    if (type != TYPE_DOUBLE && !pointer_byte(s, node->a)) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line); /* -*z is the code's */
    }
    expect_boolean_operator(s, node);
    return TYPE_DOUBLE;
}

/**
 * Makes a node the size it gives, an INTEGER known before the program
 * runs, as fbc makes SIZEOF, and LEN of anything but a string.
 *
 * @param node  the SIZEOF or BUILTIN
 * @param size  the size
 */
static void become_size(ast_node_t *node, uint64_t size) {
    *node = (ast_node_t){
        .kind = AST_NUMBER, .line = node->line, .numeric = TOK_INTEGER, .next = node->next
    };
    node->whole  = (int64_t)size;
    node->number = (double)size;
    node->type   = TYPE_DOUBLE;
}

/**
 * Whether a type as written names a TYPE that nothing defines
 * (SYM_INCOMPLETE), through its aliases.
 *
 * @param s      the analysis
 * @param typed  the node with the type
 * @return       true if it does
 */
static bool named_incomplete(semantic_t *s, const ast_node_t *typed) {
    const symbol_t *type = typed->op == TOK_IDENTIFIER ? semantic_type(s, typed->c) : NULL;
    while (type && type->node->op == TOK_IDENTIFIER) {
        type = semantic_type(s, type->node->c); /* an alias */
    }
    return type && (type->flags & SYM_INCOMPLETE);
}

/**
 * The type of SIZEOF, which becomes the size: a type's, a field's
 * (Type.field), or an expression's, which is checked but never worked out
 * (a whole array's is one element's).
 *
 * @param s     the analysis
 * @param node  the SIZEOF
 * @return      TYPE_DOUBLE
 */
static basic_type_t sizeof_type(semantic_t *s, ast_node_t *node) {
    uint64_t size;
    if (!node->a && named_incomplete(s, node)) {
        semantic_raise(s, BASIC_ERR_INCOMPLETE_TYPE, node->line);
    }
    if (node->symbol) {
        size = size_of_symbol(s, node->symbol);
    } else if (!node->a) {
        size = size_of_type(s, node);
    } else {
        if ((node->a->flags & AST_PARENS) || !whole_array(s, node->a)) {
            check_expression(s, node->a);
        }
        size = size_of_value(s, node->a);
    }
    become_size(node, size);
    return TYPE_DOUBLE;
}

/**
 * Works out LEN of what is no string as SIZEOF does, as fbc's hLen does:
 * of a whole array, one element's size; of a record no OPERATOR LEN
 * takes, its TYPE's. A number's is operator_on_number's.
 *
 * @param s     the analysis
 * @param node  the BUILTIN, of one argument
 * @return      true if the call became the size
 */
static bool len_as_size(semantic_t *s, ast_node_t *node) {
    ast_node_t *arg   = node->a;
    bool        whole = !(arg->flags & AST_PARENS) && whole_array(s, arg); /* a() is a cut */
    if (whole
        || (check_expression(s, arg) == TYPE_RECORD
            && !operator_global(s, TOK_LEN, arg, node->line))) {
        become_size(node, size_of_value(s, arg));
        return true;
    }
    return false;
}

/**
 * Checks a number given to a built-in function fbc counts as an operator
 * (ABS, SIN, LEN ...): LEN of a number is its size in bytes, which the
 * call becomes, as fbc's SIZEOF; the others take no BOOLEAN (INVALID DATA
 * TYPES, as fbc's operators).
 *
 * @param s     the analysis
 * @param node  the BUILTIN, of one argument, a number
 * @return      true if the call became LEN's number
 */
static bool operator_on_number(semantic_t *s, ast_node_t *node) {
    token_type_t type = numeric_keyword(node->a);
    if (node->op == TOK_LEN) {
        become_size(node, numeric_bytes(type));
        return true;
    }
    if (type == TOK_BOOLEAN) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, node->line); /* ABS(TRUE) */
    }
    return false;
}

/**
 * The type of a built-in function's result, checking its arguments; a
 * record given to one fbc counts as an operator calls the OPERATOR of its
 * name instead, or else is converted by its most precise CAST.
 *
 * @param s     the analysis
 * @param node  the BUILTIN
 * @return      its type
 */
static basic_type_t builtin_type(semantic_t *s, ast_node_t *node) {
    const symbol_t *user = user_overload(s, node->symbol, node->a);
    if (user && user->kind == SYM_FUNCTION) {
        node->kind   = AST_NAME; /* the program's FUNCTION of the run-time one's name */
        node->symbol = (symbol_t *)user;
        node->text   = user->name;
        node->length = user->length;
        return name_type(s, node);
    }
    ast_node_t *arg = node->a;
    if (node->op == TOK_LEN && arg && !arg->next && len_as_size(s, node)) {
        return TYPE_DOUBLE;
    }
    if (token_operator_function(node->op) && arg && !arg->next
        && check_expression(s, arg) == TYPE_RECORD) {
        if (operator_global(s, node->op, arg, node->line) || node->op == TOK_LEN) {
            return record_operation(s, node, arg);
        }
        convert(s, arg, TOK_NONE, BASIC_ERR_INVALID_DATA_TYPES);
    }
    bool operand = token_operator_function(node->op) && arg && !arg->next;
    if (operand && node->op != TOK_LEN && check_expression(s, arg) == TYPE_STRING) {
        pointer_byte(s, arg); /* ABS(*z): a character's code, as fbc's operators take it */
    }
    if (operand && check_expression(s, arg) == TYPE_DOUBLE && operator_on_number(s, node)) {
        return TYPE_DOUBLE;
    }
    const builtin_t *sig = builtin_function(node->op);
    check_builtin(s, sig, node->a, node->line);
    return sig->result;
}

/**
 * Converts an operand that is a record by a CAST of its TYPE, as fbc does
 * for an operator no OPERATOR takes (ast-node-bop.bas, hConvertUDT_l):
 * for & to a STRING; else to the other operand's type, or to the most
 * precise number. With none, it is a TYPE MISMATCH.
 *
 * @param s     the analysis
 * @param node  the BINARY, its operands checked
 */
static void convert_operands(semantic_t *s, const ast_node_t *node) {
    ast_node_t *operands[2] = { node->a, node->b };
    bool        both        = node->a->type == TYPE_RECORD && node->b->type == TYPE_RECORD;
    for (int i = 0; i < 2; i++) {
        ast_node_t       *self  = operands[i];
        const ast_node_t *other = operands[1 - i];
        if (self->type != TYPE_RECORD) {
            continue;
        }
        if (node->op == TOK_AMPERSAND) {
            convert(s, self, TOK_STRING, BASIC_ERR_TYPE_MISMATCH);
            continue;
        }
        if (both || !cast_to(s, self, value_keyword(other), NULL)) {
            convert(s, self, TOK_NONE, BASIC_ERR_TYPE_MISMATCH);
        }
    }
}

/**
 * Raises DIVISION BY ZERO for "\" or MOD by a constant that is 0 as a
 * whole number (0.2 too), as fbc does before the program runs.
 *
 * @param s        the analysis
 * @param op       the operator's token
 * @param divisor  its right operand, checked
 */
static void expect_divisor(semantic_t *s, token_type_t op, const ast_node_t *divisor) {
    double value;
    if ((op == TOK_BACKSLASH || op == TOK_MOD) && divisor->type == TYPE_DOUBLE
        && semantic_fold(divisor, &value) && number_round(value) == 0) {
        semantic_raise(s, BASIC_ERR_DIVISION_BY_ZERO, divisor->line);
    }
}

/**
 * The type of an operator's result, checking its operands: the call of
 * the OPERATOR that fits them, where a record or an ENUM is among them
 * and one does, as in fbc (ast-node-bop.bas).
 *
 * @param s     the analysis
 * @param node  the BINARY
 * @return      its type
 */
static basic_type_t binary_type(semantic_t *s, ast_node_t *node) {
    basic_type_t left    = check_expression(s, node->a);
    basic_type_t right   = check_expression(s, node->b);
    bool         records = left == TYPE_RECORD || right == TYPE_RECORD;
    bool         enums =
        left == TYPE_DOUBLE && right == TYPE_DOUBLE && (enum_of(node->a) || enum_of(node->b));
    if (records || enums) {
        node->a->next = node->b;
        if (operator_global(s, node->op, node->a, node->line)) {
            return record_operation(s, node, node->a);
        }
        node->a->next = NULL;
    }
    if (records) {
        convert_operands(s, node);
        left  = check_expression(s, node->a);
        right = check_expression(s, node->b);
    }

    /* A character a ZSTRING PTR reaches, with a number: its code (*z + 1). */
    if (node->op != TOK_AMPERSAND && left == TYPE_STRING && right == TYPE_DOUBLE
        && pointer_byte(s, node->a)) {
        left = TYPE_DOUBLE;
    }
    if (node->op != TOK_AMPERSAND && right == TYPE_STRING && left == TYPE_DOUBLE
        && pointer_byte(s, node->b)) {
        right = TYPE_DOUBLE;
    }
    if (left == TYPE_DOUBLE && right == TYPE_DOUBLE && node->op != TOK_AMPERSAND) {
        expect_boolean_operator(s, node); /* TRUE + 1; TRUE & 1 joins texts */
        if (pointer_binary(s, node)) {
            return TYPE_DOUBLE;
        }
    }

    switch (node->op) {
    case TOK_AMPERSAND:
        return TYPE_STRING;
    case TOK_PLUS:
        if (left == right) {
            return left;
        }
        break;
    case TOK_EQUAL:
    case TOK_UNEQUAL:
    case TOK_LESS:
    case TOK_GREATER:
    case TOK_LESS_EQUAL:
    case TOK_GREATER_EQUAL:
        if (left == right) {
            return TYPE_DOUBLE;
        }
        break;
    default:
        if (left == TYPE_DOUBLE && right == TYPE_DOUBLE) {
            expect_divisor(s, node->op, node->b);
            return TYPE_DOUBLE;
        }
        break;
    }
    semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line);
}

/**
 * Notes what a checked expression points to, if it is a pointer: a
 * variable's, element's, field's or FUNCTION's target; IIF's when both
 * its values are pointers. Operators and the like note theirs when they
 * are checked.
 *
 * @param node  the expression
 */
static void note_target(ast_node_t *node) {
    if ((node->kind == AST_NAME || node->kind == AST_MEMBER) && node->symbol) {
        node->target = node->symbol->target;
    } else if (node->kind == AST_IIF && node->b->target && node->c->target) {
        node->target = node->b->target;
    }
}

/**
 * Checks an expression and notes its type on it, and on every part of it.
 *
 * @param s     the analysis
 * @param node  the expression, its names resolved
 * @return      its type
 */
basic_type_t check_expression(semantic_t *s, ast_node_t *node) {
    basic_type_t type;
    switch (node->kind) {
    case AST_NUMBER:
        type = TYPE_DOUBLE;
        break;
    case AST_STRING:
        type = TYPE_STRING;
        break;
    case AST_NAME:
        type = name_type(s, node);
        break;
    case AST_MEMBER:
        type = member_type(s, node);
        break;
    case AST_RECORD:
        type = record_type(s, node);
        break;
    case AST_CONSTRUCT:
        type = TYPE_RECORD; /* its arguments were checked when it was made */
        break;
    case AST_BASE:
        type = TYPE_RECORD;
        break;
    case AST_IS:
        type = is_type(s, node);
        break;
    case AST_CONVERT:
        type = convert_type(s, node);
        break;
    case AST_IIF:
        type = iif_type(s, node);
        break;
    case AST_INDEX:
        type = index_type(s, node);
        break;
    case AST_SIZEOF:
        type = sizeof_type(s, node);
        break;
    case AST_WIDTH:
        type = width_type(s, node);
        break;
    case AST_VIEW_PRINT:
        type = view_print_type(s, node);
        break;
    case AST_GET:
    case AST_PUT:
        type = get_put_type(s, node);
        break;
    case AST_BUILTIN:
        type = builtin_type(s, node);
        if (node->op == TOK_ALLOCATE || node->op == TOK_CALLOCATE || node->op == TOK_REALLOCATE
            || node->op == TOK_CLEAR || node->op == TOK_SCREENPTR || node->op == TOK_IMAGECREATE) {
            node->target = pointer_any(s, node->line); /* ANY PTR */
        }
        if (node->op == TOK_ERFN || node->op == TOK_ERMN) {
            node->target = pointer_zstring(s, node->line); /* ZSTRING PTR */
        }
        break;
    case AST_UNARY:
        type = unary_type(s, node);
        break;
    case AST_BINARY:
        type = binary_type(s, node);
        break;
    case AST_ADDRESS:
        type = pointer_address_type(s, node);
        break;
    case AST_DEREF:
        type = pointer_deref_type(s, node);
        break;
    case AST_NEW:
        type = new_type(s, node);
        break;
    case AST_INDIRECT:
        type = indirect_type(s, node, false);
        break;
    default: /* an argument left out, where a value is needed */
        semantic_raise(s, BASIC_ERR_SYNTAX, node->line);
    }
    node->type = type;
    note_target(node);
    return type;
}

/**
 * Works out the type of CINT<n> or CUINT<n> from n, a constant number of
 * bits (EXPECTED CONSTANT otherwise): 8, 16, 32 or 64 (INVALID SIZE
 * otherwise), as fbc does (hIntegerTypeFromBitSize).
 *
 * @param s     the analysis
 * @param node  the CONVERT, whose op becomes the type
 */
static void sized_type(semantic_t *s, ast_node_t *node) {
    static const token_type_t types[] = { TOK_BYTE, TOK_SHORT, TOK_LONG, TOK_LONGINT };
    double                    bits;
    check_expression(s, node->b);
    if (node->b->type != TYPE_DOUBLE || !semantic_fold(node->b, &bits)) {
        semantic_raise(s, BASIC_ERR_EXPECTED_CONSTANT, node->line);
    }

    for (int i = 0; i < 4; i++) {
        if (bits == 8 << i) {
            node->op = numeric_signedness(types[i], node->op == TOK_UINTEGER);
            node->b  = NULL;
            return;
        }
    }
    semantic_raise(s, BASIC_ERR_INVALID_SIZE, node->line);
}

/**
 * Converts a record for a conversion to a number or string: only by a CAST
 * of its TYPE to exactly that type, as fbc's conversions take a record
 * (AST_CONVOPT_EXACT_CAST); else TYPE MISMATCH.
 *
 * @param s     the analysis
 * @param node  the CONVERT, its value a checked record
 */
static void convert_record(semantic_t *s, ast_node_t *node) {
    const symbol_t *cast = cast_find(node->a->symbol->record, node->op, NULL);
    if (!cast || cast->declared != node->op) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line);
    }
    cast_to(s, node->a, node->op, NULL);
}

/**
 * The type CSIGN or CUNSG converts a value to: the signed or unsigned
 * type of its size; a floating-point number or a string stays as it is.
 * fbc reads a string in quotes, a ZSTRING, into a BYTE for CSIGN, a bug
 * not copied (docs/basic.md).
 *
 * @param s     the analysis
 * @param node  the CONVERT, its value checked
 * @return      the type's keyword
 */
static token_type_t signedness_type(semantic_t *s, const ast_node_t *node) {
    if (node->a->type == TYPE_RECORD) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line);
    }
    if (node->a->type == TYPE_STRING) {
        return TOK_STRING;
    }
    return numeric_signedness(numeric_keyword(node->a), node->op == TOK_CUNSG);
}

/**
 * Whether a conversion converts nothing, as fbc makes none (astNewCONV):
 * a string to a string, a number to its own type or one of its size and
 * sign (INTEGER and LONGINT), a record to its own TYPE. The value then
 * stands for itself: CINT(n) passes n BYREF. A BOOLEAN is its own type,
 * though a BYTE has its size.
 *
 * @param node  the CONVERT, its value checked
 * @return      true if it does
 */
static bool converts_nothing(const ast_node_t *node) {
    if (node->a->type != TYPE_DOUBLE) {
        return node->op == TOK_STRING || node->op == TOK_IDENTIFIER;
    }
    token_type_t from = numeric_keyword(node->a), to = node->op;
    if (!numeric_whole(from) || !numeric_whole(to) || from == TOK_BOOLEAN || to == TOK_BOOLEAN) {
        return from == to;
    }
    return numeric_bits(from) == numeric_bits(to) && numeric_unsigned(from) == numeric_unsigned(to);
}

/**
 * Raises what a conversion that cannot be made raises: TYPE MISMATCH, or
 * EXPECTED POINTER for CPTR's and for one to a pointer (fbc's
 * AST_CONVOPT_PTRONLY).
 *
 * @param s     the analysis
 * @param node  the CONVERT
 */
static void cast_mismatch(semantic_t *s, const ast_node_t *node) {
    bool cptr = (node->flags & AST_CPTR) || node->op == TOK_PTR;
    semantic_raise(s, cptr ? BASIC_ERR_EXPECTED_POINTER : BASIC_ERR_TYPE_MISMATCH, node->line);
}

/**
 * Whether a number may become a pointer, or a pointer a number, as fbc
 * allows it (astCheckConvNonPtrToPtr, hCheckPtr): a whole number as wide
 * as a pointer, 64 bits, or a constant 0 of any whole type.
 *
 * @param keyword  the number's type (numeric_keyword)
 * @param value    the number, or NULL for the type a pointer becomes
 * @return         true if it may
 */
static bool pointer_wide(token_type_t keyword, const ast_node_t *value) {
    if (!numeric_whole(keyword)) {
        return false;
    }
    double number;
    if (value && semantic_constant(value) && semantic_fold(value, &number) && number == 0) {
        return true; /* CBYTE(0), FALSE */
    }
    return keyword != TOK_BOOLEAN && numeric_bits(keyword) == 64;
}

/**
 * Checks a conversion to or from a pointer: a pointer becomes any
 * pointer; a number a pointer, or a pointer a number, only as
 * pointer_wide allows (else cast_mismatch).
 *
 * @param s     the analysis
 * @param node  the CONVERT, its value checked
 * @param from  the value's type
 */
static void pointer_cast(semantic_t *s, ast_node_t *node, basic_type_t from) {
    bool to_pointer = node->op == TOK_PTR, from_pointer = node->a->target != NULL;
    if (from != TYPE_DOUBLE || (!to_pointer && !from_pointer)) {
        return;
    }
    if (to_pointer && !from_pointer && !pointer_wide(numeric_keyword(node->a), node->a)) {
        cast_mismatch(s, node);
    }
    if (!to_pointer && node->op != TOK_IDENTIFIER && !pointer_wide(node->op, NULL)) {
        cast_mismatch(s, node);
    }
}

/**
 * Checks a conversion and gives it its type (CSIGN and CUNSG as
 * signedness_type). A string converts to a string, one in quotes too
 * (where fbc, which keeps it as a ZSTRING, says TYPE MISMATCH: a bug not
 * copied, docs/basic.md); or it is read into a number as READ
 * reads it. A number cannot become a string (TYPE
 * MISMATCH). A record converts to its own TYPE or by its CAST
 * (convert_record). A conversion that converts nothing becomes its value
 * (converts_nothing), but one to a CONST type, whose value is CONST
 * (semantic_readonly).
 *
 * @param s     the analysis
 * @param node  the CONVERT, resolved
 * @return      its type
 */
static basic_type_t convert_type(semantic_t *s, ast_node_t *node) {
    if (node->b) {
        sized_type(s, node);
    }
    basic_type_t from = check_expression(s, node->a);
    if (node->op == TOK_CSIGN || node->op == TOK_CUNSG) {
        node->op = signedness_type(s, node);
    }
    if (node->flags & AST_INITIALIZER) {
        expect_starting_value(s, node, from);
    }

    /* What each type converts to. */
    if (node->op == TOK_STRING && node->c) {
        fixed_cast(s, node); /* CAST(ZSTRING * n, x) */
    }
    pointer_cast(s, node, from);
    if (node->op == TOK_PTR) {
        if (from != TYPE_DOUBLE) {
            cast_mismatch(s, node);
        }
        node->target = pointer_target(s, node); /* CAST(INTEGER PTR, n) */
        return TYPE_DOUBLE;
    }
    if (node->op == TOK_IDENTIFIER
        && (from != TYPE_RECORD || node->a->symbol->record != node->c->symbol)) {
        cast_mismatch(s, node);
    }
    if (from == TYPE_RECORD && node->op != TOK_IDENTIFIER) {
        convert_record(s, node);
        from = node->a->type;
    }
    if (node->op == TOK_STRING && from != TYPE_STRING) {
        cast_mismatch(s, node);
    }

    if (converts_nothing(node) && !(node->flags & (AST_READONLY | AST_INITIALIZER))
        && semantic_enum(node) == enum_of(node->a)) {
        ast_node_t *next = node->next;
        *node            = *node->a;
        node->next       = next;
        return node->type;
    }
    return node->op == TOK_STRING ? TYPE_STRING : TYPE_DOUBLE;
}

/**
 * Checks the value of TYPE<type> value as fbc checks a starting value of
 * its temporary variable (cAnonType): a STRING * n or ZSTRING * n is
 * TYPE MISMATCH, a string for a number or the other way round INVALID
 * DATA TYPES.
 *
 * @param s     the analysis
 * @param node  the CONVERT
 * @param from  its value's type
 */
static void expect_starting_value(semantic_t *s, const ast_node_t *node, basic_type_t from) {
    if (node->op == TOK_STRING && node->c) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line);
    }
    if (from != TYPE_RECORD && (from == TYPE_STRING) != (node->op == TOK_STRING)) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, node->line);
    }
}

/**
 * Checks IIF, as fbc does (astNewIIF): the condition a number (INVALID
 * DATA TYPES otherwise). A constant condition picks its value before the
 * program runs, without checking the other: the IIF becomes it. Else
 * both values are numbers, strings, or records of one TYPE (INVALID DATA
 * TYPES otherwise); two numbers give the higher of their types
 * (numeric_keyword).
 *
 * @param s     the analysis
 * @param node  the IIF, resolved
 * @return      its type
 */
static basic_type_t iif_type(semantic_t *s, ast_node_t *node) {
    double       value;
    basic_type_t condition = check_expression(s, node->a);
    basic_type_t yes       = check_expression(s, node->b);
    basic_type_t no        = check_expression(s, node->c);
    if (condition != TYPE_DOUBLE) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, node->line);
    }
    if (semantic_constant(node->a) && semantic_fold(node->a, &value)) {
        ast_node_t *next = node->next;
        *node            = value != 0 ? *node->b : *node->c;
        node->next       = next;
        return node->type;
    }

    if (yes != no || (yes == TYPE_RECORD && node->b->symbol->record != node->c->symbol->record)) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, node->line);
    }
    return yes;
}

/**
 * Checks IS, in fbc's order (parser-expr-binary.bas, cIsExpression): its
 * operand must be a record (EXPECTED A CLASS, TYPE OR UNION SYMBOL TYPE)
 * whose records know their TYPE (SYMBOL TYPE HAS NO RUN-TIME TYPE INFO),
 * the type a TYPE (EXPECTED END-OF-LINE where the name is none, as fbc
 * stops reading there) that does too and extends the operand's (TYPES
 * HAVE NO HIERARCHICAL RELATION).
 *
 * @param s     the analysis
 * @param node  the IS, resolved
 * @return      its type: a number, -1 if the record is of that TYPE (or
 *              one extending it), else 0
 */
static basic_type_t is_type(semantic_t *s, ast_node_t *node) {
    if (check_expression(s, node->a) != TYPE_RECORD) {
        semantic_raise(s, BASIC_ERR_EXPECTED_UDT_TYPE, node->line);
    }
    const symbol_t *have = node->a->symbol->record;
    if (!(have->flags & SYM_RTTI)) {
        semantic_raise(s, BASIC_ERR_NO_RTTI, node->line);
    }
    if (node->op != TOK_IDENTIFIER) {
        semantic_raise(s, BASIC_ERR_EXPECTED_UDT_TYPE, node->line);
    }
    if (!node->symbol) {
        semantic_raise(s, BASIC_ERR_EXPECTED_END_OF_LINE, node->line);
    }
    if (!(node->symbol->flags & SYM_RTTI)) {
        semantic_raise(s, BASIC_ERR_NO_RTTI, node->line);
    }
    if (!symbols_base_level(node->symbol, have)) {
        semantic_raise(s, BASIC_ERR_TYPES_NOT_RELATED, node->line);
    }
    return TYPE_DOUBLE;
}

/**
 * Checks that the records a target's field belongs to are no PROPERTY's
 * that has a setter: fbc takes r.name.x as the setter's, which has no
 * field x (UNDEFINED SYMBOL). A getter's alone is a record that is no
 * variable's.
 *
 * @param s     the analysis
 * @param base  what comes before the target's ".", resolved
 */
static void expect_no_setter(semantic_t *s, const ast_node_t *base) {
    for (; base->kind == AST_MEMBER; base = base->b) {
        const symbol_t *sym = base->symbol;
        if (!(sym->flags & SYM_PROPERTY)) {
            continue;
        }
        for (const symbol_t *m = sym->owner->methods; m; m = m->next) {
            if (m->kind == SYM_SUB && symbols_named(m, sym->name, sym->length)) {
                semantic_raise(s, BASIC_ERR_UNDEFINED_SYMBOL, base->line);
            }
        }
    }
}

/* What a conversion or IIF stands for where a variable belongs. */
typedef enum {
    HELD_VARIABLE, /* a variable, an array's element or a field */
    HELD_CALL,     /* a FUNCTION's call */
    HELD_VALUE,    /* any other value */
} held_t;

/**
 * Whether a conversion converts between whole numbers of one size, of
 * either sign: fbc makes no conversion of it (astNewCONV's doconv), which
 * an assignment takes away (astRemoveNoConvCAST): CUNSG(n) = -1 sets n.
 * To or from a BOOLEAN it converts.
 *
 * @param node  the CONVERT, checked
 * @return      true if it does
 */
static bool converts_bits_alone(const ast_node_t *node) {
    if (node->a->type != TYPE_DOUBLE || (node->flags & AST_INITIALIZER)) {
        return false;
    }
    token_type_t from = numeric_keyword(node->a);
    if (from == TOK_BOOLEAN || node->op == TOK_BOOLEAN) {
        return from == node->op;
    }
    return numeric_whole(from) && numeric_whole(node->op)
           && numeric_bits(from) == numeric_bits(node->op);
}

/**
 * Checks a conversion or IIF where a variable belongs (an assignment's
 * target, SWAP's, what READ fills) and makes it what fbc takes it as: a
 * conversion that converts nothing, or only between whole numbers of one
 * size, becomes its value; an IIF of a constant condition the value it
 * picks.
 *
 * @param s     the analysis
 * @param node  the CONVERT or IIF, which becomes its value
 * @return      what that stands for
 */
static held_t reduce_target(semantic_t *s, ast_node_t *node) {
    check_expression(s, node);
    while (node->kind == AST_CONVERT && converts_bits_alone(node)) {
        ast_node_t *next = node->next;
        *node            = *node->a;
        node->next       = next;
    }

    const symbol_t *sym = node->symbol;
    if ((node->kind == AST_NAME && sym && (sym->kind == SYM_VARIABLE || sym->kind == SYM_ARRAY))
        || (node->kind == AST_MEMBER && !symbols_is_method(sym))) {
        return HELD_VARIABLE;
    }
    if ((node->kind == AST_NAME && sym && sym->kind == SYM_FUNCTION)
        || (node->kind == AST_MEMBER && symbols_is_method(sym))) {
        return HELD_CALL;
    }
    return HELD_VALUE;
}

/**
 * Checks an operand that must be a variable (SWAP's, what READ or INPUT
 * fills) if it is a conversion or IIF: it must stand for one (else
 * INVALID DATA TYPES, as fbc says), which it becomes (reduce_target).
 *
 * @param s     the analysis
 * @param node  the operand
 */
static void expect_converted_variable(semantic_t *s, ast_node_t *node) {
    if ((node->kind == AST_CONVERT || node->kind == AST_IIF)
        && reduce_target(s, node) != HELD_VARIABLE) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, node->line);
    }
}

/**
 * Checks a statement that starts with a conversion, IIF or "("
 * (rule_converted_assignment), as fbc does: one standing for a variable
 * is assigned to (without "=": EXPECTED '='); a call in parentheses, or
 * one an IIF picks, is made (with more after it: EXPECTED END-OF-LINE);
 * anything else, (n + 1) = 5, is INVALID DATA TYPES. fbc takes a conversion of a call as the call too, a
 * bug not copied (docs/basic.md).
 *
 * @param s     the analysis
 * @param node  the ASSIGN; its target becomes the variable
 * @return      true if the assignment goes on to it, false for a call
 */
static bool converted_assign(semantic_t *s, ast_node_t *node) {
    bool   converted = node->a->kind == AST_CONVERT;
    held_t held      = reduce_target(s, node->a);
    bool   alone     = !node->b && !(node->flags & AST_HALTED);
    if (held == HELD_VALUE || (held == HELD_CALL && converted)) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, node->line);
    }
    if (held == HELD_CALL) {
        if (!alone) {
            semantic_raise(s, BASIC_ERR_EXPECTED_END_OF_LINE, node->line);
        }
        return false;
    }
    if (!node->b) {
        semantic_raise(s, BASIC_ERR_EXPECTED_EQUAL, node->line);
    }
    return true;
}

/**
 * Checks what a character of a string, s[i], follows, as fbc's
 * cStrIdxOrMemberDeref takes it: a string variable, element or field (a
 * STRING * n or ZSTRING * n too), or IIF of strings. fbc stops before the
 * "[" after a CONST, a SUB or an IIF of numbers (EXPECTED END-OF-LINE),
 * fails after a FUNCTION's value, a member procedure or an operation
 * (SYNTAX); a whole array is ARRAY ACCESS, INDEX EXPECTED; a number, a
 * record or another s[i] is EXPECTED POINTER, as fbc says of what it
 * then takes for a pointer.
 *
 * @param s     the analysis
 * @param base  what the "[" follows, resolved
 */
static void index_base(semantic_t *s, ast_node_t *base) {
    const symbol_t *sym = base->symbol;
    if (base->kind == AST_NAME && sym) {
        if (sym->kind == SYM_CONST || sym->kind == SYM_SUB) {
            semantic_raise(s, BASIC_ERR_EXPECTED_END_OF_LINE, base->line);
        }
        if (sym->kind == SYM_ARRAY && !base->a) {
            semantic_raise(s, BASIC_ERR_ARRAY_INDEX_EXPECTED, base->line);
        }
        if (sym->kind != SYM_VARIABLE && sym->kind != SYM_ARRAY) {
            semantic_raise(s, BASIC_ERR_SYNTAX, base->line);
        }
    } else if (base->kind == AST_MEMBER) {
        if (symbols_is_method(sym)) {
            semantic_raise(s, BASIC_ERR_SYNTAX, base->line);
        }
        if (!symbols_is_place(base)) {
            semantic_raise(s, BASIC_ERR_EXPECTED_END_OF_LINE, base->line); /* f().s[0] */
        }
    } else if (base->kind == AST_NUMBER || base->kind == AST_STRING) {
        semantic_raise(s, BASIC_ERR_EXPECTED_END_OF_LINE, base->line);
    } else if (base->kind != AST_IIF && base->kind != AST_INDEX && base->kind != AST_DEREF) {
        semantic_raise(s, BASIC_ERR_SYNTAX, base->line);
    }

    /* What it holds; an IIF of numbers, or one whose condition picked a
     * literal, ends before the "[". */
    basic_type_t type = check_expression(s, base);
    bool iif = base->kind == AST_IIF || base->kind == AST_NUMBER || base->kind == AST_STRING;
    if (iif && (type != TYPE_STRING || base->kind != AST_IIF)) {
        semantic_raise(s, BASIC_ERR_EXPECTED_END_OF_LINE, base->line);
    }
    if (type != TYPE_STRING) {
        semantic_raise(s, BASIC_ERR_EXPECTED_POINTER, base->line);
    }
}

/**
 * Checks s[i], a character of a string, a UBYTE: what it follows
 * (index_base; in parentheses a string known before the program runs,
 * ("ab")[1]), and its index, a number (INVALID ARRAY INDEX for a
 * string, or a record no CAST makes a number).
 *
 * @param s     the analysis
 * @param node  the INDEX
 * @return      its type, a number
 */
static basic_type_t index_type(semantic_t *s, ast_node_t *node) {
    if (pointer_index(s, node)) {
        return node->type; /* p[i], now *(p + i) */
    }

    /* A string fbc folds into one literal, ("a" + "b")[1]: its characters. */
    const ast_node_t *base = node->a;
    bool folded = base->kind == AST_STRING || (base->kind == AST_BINARY && semantic_constant(base));
    if (!(node->flags & AST_PARENS) || !folded || check_expression(s, node->a) != TYPE_STRING) {
        index_base(s, node->a);
    }
    convert(s, node->b, TOK_INTEGER, BASIC_ERR_INVALID_ARRAY_INDEX);
    if (check_expression(s, node->b) != TYPE_DOUBLE) {
        semantic_raise(s, BASIC_ERR_INVALID_ARRAY_INDEX, node->line);
    }
    return TYPE_DOUBLE;
}

/**
 * Checks a character of a string, s[i], that a value is put into: its
 * string must be a variable's, an element's or a field's (an IIF's is
 * SYNTAX), one that may be changed (CANNOT MODIFY A CONSTANT).
 *
 * @param s     the analysis
 * @param node  the INDEX
 * @return      its type, a number
 */
static basic_type_t index_target(semantic_t *s, ast_node_t *node) {
    node->type = index_type(s, node);
    if (node->a->kind == AST_IIF) {
        semantic_raise(s, BASIC_ERR_SYNTAX, node->line);
    }
    if (semantic_readonly(node->a)) {
        semantic_raise(s, BASIC_ERR_CANNOT_MODIFY_CONSTANT, node->line);
    }
    return node->type;
}

/**
 * Checks something a value is put into: a variable, an array element, or
 * a record's field.
 *
 * @param s     the analysis
 * @param node  the target, a NAME or MEMBER
 * @return      its type; anything else raises an error: CANNOT MODIFY A
 *              CONSTANT for a CONST, or for what is declared AS CONST
 *              type (semantic_readonly), ARRAY ACCESS, INDEX EXPECTED for
 *              a whole array, EXPECTED IDENTIFIER for a member procedure,
 *              SYNTAX for the rest (such as a FUNCTION). A field of a
 *              record that is no variable's (r.f().x) may be one: it is
 *              changed, and then destroyed, as in FreeBASIC.
 */
static basic_type_t check_target(semantic_t *s, ast_node_t *node) {
    if (node->kind == AST_INDEX && !pointer_index(s, node)) {
        return index_target(s, node);
    }
    if (node->kind == AST_DEREF) {
        check_expression(s, node);
        if (semantic_readonly(node)) {
            semantic_raise(s, BASIC_ERR_CANNOT_MODIFY_CONSTANT, node->line);
        }
        return node->type;
    }
    if (node->kind == AST_MEMBER) {
        if (symbols_is_method(node->symbol)) {
            semantic_raise(s, BASIC_ERR_EXPECTED_IDENTIFIER, node->line);
        }
        if (semantic_readonly(node)) {
            semantic_raise(s, BASIC_ERR_CANNOT_MODIFY_CONSTANT, node->line);
        }
        expect_no_setter(s, node->b);
        node->type = member_type(s, node);
        return node->type;
    }

    const symbol_t *sym      = node->kind == AST_NAME ? node->symbol : NULL;
    bool            variable = sym && (sym->kind == SYM_VARIABLE || sym->kind == SYM_ARRAY);
    if ((sym && sym->kind == SYM_CONST) || (variable && semantic_readonly(node))) {
        semantic_raise(s, BASIC_ERR_CANNOT_MODIFY_CONSTANT, node->line);
    }
    if (sym && sym->kind == SYM_ARRAY) {
        expect_indexed(s, node);
    }
    if (!sym || (sym->kind != SYM_VARIABLE && sym->kind != SYM_ARRAY)) {
        semantic_raise(s, BASIC_ERR_SYNTAX, node->line);
    }
    expect_numbers(s, node->a);
    if (sym->kind == SYM_ARRAY) {
        expect_in_bounds(s, sym, node->a);
    }
    node->type = sym->type;
    return sym->type;
}

/**
 * Checks an assignment to a member procedure: one to a PROPERTY becomes
 * its setter's call, the indexes and then the value its arguments. Only
 * "=" sets one (FreeBASIC reads "+=" as the getter followed by junk:
 * EXPECTED EXPRESSION); any other member procedure is EXPECTED
 * END-OF-LINE, as fbc says, or after its TYPE's name FUNCTION RESULT
 * ASSIGNMENT OUTSIDE OF THE FUNCTION.
 *
 * @param s     the analysis
 * @param node  the ASSIGN, which becomes a CALL
 */
static void check_property_assign(semantic_t *s, ast_node_t *node) {
    ast_node_t *member = node->a;
    if (!(member->symbol->flags & SYM_PROPERTY)) {
        semantic_raise(s,
                       type_qualified(member) ? BASIC_ERR_RESULT_OUTSIDE_FUNCTION
                                              : BASIC_ERR_EXPECTED_END_OF_LINE,
                       node->line);
    }
    check_expression(s, member->b);
    if (node->op != TOK_EQUAL) {
        property_get(s, member, member->flags & AST_PARENS);
        semantic_raise(s, BASIC_ERR_EXPECTED_EXPRESSION, node->line);
    }
    property_set(s, member);

    /* The setter's call. */
    ast_list_t args;
    ast_list_init(&args);
    args.first = member->a;
    while (*args.tail) {
        args.tail = &(*args.tail)->next;
    }
    ast_list_add(&args, node->b);
    node->kind   = AST_CALL;
    node->text   = member->text;
    node->length = member->length;
    node->a      = args.first;
    node->b      = member;
    member->a    = NULL;
    check_method(s, member, node->a);
}

/**
 * Checks an assignment to a record through an OPERATOR of its TYPE: LET
 * for "=", the self version for a compound one (+=), if one fits the
 * value. A compound one with none is done as the operator and "=": a += b
 * as a = a + b.
 *
 * @param s     the analysis
 * @param node  the ASSIGN, its target a record
 * @return      true if it was checked so; false for a plain "="
 */
static bool assign_operator(semantic_t *s, ast_node_t *node) {
    ANALYZER_ASSUME(node->a->symbol); /* check_target gave the record target its symbol */
    const symbol_t *type = node->a->symbol->record;
    ast_node_t     *args = node->b;
    if (node->b->kind != AST_RECORD) {
        check_expression(s, node->b);
    }
    symbol_t *op = operator_member(s, type, node->op, args, node->line);
    if (op) {
        operator_assign(s, node, op);
        check_method(s, node->b, node->a);
        return true;
    }
    if (node->op == TOK_EQUAL) {
        return false;
    }

    /* a = a + b, the target read again as the operator's operand. */
    ast_node_t *binary = ast_new(s->arena, AST_BINARY, node->line);
    binary->op         = node->op;
    binary->a          = ast_new(s->arena, AST_NAME, node->line);
    *binary->a         = *node->a;
    binary->b          = node->b;
    node->b            = binary;
    node->op           = TOK_EQUAL;
    check_assign(s, node);
    return true;
}

/**
 * Converts a record put into a number or string by a CAST of its TYPE:
 * for "=" to the target's type (else INVALID ASSIGNMENT); for a compound
 * assignment as the operator's operand (TYPE MISMATCH).
 *
 * @param s       the analysis
 * @param node    the ASSIGN
 * @param target  the target's type, checked
 */
static void convert_value(semantic_t *s, ast_node_t *node, basic_type_t target) {
    token_type_t want = target == TYPE_STRING ? TOK_STRING : numeric_keyword(node->a);
    if (check_expression(s, node->b) != TYPE_RECORD) {
        return;
    }
    if (node->op == TOK_EQUAL) {
        convert(s, node->b, want, BASIC_ERR_INVALID_ASSIGNMENT);
    } else if (node->op == TOK_AMPERSAND) {
        convert(s, node->b, TOK_STRING, BASIC_ERR_TYPE_MISMATCH);
    } else if (!cast_to(s, node->b, want, NULL)) {
        convert(s, node->b, TOK_NONE, BASIC_ERR_TYPE_MISMATCH);
    }
}

/**
 * Checks an assignment: = takes the target's type (for a record, its
 * TYPE), += numbers or strings, &= gives a string anything, the others
 * take numbers. A conversion assigned to, or a target in parentheses, is
 * the variable it stands for (converted_assign).
 *
 * @param s     the analysis
 * @param node  the ASSIGN
 */
static void check_assign(semantic_t *s, ast_node_t *node) {
    bool read_as_value =
        node->a->kind == AST_CONVERT || node->a->kind == AST_IIF || (node->flags & AST_GROUPED);
    if (read_as_value && !converted_assign(s, node)) {
        return;
    }
    if (node->a->kind == AST_MEMBER && symbols_is_method(node->a->symbol)) {
        check_property_assign(s, node);
        return;
    }
    if (node->a->kind == AST_INDIRECT) {
        indirect_type(s, node->a, true); /* fbc reads the call, then stops at the "=" */
        semantic_raise(s, BASIC_ERR_EXPECTED_END_OF_LINE, node->line);
    }
    basic_type_t target = check_target(s, node->a);
    if (!node->b) {
        semantic_raise(s, BASIC_ERR_EXPECTED_EQUAL, node->line); /* s[0] alone */
    }
    give_context(s, node->b, target, node->a->symbol ? node->a->symbol->record : NULL);
    if (target == TYPE_RECORD) {
        if (assign_operator(s, node)) {
            return;
        }
        const symbol_t *record = node->a->symbol->record;
        if (node->b->kind != AST_RECORD
            && (check_expression(s, node->b) != TYPE_RECORD
                || !related(node->b->symbol->record, record))) {
            semantic_raise(s, BASIC_ERR_INVALID_ASSIGNMENT, node->line); /* r = 5 */
        }
        expect_like(s, node->b, TYPE_RECORD, record);
        return;
    }

    if (target == TYPE_DOUBLE && node->op == TOK_EQUAL
        && check_expression(s, node->b) == TYPE_DOUBLE) {
        const symbol_t *sym = node->a->symbol;
        pointer_choose(s, node->b,
                       node->a->kind == AST_DEREF || !sym ? node->a->target : sym->target);
    }
    convert_value(s, node, target);
    basic_type_t value = value_type(s, node->b);

    /* A character a ZSTRING PTR reaches, and a number: its code (z[0] = 65). */
    if (target == TYPE_STRING && value == TYPE_DOUBLE && node->op != TOK_AMPERSAND
        && pointer_byte(s, node->a)) {
        target = TYPE_DOUBLE;
    }
    if (target == TYPE_DOUBLE && value == TYPE_STRING && pointer_byte(s, node->b)) {
        value = TYPE_DOUBLE;
    }

    bool ok;
    switch (node->op) {
    case TOK_EQUAL:
    case TOK_PLUS:
        ok = target == value;
        break;
    case TOK_AMPERSAND:
        ok = target == TYPE_STRING;
        break;
    default:
        ok = target == TYPE_DOUBLE && value == TYPE_DOUBLE;
        break;
    }
    if (!ok) {
        semantic_raise(
            s, node->op == TOK_EQUAL ? BASIC_ERR_INVALID_ASSIGNMENT : BASIC_ERR_TYPE_MISMATCH,
            node->b->line); /* fbc's, n = "a" and n += "a", where the value is */
    }
    if (node->op != TOK_EQUAL && target == TYPE_DOUBLE) {
        expect_boolean_operator(s, node); /* b += 1 */
        pointer_compound(s, node);        /* p += 1 */
    }
    expect_divisor(s, node->op, node->b);
}

/**
 * Checks that the records DIM or REDIM makes can be made: not of a TYPE
 * with ABSTRACT member procedures nothing overrides; without a starting
 * value (a variable's, or every element's), a TYPE with constructors
 * must have one without arguments, which may be used here (THE DEFAULT
 * CONSTRUCTOR HAS NO PUBLIC ACCESS for a PRIVATE one).
 *
 * @param s     the analysis
 * @param node  the DIM, REDIM or other declaration
 * @param decl  one of its DECLs
 */
static void expect_constructible(semantic_t *s, const ast_node_t *node, const ast_node_t *decl) {
    const symbol_t *record = decl->symbol ? decl->symbol->record : NULL;
    if (node->kind == AST_DIM || node->kind == AST_REDIM) {
        semantic_expect_concrete(s, record, decl->line);
    }
    bool makes = node->kind == AST_REDIM || (node->kind == AST_DIM && (!decl->b || decl->a));
    if (makes) {
        expect_default_made(s, record, decl->line);
    }
    if (record) {
        expect_defined(s, record->destructor, decl->line);
    }
}

/**
 * Checks that records of a TYPE can be made without a starting value: a
 * TYPE with constructors must have one without arguments, which may be
 * used here (THE DEFAULT CONSTRUCTOR HAS NO PUBLIC ACCESS for a PRIVATE
 * one).
 *
 * @param s       the analysis
 * @param record  the TYPE; NULL for a value of another type
 * @param line    the line, for errors
 */
static void expect_default_made(semantic_t *s, const symbol_t *record, uint32_t line) {
    if (!record) {
        return;
    }
    const symbol_t *ctor = symbols_default_constructor(record);
    if (record->constructors && !ctor) {
        semantic_raise(s, BASIC_ERR_NO_DEFAULT_CONSTRUCTOR, line);
    }
    semantic_access(s, ctor, BASIC_ERR_NO_ACCESS_TO_DEFAULT_CONSTRUCTOR, line);
    expect_defined(s, ctor, line);
}

/**
 * Checks a call through a procedure pointer, f(1), r.op(2) or arr(0)(3):
 * what the INDIRECT follows must be one (else fbc stops at its "(", as
 * semantic_cut has it), the arguments are checked as for a call of a
 * procedure of the pointer's type (symbols_arguments_fit, check_arguments),
 * the values its parameters pass for those left out too. A SUB's gives
 * no value: SYNTAX in an expression, as fbc says.
 *
 * @param s          the analysis
 * @param node       the INDIRECT, resolved
 * @param statement  true for one that is a statement, whose value is not
 *                   used
 * @return           its type: the FUNCTION's result's
 */
static basic_type_t indirect_type(semantic_t *s, ast_node_t *node, bool statement) {
    check_expression(s, node->b);
    const symbol_t *type = node->b->target;
    if (!type || (type->kind != SYM_SUB && type->kind != SYM_FUNCTION)) {
        const symbol_t *callee = node->b->symbol;
        bool            call = callee && (callee->kind == SYM_FUNCTION || callee->kind == SYM_SUB);
        if (statement && call) {
            semantic_raise(s, BASIC_ERR_EXPECTED_END_OF_LINE, node->line); /* g(1)(2) */
        }
        semantic_cut(s, node, 0);
    }
    if (type->kind == SYM_SUB && !statement) {
        semantic_raise(s, BASIC_ERR_SYNTAX, node->line);
    }
    if (!symbols_arguments_fit(type, node->a)) {
        semantic_raise(s, BASIC_ERR_ARGUMENT_COUNT_MISMATCH, node->line);
    }

    /* The values of its parameters, once; then the arguments. */
    ast_node_t *signature = (ast_node_t *)type->node;
    if (signature->kind == AST_SIGNATURE && !(signature->flags & AST_CHECKED)) {
        signature->flags |= AST_CHECKED;
        check_parameter_defaults(s, signature, NULL);
    }
    check_arguments(s, type, node->a);
    node->symbol = (symbol_t *)type;
    node->target = type->target;
    return type->type;
}

/**
 * Checks NEW, as fbc does: what it makes is of a type that can be made
 * (no fixed-length string: THE NEW OPERATOR CANNOT BE USED WITH
 * FIXED-LENGTH STRINGS), from its starting value as a variable of the
 * type starts from it, or as a variable without one; where and how many
 * are numbers. It gives a pointer to the type.
 *
 * @param s     the analysis
 * @param node  the NEW, its type resolved (resolve_symbols)
 * @return      its type, a number
 */
static basic_type_t new_type(semantic_t *s, ast_node_t *node) {
    const symbol_t *type = pointer_target(s, node);
    if (type->type == TYPE_STRING && (type->width || node->c->c)) {
        semantic_raise(s, BASIC_ERR_NEW_FIXED_STRING, node->line);
    }
    if (pointer_incomplete(type)) {
        semantic_raise(s, BASIC_ERR_INCOMPLETE_TYPE, node->line);
    }
    pointer_size(s, type);
    semantic_expect_concrete(s, type->record, node->line);
    if (type->record) {
        expect_defined(s, type->record->destructor, node->line);
    }

    /* Where, how many, and what from. */
    if ((node->d && check_expression(s, node->d) != TYPE_DOUBLE)
        || (node->b && check_expression(s, node->b) != TYPE_DOUBLE)) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line);
    }
    if (node->a) {
        expect_start(s, node->a, type);
    } else if (!(node->flags & AST_UNMADE)) {
        expect_default_made(s, type->record, node->line);
    }
    node->target = type;
    return TYPE_DOUBLE;
}

/**
 * Checks DELETE: what it is given must be a pointer (EXPECTED POINTER);
 * a record's destructor must be defined.
 *
 * @param s     the analysis
 * @param node  the DELETE
 */
static void check_delete(semantic_t *s, ast_node_t *node) {
    const symbol_t *target = pointer_expected(s, node->a, node->line);
    if (pointer_incomplete(target)) {
        semantic_raise(s, BASIC_ERR_INCOMPLETE_TYPE, node->line);
    }
    if (target->declared != TOK_ANY) {
        pointer_size(s, target);
    }
    if (target->record) {
        expect_defined(s, target->record->destructor, node->line);
    }
}

/**
 * Raises fbc's errors for what INPUT, LINE INPUT # or READ cannot fill, as
 * fbc reads it there (cVarOrDeref): INVALID DATA TYPES for a number, a
 * numeric CONST or an operation (ABS too); EXPECTED IDENTIFIER for a
 * member procedure (a PROPERTY too).
 *
 * @param s  the analysis
 * @param t  what is filled
 */
static void expect_variable(semantic_t *s, const ast_node_t *t) {
    const symbol_t *sym     = t->kind == AST_NAME ? t->symbol : NULL;
    bool            operand = t->kind == AST_NAME || t->kind == AST_MEMBER || t->kind == AST_STRING
                              || t->kind == AST_INDEX || t->kind == AST_DEREF
                              || (t->kind == AST_BUILTIN && !token_operator_function(t->op));
    if (!operand || (sym && sym->kind == SYM_CONST && sym->type != TYPE_STRING)) {
        semantic_raise_early(s, BASIC_ERR_INVALID_DATA_TYPES, t->line);
    }
    if (t->kind == AST_MEMBER && symbols_is_method(t->symbol)) {
        semantic_raise_early(s, BASIC_ERR_EXPECTED_IDENTIFIER, t->line);
    }
}

/**
 * The type of one thing INPUT, LINE INPUT or READ fills, with fbc's errors
 * for what it cannot (expect_variable; LINE INPUT without a prompt reads
 * any expression there, as fbc's cExpression does): EXPECTED IDENTIFIER for
 * a string or a string CONST (READ: CANNOT MODIFY A CONSTANT, where fbc's
 * program crashes writing into it). Other values, such as a FUNCTION's,
 * fbc fills too: they are worked out, and the value let go. A conversion
 * may stand for a variable (expect_converted_variable). What is declared
 * AS CONST type INPUT CANNOT MODIFY, and READ is INVALID ASSIGNMENT for:
 * fbc passes it to its fb_DataRead functions, which take it BYREF.
 *
 * @param s     the analysis
 * @param node  the statement
 * @param t     what it fills
 * @return      its type
 */
static basic_type_t filled_type(semantic_t *s, const ast_node_t *node, ast_node_t *t) {
    expect_converted_variable(s, t);
    const symbol_t *sym = t->kind == AST_NAME ? t->symbol : NULL;
    if (node->kind == AST_READ || !(node->flags & AST_LINE_INPUT) || node->c || node->op) {
        expect_variable(s, t);
    }
    if (t->kind == AST_STRING || (sym && sym->kind == SYM_CONST && sym->type == TYPE_STRING)) {
        semantic_raise_early(s,
                             node->kind == AST_READ ? BASIC_ERR_CANNOT_MODIFY_CONSTANT
                                                    : BASIC_ERR_EXPECTED_IDENTIFIER,
                             t->line);
    }

    /* A variable, element, field or what a pointer points to is filled;
     * anything else let go. */
    bool place = (sym && (sym->kind == SYM_VARIABLE || sym->kind == SYM_ARRAY))
                 || (t->kind == AST_MEMBER && !symbols_is_method(t->symbol)) || t->kind == AST_INDEX
                 || t->kind == AST_DEREF;
    if (t->kind == AST_DEREF) {
        check_expression(s, t); /* what it points to, for semantic_readonly */
    }
    if (place && node->kind == AST_READ && semantic_readonly(t)) {
        semantic_raise(s, BASIC_ERR_INVALID_ASSIGNMENT, t->line);
    }
    basic_type_t type = place ? check_target(s, t) : check_expression(s, t);
    if (symbols_is_bits(t)) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, t->line); /* fbc fills it by its address */
    }
    return type;
}

/**
 * Checks what INPUT, LINE INPUT or READ fills (filled_type), then what the
 * statement asks of it, as fbc: INPUT fills no record and LINE INPUT only
 * a string (else INVALID DATA TYPES); READ reads nothing into a record,
 * which ends its list (EXPECTED END-OF-LINE after it). LINE INPUT's prompt
 * is a string, or a record a STRING CAST converts (else TYPE MISMATCH).
 *
 * @param s     the analysis
 * @param node  the INPUT or READ
 */
static void check_filled(semantic_t *s, const ast_node_t *node) {
    bool whole_line = node->kind == AST_INPUT && (node->flags & AST_LINE_INPUT);
    for (ast_node_t *t = node->kind == AST_INPUT ? node->b : node->a; t; t = t->next) {
        basic_type_t type = (t->flags & AST_HALTED) ? TYPE_STRING : filled_type(s, node, t);
        if (node->kind == AST_READ && type == TYPE_RECORD && t->next) {
            semantic_raise_early(s, BASIC_ERR_EXPECTED_END_OF_LINE, t->line);
        }
        if (node->kind == AST_INPUT
            && (type == TYPE_RECORD || (whole_line && type != TYPE_STRING))) {
            semantic_raise_early(s, BASIC_ERR_INVALID_DATA_TYPES, t->line);
        }
    }

    if (whole_line && node->a) {
        convert(s, node->a, TOK_STRING, BASIC_ERR_TYPE_MISMATCH);
        if (value_type(s, node->a) != TYPE_STRING) {
            semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->a->line);
        }
    }
}

/**
 * Checks a whole number a statement takes, such as SPC's or WIDTH's: a
 * number, or a record a CAST converts to one (else TYPE MISMATCH).
 *
 * @param s     the analysis
 * @param node  the value
 */
static void expect_whole(semantic_t *s, ast_node_t *node) {
    convert(s, node, TOK_INTEGER, BASIC_ERR_TYPE_MISMATCH);
    expect(s, node, TYPE_DOUBLE);
}

/**
 * Checks a value PRINT USING formats, as fbc's rtlPrintUsing takes it: a
 * number or string; a record is converted by a CAST to a STRING, or else
 * by one to a number (TYPE MISMATCH with neither).
 *
 * @param s     the analysis
 * @param item  the value
 */
static void check_using_value(semantic_t *s, ast_node_t *item) {
    if (check_expression(s, item) == TYPE_RECORD && !cast_to(s, item, TOK_STRING, NULL)
        && !cast_to(s, item, TOK_DOUBLE, NULL)) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, item->line);
    }
    value_type(s, item);
}

/**
 * Checks PRINT's items: SPC's and TAB's whole numbers, USING's format (a
 * string), and the values: before USING any number or string, or a
 * record a STRING CAST converts (else INVALID DATA TYPES); after it as
 * check_using_value says.
 *
 * @param s     the analysis
 * @param node  the PRINT
 */
static void check_print(semantic_t *s, ast_node_t *node) {
    bool using = false;
    for (ast_node_t *item = node->a; item; item = item->next) {
        if (item->kind != AST_SEPARATOR) {
            if (using) {
                check_using_value(s, item);
                continue;
            }
            convert(s, item, TOK_STRING, BASIC_ERR_INVALID_DATA_TYPES);
            value_type(s, item);
            fixed_read_whole(item);
        } else if (item->op == TOK_SPC || item->op == TOK_TAB) {
            expect_whole(s, item->a);
        } else if (item->op == TOK_USING) {
            convert(s, item->a, TOK_STRING, BASIC_ERR_TYPE_MISMATCH);
            expect(s, item->a, TYPE_STRING);
            using = true;
        }
    }
}

/**
 * Checks WIDTH: its operands are whole numbers, but for a device's name,
 * a string first operand of WIDTH without "#" or LPRINT.
 *
 * @param s     the analysis
 * @param node  the WIDTH
 * @return      its type, a number (LONG)
 */
static basic_type_t width_type(semantic_t *s, ast_node_t *node) {
    if (node->a && (node->op != TOK_NONE || check_expression(s, node->a) != TYPE_STRING)) {
        expect_whole(s, node->a);
    }
    if (node->b) {
        expect_whole(s, node->b);
    }
    return TYPE_DOUBLE;
}

/**
 * Checks PRINT, INPUT and READ: PRINT's items as check_print says; INPUT
 * and READ fill what check_filled allows.
 *
 * @param s     the analysis
 * @param node  the statement
 */
static void check_io(semantic_t *s, ast_node_t *node) {
    if (node->c) {
        expect(s, node->c, TYPE_DOUBLE); /* the file number */
    }
    if (node->kind == AST_PRINT) {
        check_print(s, node);
        return;
    }
    check_filled(s, node);
}

/**
 * A NAME that refers to a symbol, made for a statement check_types builds.
 *
 * @param s     the analysis
 * @param sym   the variable
 * @param line  the line
 * @return      the NAME
 */
static ast_node_t *name_of(semantic_t *s, symbol_t *sym, uint32_t line) {
    ast_node_t *name = ast_new(s->arena, AST_NAME, line);
    name->text       = sym->name;
    name->length     = sym->length;
    name->symbol     = sym;
    return name;
}

/**
 * Adds to a record FOR loop's starting statements those that give one of
 * its records (the variable, the end or the step) its value, as FreeBASIC
 * does: one the loop declares of a TYPE with constructors is made by one
 * that takes the value; any other is put in, by a LET or as a copy. A
 * value that cannot be is INVALID DATA TYPES.
 *
 * @param s      the analysis
 * @param setup  the loop's starting statements
 * @param decl   the record's DECL; NULL for a variable declared before
 * @param sym    the record's symbol
 * @param value  its value, resolved
 */
static void for_start(semantic_t *s, ast_list_t *setup, ast_node_t *decl, symbol_t *sym,
                      ast_node_t *value) {
    const symbol_t *type      = sym->record;
    uint32_t        line      = value->line;
    bool            construct = decl && type->constructors;
    if (construct) {
        construct_from(s, value, type, false);
    }
    bool same = check_expression(s, value) == TYPE_RECORD && value->symbol->record == type;
    if (!same && (construct || !operator_member(s, type, TOK_EQUAL, value, line))) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, line);
    }

    /* The DIM that makes it, the value its starting value if made so;
     * else the assignment of the value. */
    if (decl) {
        ast_node_t *dim = ast_new(s->arena, AST_DIM, line);
        dim->a          = decl;
        decl->b         = construct ? value : NULL;
        check_declaration(s, dim);
        ast_list_add(setup, dim);
    }
    if (!construct) {
        ast_node_t *assign = ast_new(s->arena, AST_ASSIGN, line);
        assign->op         = TOK_EQUAL;
        assign->a          = name_of(s, sym, line);
        assign->b          = value;
        check_assign(s, assign);
        ast_list_add(setup, assign);
    }
}

/**
 * A call of a record FOR loop's TYPE's FOR, STEP or NEXT operator on the
 * loop's variable, to be chosen when the arguments are known.
 *
 * @param s     the analysis
 * @param kind  AST_CALL for a statement, AST_MEMBER for NEXT's value
 * @param var   the loop's variable
 * @param args  the arguments
 * @param line  the line
 * @return      the CALL or MEMBER
 */
static ast_node_t *for_call(semantic_t *s, ast_kind_t kind, symbol_t *var, ast_node_t *args,
                            uint32_t line) {
    ast_node_t *member = ast_new(s->arena, AST_MEMBER, line);
    member->flags      = AST_PARENS;
    member->b          = name_of(s, var, line);
    if (kind == AST_MEMBER) {
        member->a = args;
        return member;
    }
    ast_node_t *call = ast_new(s->arena, AST_CALL, line);
    call->a          = args;
    call->b          = member;
    return call;
}

/**
 * Chooses the operator of a record FOR loop's TYPE that one of its calls
 * calls, as fbc does (parser-compound-for.bas, hUdtCallOpOvl): of the
 * TYPE's FOR, STEP or NEXT, the one that fits the arguments, the step's
 * when one is written. Errors: MISSING OVERLOADED OPERATOR, for the
 * operator or for its version with or without the step.
 *
 * @param s        the analysis
 * @param member   the call's MEMBER, which gets it
 * @param args     the call's arguments
 * @param op       TOK_FOR, TOK_STEP or TOK_NEXT
 * @param step     whether a step is written
 * @param missing  the error without the operator; the next two codes
 *                 are those with and without the step
 * @param line     the line, for errors
 */
static void for_operator(semantic_t *s, ast_node_t *member, ast_node_t *args, token_type_t op,
                         bool step, basic_error_code_t missing, uint32_t line) {
    const symbol_t *type  = member->b->symbol->record;
    const symbol_t *first = type->methods;
    while (first && !((first->flags & SYM_OPERATOR) && first->node->oper == op)) {
        first = first->next;
    }
    if (!first) {
        semantic_raise(s, missing, line);
    }
    symbol_t *chosen = select_overload(s, type->methods, first, args, line, OVERLOAD_OPTIONAL);
    if (!chosen) {
        semantic_raise(s, (basic_error_code_t)(missing + (step ? 1 : 2)), line);
    }
    semantic_access(s, chosen, BASIC_ERR_ILLEGAL_MEMBER_ACCESS, line);
    member->symbol = chosen;
    member->text   = chosen->name;
    member->length = chosen->length;
}

/**
 * Checks a FOR loop whose variable is a record, as FreeBASIC runs one:
 * its variable, end and step get their values (for_start; without a
 * constructor, the step is 1 even when not written), then its TYPE's FOR
 * operator is called, with the step if one is written. The STEP and NEXT
 * operators' calls are made here and chosen when the walk leaves the loop
 * (check_for_operators), as fbc reports them at NEXT.
 *
 * @param s     the analysis
 * @param node  the FOR, its c and d the DECLs resolve_symbols made
 */
static void check_record_for(semantic_t *s, ast_node_t *node) {
    symbol_t   *var  = node->a->symbol;
    ast_node_t *end  = node->c;
    ast_node_t *step = node->d;
    bool        has  = step->b != NULL;
    if (!has && !var->record->constructors) {
        step->b          = ast_new(s->arena, AST_NUMBER, node->line);
        step->b->number  = 1;
        step->b->whole   = 1;
        step->b->numeric = TOK_INTEGER;
    }

    ast_list_t setup;
    ast_list_init(&setup);
    for_start(s, &setup, node->a->kind == AST_DECL ? node->a : NULL, var, node->b);
    for_start(s, &setup, end, end->symbol, end->b);
    if (step->b) {
        for_start(s, &setup, step, step->symbol, step->b);
    }

    /* The FOR operator's call ends the starting statements. */
    ast_node_t *call =
        for_call(s, AST_CALL, var, has ? name_of(s, step->symbol, node->line) : NULL, node->line);
    for_operator(s, call->b, call->a, TOK_FOR, has, BASIC_ERR_MISSING_FOR, node->line);
    check_method(s, call->b, call->a);
    ast_list_add(&setup, call);

    /* NEXT takes the end, and the step if written. */
    ast_node_t *args = name_of(s, end->symbol, node->line);
    if (has) {
        args->next = name_of(s, step->symbol, node->line);
    }
    node->b = setup.first;
    node->c = for_call(s, AST_MEMBER, var, args, node->line);
    node->d =
        for_call(s, AST_CALL, var, has ? name_of(s, step->symbol, node->line) : NULL, node->line);
    node->flags |= AST_RECORD_FOR;
}

/**
 * Chooses the STEP and NEXT operators of a record FOR loop, once its body
 * is checked: FreeBASIC reports a missing one at NEXT.
 *
 * @param s     the analysis
 * @param node  the FOR, with RECORD_FOR
 */
static void check_for_operators(semantic_t *s, const ast_node_t *node) {
    uint32_t line = (uint32_t)node->number;
    bool     has  = node->d->a != NULL;
    for_operator(s, node->d->b, node->d->a, TOK_STEP, has, BASIC_ERR_MISSING_STEP, line);
    check_method(s, node->d->b, node->d->a);
    for_operator(s, node->c, node->c->a, TOK_NEXT, has, BASIC_ERR_MISSING_NEXT, line);
    check_expression(s, node->c);
}

/**
 * Checks a FOR loop's head: a numeric variable, and numbers for its range;
 * or a record, whose TYPE's operators run the loop (check_record_for).
 *
 * @param s     the analysis
 * @param node  the FOR
 */
static void check_for(semantic_t *s, ast_node_t *node) {
    const symbol_t *var = node->a->symbol;
    if (!var || node->a->kind == AST_MEMBER || var->kind == SYM_CONST) {
        return; /* an own field or a CONST, which the resolver reported */
    }
    if (node->a->kind == AST_NAME) {
        check_target(s, node->a);
    }
    if (var->kind == SYM_VARIABLE && var->type == TYPE_RECORD) {
        check_record_for(s, node);
        return;
    }
    if (var->kind == SYM_VARIABLE && var->type == TYPE_STRING) {
        semantic_raise(s, BASIC_ERR_EXPECTED_SCALAR_COUNTER, node->a->line); /* FOR s, as fbc */
    } else if (var->declared == TOK_BOOLEAN) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->a->line); /* FOR b, as fbc */
    } else if (var->kind != SYM_VARIABLE || var->type != TYPE_DOUBLE) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->a->line);
    }

    /* A record converts by a CAST to the variable's type; fbc reports one
     * that none converts, and a string, as a missing LET. */
    ast_node_t *range[3] = { node->b, node->c, node->d };
    for (int i = 0; i < 3; i++) {
        if (range[i]) {
            convert(s, range[i], symbol_keyword(var), BASIC_ERR_MISSING_LET);
            if (check_expression(s, range[i]) == TYPE_STRING) {
                semantic_raise(s, BASIC_ERR_MISSING_LET, range[i]->line);
            }
        }
    }
}

/**
 * Checks a CASE test of a BOOLEAN value against a BOOLEAN as fbc compares
 * them, by the operators that take two BOOLEANs: IS with "=" or "<>" only,
 * and no range (INVALID DATA TYPES); a number next to a BOOLEAN is
 * compared as an INTEGER.
 *
 * @param s     the analysis
 * @param test  the test: an expression, a RANGE or a CASE_IS, checked
 */
static void expect_boolean_test(semantic_t *s, const ast_node_t *test) {
    bool bad = false;
    if (test->kind == AST_RANGE) {
        bad = numeric_keyword(test->a) == TOK_BOOLEAN || numeric_keyword(test->b) == TOK_BOOLEAN;
    } else if (test->kind == AST_CASE_IS) {
        bad = numeric_keyword(test->a) == TOK_BOOLEAN && !numeric_boolean_operator(test->op);
    }
    if (bad) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, test->line); /* CASE IS > FALSE */
    }
}

/**
 * Checks a SELECT CASE: every test has the value's type, and one of a
 * BOOLEAN compares as fbc allows (expect_boolean_test).
 *
 * @param s     the analysis
 * @param node  the SELECT
 */
static void check_select(semantic_t *s, ast_node_t *node) {
    if (check_expression(s, node->a) == TYPE_RECORD) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, node->a->line);
    }
    basic_type_t type = value_type(s, node->a);
    for (ast_node_t *clause = node->body; clause; clause = clause->next) {
        for (ast_node_t *test = clause->a; test; test = test->next) {
            if (test->kind == AST_RANGE) {
                expect(s, test->a, type);
                expect(s, test->b, type);
            } else {
                expect(s, test->kind == AST_CASE_IS ? test->a : test, type);
            }
            if (type == TYPE_DOUBLE && numeric_keyword(node->a) == TOK_BOOLEAN) {
                expect_boolean_test(s, test);
            }
        }
    }
}

static void expect_image(semantic_t *s, ast_node_t *image);

/**
 * Checks PSET, LINE and CIRCLE: the image drawn on, if any; coordinates
 * and colour are numbers.
 *
 * @param s     the analysis
 * @param node  the statement
 */
static void check_graphics(semantic_t *s, const ast_node_t *node) {
    if (node->body) {
        expect_image(s, node->body);
    }
    const ast_node_t *points[] = { node->a, node->kind == AST_CIRCLE ? NULL : node->b };
    for (int i = 0; i < 2; i++) {
        if (points[i]) {
            expect(s, points[i]->a, TYPE_DOUBLE);
            expect(s, points[i]->b, TYPE_DOUBLE);
        }
    }
    if (node->c) {
        expect(s, node->c, TYPE_DOUBLE);
    }
    if (node->d) {
        expect(s, node->d, TYPE_DOUBLE); /* LINE's style */
    }

    /* CIRCLE's radius, angles and aspect. */
    for (ast_node_t *v = node->kind == AST_CIRCLE ? node->b : NULL; v; v = v->next) {
        if (v->kind != AST_OMITTED) {
            expect(s, v, TYPE_DOUBLE);
        }
    }
}

/**
 * Checks PAINT: the image drawn on, if any; its point and border are
 * numbers, its colour a number or a string, which is a pattern.
 *
 * @param s     the analysis
 * @param node  the PAINT
 */
static void check_paint(semantic_t *s, ast_node_t *node) {
    if (node->body) {
        expect_image(s, node->body);
    }
    if (!node->a) {
        return; /* cut short after the image, for a parse error (image_in_front) */
    }
    expect(s, node->a->a, TYPE_DOUBLE);
    expect(s, node->a->b, TYPE_DOUBLE);
    basic_type_t colour = node->c ? check_expression(s, node->c) : TYPE_DOUBLE;
    if (colour != TYPE_DOUBLE && colour != TYPE_STRING) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->c->line);
    }
    if (node->d) {
        expect(s, node->d, TYPE_DOUBLE);
    }
}

/**
 * Checks an image a graphics statement takes, as fbc does: a pointer,
 * whose value is the image's address; or an array, as its name alone or
 * one of its elements, the image then in the array's memory from there
 * on (an element that is a pointer is a pointer). Anything else is
 * EXPECTED POINTER, before a parse error after it on its line.
 *
 * @param s      the analysis
 * @param image  the image's expression
 */
static void expect_image(semantic_t *s, ast_node_t *image) {
    if (whole_array(s, image)) {
        return;
    }
    check_expression(s, image);
    if (image->flags & AST_HALTED) {
        return; /* past a parse error: that error stands */
    }
    bool element = symbols_is_place(image) && image->symbol && image->symbol->kind == SYM_ARRAY;
    if (!image->target && !element) {
        /* fbc says so as it reads the image, before what follows it. */
        semantic_raise_early(s, BASIC_ERR_EXPECTED_POINTER, image->line);
    }
}

/**
 * Checks points: their coordinates are numbers.
 *
 * @param s      the analysis
 * @param point  the first POINT, the others following it
 */
static void check_points(semantic_t *s, const ast_node_t *point) {
    for (; point; point = point->next) {
        expect(s, point->a, TYPE_DOUBLE);
        expect(s, point->b, TYPE_DOUBLE);
    }
}

/**
 * Checks VIEW or WINDOW: the corners and a VIEW's colours are numbers.
 *
 * @param s     the analysis
 * @param node  the VIEW or WINDOW
 */
static void check_view(semantic_t *s, const ast_node_t *node) {
    check_points(s, node->a);
    if (node->c) {
        expect(s, node->c, TYPE_DOUBLE);
    }
    if (node->d) {
        expect(s, node->d, TYPE_DOUBLE);
    }
}

/**
 * Checks VIEW PRINT's rows: whole numbers. As a function it gives a LONG.
 *
 * @param s     the analysis
 * @param node  the VIEW_PRINT
 * @return      its type as a value
 */
static basic_type_t view_print_type(semantic_t *s, ast_node_t *node) {
    if (node->a) {
        expect_whole(s, node->a);
        expect_whole(s, node->b);
    }
    return TYPE_DOUBLE;
}

/**
 * Whether a parameter is a BYVAL one of a type, as PUT's CUSTOM FUNCTION
 * must have them.
 *
 * @param param  the parameter, or NULL
 * @param type   the type keyword (TOK_PTR for any pointer)
 * @return       true if it is
 */
static bool byval_of(const ast_node_t *param, token_type_t type) {
    return param && param->op == type && !semantic_byref(param);
}

/**
 * Checks CUSTOM's FUNCTION, as fbc does: a pointer to a FUNCTION of
 * three BYVAL parameters, two ULONGs and a pointer, that gives a ULONG.
 * Anything else is TYPE MISMATCH.
 *
 * @param s     the analysis
 * @param func  the FUNCTION's expression
 */
static void expect_blender(semantic_t *s, ast_node_t *func) {
    check_expression(s, func);
    const symbol_t   *f      = func->target;
    const ast_node_t *params = f && f->kind == SYM_FUNCTION ? f->node->a : NULL;
    bool fits = params && f->declared == TOK_ULONG && byval_of(params, TOK_ULONG)
                && byval_of(params->next, TOK_ULONG) && byval_of(params->next->next, TOK_PTR)
                && !params->next->next->next;
    if (!fits) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, func->line);
    }
}

/**
 * Checks a PUT_MODE: ALPHA's or ADD's value is a number, CUSTOM's
 * FUNCTION one that blends (expect_blender), its parameter a number or
 * pointer. DRAW STRING's colour is a number, its font an image.
 *
 * @param s     the analysis
 * @param mode  the PUT_MODE
 */
static void check_put_mode(semantic_t *s, ast_node_t *mode) {
    if (mode->a && mode->a->kind != AST_POINT) {
        expect(s, mode->a, TYPE_DOUBLE);
    }
    check_points(s, mode->a && mode->a->kind == AST_POINT ? mode->a : NULL);
    if (mode->d) {
        expect_image(s, mode->d);
    }
    if (mode->whole == PUT_CUSTOM) {
        expect_blender(s, mode->b);
    } else if (mode->b) {
        expect(s, mode->b, TYPE_DOUBLE);
    }
    if (mode->c) {
        expect(s, mode->c, TYPE_DOUBLE);
    }
}

/**
 * Checks GET, PUT or DRAW STRING, the graphics statements with images:
 * the image drawn on, the points, the image put or filled (DRAW STRING's
 * text, a string), and how it draws.
 *
 * @param s     the analysis
 * @param node  the IMAGE_GET, IMAGE_PUT or DRAW_STRING
 */
static void check_image_statement(semantic_t *s, ast_node_t *node) {
    if (node->a) {
        expect_image(s, node->a);
    }
    if (!node->b) {
        return; /* cut short after the image, for a parse error (image_in_front) */
    }
    check_points(s, node->b);
    if (node->kind == AST_DRAW_STRING) {
        expect(s, node->c, TYPE_STRING);
    } else {
        expect_image(s, node->c);
    }
    if (node->d) {
        check_put_mode(s, node->d);
    }
}

/**
 * Checks a command statement. One named as an overloaded run-time
 * procedure is the program's SUB or FUNCTION of that name if the
 * arguments fit it; a run-time FUNCTION's call there (left("A", 1)) gives
 * a value that is not used.
 *
 * @param s     the analysis
 * @param node  the COMMAND
 */
static void check_command(semantic_t *s, ast_node_t *node) {
    const symbol_t *user = user_overload(s, node->symbol, node->a);
    if (user) {
        node->kind   = AST_CALL;
        node->symbol = (symbol_t *)user;
        node->text   = user->name;
        node->length = user->length;
        node->b      = NULL;
        expect_defined(s, user, node->line);
        check_arguments(s, user, node->a);
        return;
    }
    const builtin_t *sig = (node->flags & AST_DISCARD) ? NULL : builtin_command(node->op);
    if (!sig) {
        sig        = builtin_function(node->op);
        node->type = sig->result; /* call_builtin's */
    }
    check_builtin(s, sig, node->a, node->line);
}

/**
 * Whether a member procedure, with all its overloads, takes no arguments.
 *
 * @param member  the first of its name among its TYPE's members
 * @return        true if none of them has parameters
 */
static bool takes_none(const symbol_t *member) {
    for (const symbol_t *m = member; m; m = m->next) {
        if (symbols_named(m, member->name, member->length) && m->parameters > 0) {
            return false;
        }
    }
    return true;
}

/**
 * Checks the statements that call something, or return a value from it.
 *
 * @param c     the pass
 * @param node  a CALL, COMMAND, RETURN or RESULT
 */
static void check_call(checker_t *c, ast_node_t *node) {
    switch (node->kind) {
    case AST_CALL:
        if (node->b && node->b->b && !type_qualified(node->b)) {
            check_expression(c->s, node->b->b); /* the record, unless a STATIC field's */
        }
        if (node->b) {
            if (node->b->symbol->flags & SYM_PROPERTY) {
                property_call(c->s, node);
            }
            if (!symbols_is_method(node->b->symbol)) {
                semantic_raise_early(c->s, BASIC_ERR_EXPECTED_EQUAL, node->line); /* r.n 1 */
            }
            if (!(node->flags & AST_PARENS) && node->a && takes_none(node->b->symbol)) {
                semantic_raise(c->s, BASIC_ERR_INVALID_DATA_TYPES, node->line); /* r.m 1 */
            }
            check_method(c->s, node->b, node->a);
        } else {
            choose_procedure(c->s, node);
            expect_defined(c->s, node->symbol, node->line);
            check_arguments(c->s, node->symbol, node->a);
        }
        break;
    case AST_COMMAND:
        check_command(c->s, node);
        break;
    default: /* RETURN and RESULT: the FUNCTION's type */
        give_context(c->s, node->a, c->procedure->type, c->procedure->record);
        if (node->a && c->procedure->type == TYPE_DOUBLE
            && check_expression(c->s, node->a) == TYPE_DOUBLE) {
            pointer_choose(c->s, node->a, c->procedure->target);
        }
        if (node->a && node->kind == AST_RETURN) {
            construct_from(c->s, node->a, c->procedure->record, false);
        }
        if (node->a && c->procedure->type == TYPE_RECORD && node->a->kind != AST_RECORD
            && node->a->kind != AST_CONSTRUCT && check_expression(c->s, node->a) != TYPE_RECORD) {
            semantic_raise(c->s, BASIC_ERR_INVALID_ASSIGNMENT, node->line); /* RETURN 1 */
        }
        if (node->a && c->procedure->type != TYPE_RECORD && node->a->kind != AST_RECORD) {
            convert(c->s, node->a, symbol_keyword(c->procedure), BASIC_ERR_INVALID_ASSIGNMENT);
            if (check_expression(c->s, node->a) != c->procedure->type) {
                semantic_raise(c->s, BASIC_ERR_INVALID_ASSIGNMENT, node->line); /* RETURN "a" */
            }
        }
        if (node->a) {
            expect_like(c->s, node->a, c->procedure->type, c->procedure->record);
        }
        break;
    }
}

/**
 * Checks a constructor's BASE(arguments): a constructor of the base that
 * the arguments fit, which may be used here (CONSTRUCTOR HAS NO PUBLIC
 * ACCESS for a PRIVATE one); for a base without constructors, the values
 * of its fields in order, as a record made on the spot takes them (none
 * for one with a constructor of FreeBASIC's making: NO MATCHING
 * OVERLOADED FUNCTION).
 *
 * @param c     the pass
 * @param node  the BASE_INIT
 */
static void check_base_init(const checker_t *c, ast_node_t *node) {
    semantic_t     *s    = c->s;
    const symbol_t *base = c->procedure->owner->base;
    if (base->constructors) {
        symbol_t *ctor = select_overload(s, base->constructors, base->constructors, node->a,
                                         node->line, OVERLOAD_REQUIRED);
        semantic_access(s, ctor, BASIC_ERR_NO_ACCESS_TO_CONSTRUCTOR, node->line);
        expect_defined(s, ctor, node->line);
        check_arguments(s, ctor, node->a);
        node->symbol = ctor;
        return;
    }
    if (node->a && semantic_constructed(base)) {
        semantic_raise(s, BASIC_ERR_NO_MATCHING_OVERLOAD, node->line);
    }
    if (ast_list_count(node->a) > base->frame) {
        semantic_raise(s, BASIC_ERR_TOO_MANY_EXPRESSIONS, node->line);
    }
    uint32_t slot = 0;
    for (ast_node_t *arg = node->a; arg; arg = arg->next, slot++) {
        const symbol_t *field = field_at(base, slot);
        semantic_access(s, field, BASIC_ERR_ILLEGAL_MEMBER_ACCESS, node->line);
        check_initializer(s, arg, field, field->node->a);
    }
}

/**
 * Checks the arguments of a record's constructor called by name: the
 * constructor they fit (as for TYPE<T>(arguments): constructor_type), or
 * one record of the TYPE, copied, for a TYPE with a copy constructor of
 * FreeBASIC's making; with FreeBASIC's constructors alone any other is NO
 * MATCHING OVERLOADED FUNCTION, as fbc says.
 *
 * @param s     the analysis
 * @param node  the REMAKE
 */
static void check_remake_arguments(semantic_t *s, ast_node_t *node) {
    const symbol_t *type = node->target;
    if (!type->constructors && !node->a) {
        return;
    }
    ast_node_t *record = ast_new(s->arena, AST_RECORD, node->line);
    record->symbol     = (symbol_t *)type;
    record->a          = node->a;
    record->flags      = AST_PARENS;
    if (type->constructors) {
        constructor_type(s, record);
        node->symbol = record->kind == AST_CONSTRUCT ? record->symbol : NULL;
        node->a      = record->a;
        node->flags |= record->flags & AST_COPY;
        return;
    }
    if (!semantic_copy_made(type) || !is_copy(s, record)) {
        semantic_raise(s, BASIC_ERR_NO_MATCHING_OVERLOAD, node->line);
    }
    node->flags |= AST_COPY;
}

/**
 * Checks a record's constructor or destructor called by name (REMAKE):
 * the record, then the constructor's arguments; a destructor takes none
 * (EXPECTED ')', as fbc says) and may be PRIVATE only where its TYPE's
 * members may be used (ILLEGAL MEMBER ACCESS).
 *
 * @param s     the analysis
 * @param node  the REMAKE
 */
static void check_remake(semantic_t *s, ast_node_t *node) {
    if (node->b) {
        check_expression(s, node->b);
    }
    if (node->op == TOK_CONSTRUCTOR) {
        check_remake_arguments(s, node);
        return;
    }
    if (node->a) {
        semantic_raise(s, BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, node->line);
    }
    semantic_access(s, node->target->destructor, BASIC_ERR_ILLEGAL_MEMBER_ACCESS, node->line);
    expect_defined(s, node->target->destructor, node->line);
}

/**
 * Whether an ADDRESS is of a place fbc knows before the program runs: a
 * SUB or FUNCTION, a SHARED or STATIC variable, or an element of such an
 * array (not one sized as it runs) at constant indexes. Not a field's, and
 * not a string's text.
 *
 * @param address  the ADDRESS
 * @return         true if it is
 */
static bool fixed_address(const ast_node_t *address) {
    const ast_node_t *target = address->a;
    if (address->op == TOK_STRPTR || target->kind != AST_NAME || !target->symbol) {
        return false;
    }
    const symbol_t *sym = target->symbol;
    if (sym->kind == SYM_SUB || sym->kind == SYM_FUNCTION) {
        return true;
    }

    double index;
    if (!(sym->flags & (SYM_SHARED | SYM_STATIC | SYM_MAIN_STATIC))
        || (sym->flags & (SYM_DYNAMIC | SYM_VAR_LENGTH))) {
        return false;
    }
    for (const ast_node_t *n = target->a; n; n = n->next) {
        if (!semantic_fold(n, &index)) {
            return false;
        }
    }
    return true;
}

/**
 * Whether a starting value is an address known before the program runs
 * (fbc's OFFSET, hExprIsConst): a fixed one (fixed_address), cast to
 * another pointer, or moved by a constant.
 *
 * @param value  the value, checked
 * @return       true if it is
 */
static bool static_address(const ast_node_t *value) {
    double number;
    switch (value->kind) {
    case AST_ADDRESS:
        return fixed_address(value);
    case AST_CONVERT:
        return value->a && static_address(value->a);
    case AST_BINARY:
        if (value->op == TOK_PLUS && semantic_fold(value->a, &number)) {
            return static_address(value->b);
        }
        return (value->op == TOK_PLUS || value->op == TOK_MINUS) && static_address(value->a)
               && semantic_fold(value->b, &number);
    default:
        return false;
    }
}

/**
 * Checks the starting value of DIM Type.name, a TYPE's STATIC field, of a
 * SHARED variable, or of a STATIC variable (STATIC, or DIM and VAR in a
 * procedure written ... STATIC), which it has before the program runs
 * (fbc's are static, made before the constructors run): known by then
 * (EXPECTED CONSTANT), a constant or a static_address; a STRING has none (VAR-LEN STRINGS CANNOT BE
 * INITIALIZED), but a STRING * n has.
 *
 * @param s      the analysis
 * @param decl   the DECL
 * @param value  the value, or a LIST of them for an array
 */
static void expect_static_start(semantic_t *s, const ast_node_t *decl, const ast_node_t *value) {
    double number;
    if (decl->symbol->type == TYPE_STRING && !decl->c) {
        semantic_raise(s, BASIC_ERR_VAR_LEN_STRING_INITIALIZED, decl->line);
    }
    if (value->kind == AST_LIST) {
        for (const ast_node_t *item = value->a; item; item = item->next) {
            expect_static_start(s, decl, item);
        }
    } else if (decl->symbol->type == TYPE_DOUBLE && !semantic_fold(value, &number)
               && !semantic_constant(value) && !static_address(value)) {
        semantic_raise(s, BASIC_ERR_EXPECTED_CONSTANT, decl->line);
    }
}

/**
 * Whether a reference may refer to what its starting value names, as
 * fbc's hCheckAndBuildByrefInitializer allows: a variable, an array's
 * element or a field (not a bit field), not a FUNCTION's result or any
 * other value.
 *
 * @param target  the starting value, checked
 * @return        true if it may
 */
static bool referable(const ast_node_t *target) {
    const symbol_t *sym = target->symbol;
    if (target->kind == AST_MEMBER) {
        return symbols_is_place(target) && sym && !sym->bits
               && (sym->kind == SYM_VARIABLE || (sym->kind == SYM_ARRAY && target->a));
    }
    if (target->kind != AST_NAME || !sym) {
        return false;
    }
    return sym->kind == SYM_VARIABLE || (sym->kind == SYM_ARRAY && target->a);
}

/**
 * Whether a reference's type takes what it refers to, as fbc's
 * typeCalcMatch does BYREF: a number as a BYREF parameter takes it
 * (byref_number_fits), a STRING only a STRING, a ZSTRING only a ZSTRING *
 * n, a record one of its TYPE or of one that extends it. VAR BYREF takes
 * the type of what it refers to.
 *
 * @param decl    the reference's DECL
 * @param target  what it refers to, checked
 * @return        true if it does
 */
static bool reference_fits(const ast_node_t *decl, const ast_node_t *target) {
    const symbol_t *sym  = decl->symbol;
    const symbol_t *have = target->symbol;
    if (decl->op == TOK_NONE) {
        return true;
    }
    if (sym->type != target->type) {
        return false;
    }
    if (sym->type == TYPE_RECORD) {
        return related(have->record, sym->record);
    }
    if (sym->type == TYPE_STRING) {
        bool zstring = (have->flags & SYM_ZSTRING) != 0;
        return (decl->flags & AST_ZSTRING) ? zstring : !zstring && !have->width;
    }
    return byref_number_fits(sym->declared, numeric_keyword(target));
}

/**
 * Checks what a SHARED or STATIC reference refers to: something whose
 * place is known before the program runs, as fbc wants a global's
 * starting value (hValidateGlobalVarInit): a SHARED or STATIC variable,
 * or an element of such an array of fixed bounds at indexes known before
 * it runs (EXPECTED CONSTANT); a SHARED one may not refer to a STATIC
 * variable of the main program, its own (LOCAL SYMBOLS CAN'T BE
 * REFERENCED).
 *
 * @param s       the analysis
 * @param node    the DIM
 * @param decl    the reference's DECL
 */
static void expect_static_reference(semantic_t *s, const ast_node_t *node, const ast_node_t *decl) {
    const ast_node_t *target = decl->b;
    const symbol_t   *sym    = target->symbol;
    double            index;
    bool fixed = target->kind == AST_NAME && !(sym->flags & (SYM_DYNAMIC | SYM_VAR_LENGTH));
    for (const ast_node_t *n = target->a; fixed && n; n = n->next) {
        fixed = semantic_fold(n, &index);
    }
    if (!fixed || !(sym->flags & (SYM_SHARED | SYM_STATIC | SYM_MAIN_STATIC))) {
        semantic_raise(s, BASIC_ERR_EXPECTED_CONSTANT, decl->line);
    }
    if ((node->flags & AST_SHARED) && (sym->flags & SYM_MAIN_STATIC)) {
        semantic_raise(s, BASIC_ERR_LOCAL_REFERENCED, decl->line);
    }
}

/**
 * Checks a reference (DIM BYREF, VAR BYREF): what it refers to is a
 * variable of its type that it may change, as fbc says (INVALID DATA
 * TYPES; for a CONST one the reference must be CONST too), and for a
 * SHARED or STATIC one known before the program runs. A ZSTRING one takes
 * the length of the ZSTRING * n it refers to, and so does a VAR BYREF of
 * a STRING * n, so that what is put in fits, as fbc does not check.
 *
 * @param s     the analysis
 * @param node  the DIM or VAR
 * @param decl  the reference's DECL
 */
static void check_reference(semantic_t *s, const ast_node_t *node, const ast_node_t *decl) {
    ast_node_t *target = decl->b;
    symbol_t   *sym    = decl->symbol;
    if (!target) {
        return;
    }
    check_expression(s, target);
    if (!referable(target) || !reference_fits(decl, target)
        || (semantic_readonly(target) && !(sym->flags & SYM_READONLY))) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, decl->line);
    }
    if (node->flags & (AST_SHARED | AST_STATIC)) {
        expect_static_reference(s, node, decl);
    }
    if (sym->type == TYPE_STRING && target->symbol->width) {
        sym->width = target->symbol->width;
        sym->flags |= target->symbol->flags & SYM_ZSTRING;
    }
}

/**
 * Checks a TYPE's FIELD = n: a number known before the program runs, as
 * fbc wants it (EXPECTED CONSTANT); FIELD = 1.5 and FIELD = 3 are, though
 * they pack nothing.
 *
 * @param s     the analysis
 * @param node  the TYPE
 */
static void expect_alignment(semantic_t *s, const ast_node_t *node) {
    double value;
    if (!node->body) {
        return;
    }
    if (check_expression(s, node->body) != TYPE_DOUBLE || !semantic_fold(node->body, &value)) {
        semantic_raise(s, BASIC_ERR_EXPECTED_CONSTANT, node->line);
    }
}

/**
 * Checks a declaration: array bounds are numbers, a starting value has
 * the declared type; the destructor that destroys a record declared may
 * be used here (DESTRUCTOR HAS NO PUBLIC ACCESS for a PRIVATE one).
 *
 * @param s     the analysis
 * @param node  the DIM, REDIM, VAR, CONST or TYPE
 */
static void check_declaration(semantic_t *s, const ast_node_t *node) {
    if (node->kind == AST_DIM && (node->flags & AST_EXTERN)) {
        return; /* EXTERN declares only; what defines the variable is checked */
    }
    for (ast_node_t *decl = node->a; decl; decl = decl->next) {
        if (decl->flags & AST_BYREF) {
            check_reference(s, node, decl);
            continue;
        }
        for (ast_node_t *range = decl->a; range && range->b; range = range->next) {
            if (range->a) {
                convert(s, range->a, TOK_INTEGER, BASIC_ERR_INVALID_DATA_TYPES);
                expect(s, range->a, TYPE_DOUBLE);
            }
            convert(s, range->b, TOK_INTEGER, BASIC_ERR_INVALID_DATA_TYPES);
            expect(s, range->b, TYPE_DOUBLE);
        }
        if (decl->d && decl->d->kind == AST_MEMBER) {
            check_expression(s, decl->d->b); /* REDIM r.list(...)'s record */
        }
        if (node->kind == AST_DIM && decl->a && decl->symbol && decl->symbol->kind == SYM_ARRAY
            && !semantic_known_bounds(decl->a)) {
            decl->symbol->flags |= SYM_VAR_LENGTH;
        }
        if (decl->symbol && decl->symbol->node == decl) {
            fixed_declare(s, decl, decl->symbol); /* a REDIM's array keeps its own */
        }
        expect_constructible(s, node, decl);
        ANALYZER_ASSUME(!decl->b || decl->symbol); /* resolve_symbols declared it */
        if (decl->b && decl->symbol->kind != SYM_ARRAY) {
            construct_from(s, decl->b, decl->symbol->record, false);
        }
        if (decl->b) {
            check_initializer(s, decl->b, decl->symbol, decl->a);
        }
        bool kept = (node->kind == AST_DIM && decl->d)
                    || ((node->kind == AST_DIM || node->kind == AST_VAR)
                        && (node->flags & (AST_STATIC | AST_SHARED)));
        if (kept && decl->b) {
            expect_static_start(s, decl, decl->b);
        }
        if ((node->kind == AST_CONST || (decl->flags & AST_CONSTANT)) && decl->b
            && !semantic_constant(decl->b)) {
            semantic_raise(s, BASIC_ERR_EXPECTED_CONSTANT, decl->line);
        }
        if (node->kind == AST_CONST && !(decl->symbol->flags & SYM_FOLDED)) {
            semantic_fold_constant(decl->symbol, decl); /* CONST n = SIZEOF(x), a number now */
        }
        if (decl->symbol && decl->symbol->record) {
            semantic_access(s, decl->symbol->record->destructor, BASIC_ERR_NO_ACCESS_TO_DESTRUCTOR,
                            decl->line);
        }
    }
}

/**
 * Checks a procedure's parameters' types where aliases may hide them
 * (fixed_expect_passable), and gives those that are arrays of ZSTRING * n
 * their width. A FUNCTION's result may not be a STRING * n either (FIXED-
 * LEN STRINGS CANNOT BE RETURNED FROM FUNCTIONS).
 *
 * @param s     the analysis
 * @param node  the SUB, FUNCTION or DECLARE
 */
static void check_parameters(semantic_t *s, const ast_node_t *node) {
    if (node->op == TOK_STRING && node->c) {
        semantic_raise(s, BASIC_ERR_FIXED_STRING_RESULT, node->line);
    }
    for (const ast_node_t *param = node->a; param; param = param->next) {
        fixed_expect_passable(s, param);
        if (param->symbol && param->symbol->node == param) {
            fixed_declare(s, param, param->symbol);
        }
    }
}

/**
 * Checks the values a procedure's parameters pass when a call leaves them
 * out as starting values of their types, as fbc does: 2.7 for an INTEGER
 * is 3, "x" for one INVALID DATA TYPES.
 *
 * @param s      the analysis
 * @param node   the SUB, FUNCTION or DECLARE
 * @param owner  a member procedure's TYPE, whose PRIVATE members the
 *               values may use; else NULL
 */
static void check_parameter_defaults(semantic_t *s, const ast_node_t *node, const symbol_t *owner) {
    const symbol_t *within = s->within;
    s->within              = owner;
    for (const ast_node_t *param = node->a; param; param = param->next) {
        if (!param->b) {
            continue;
        }
        symbol_t sym = { 0 };
        sym.kind     = SYM_VARIABLE;
        sym.type     = semantic_keyword_type(param->op);
        pointer_give_type(s, &sym, param);
        construct_from(s, param->b, sym.record, false);
        if (param->b->kind == AST_LIST) {
            semantic_raise(s, BASIC_ERR_EXPECTED_ARRAY, param->b->line); /* = {1, 2} */
        }
        expect_start(s, param->b, &sym);
    }
    s->within = within;
}

/**
 * Checks DATA's values: expressions known before the program runs
 * (semantic_constant), else EXPECTED CONSTANT, as in fbc.
 *
 * @param s     the analysis
 * @param node  the DATA
 */
static void check_data(semantic_t *s, const ast_node_t *node) {
    for (ast_node_t *value = node->a; value; value = value->next) {
        check_expression(s, value);
        if (!semantic_constant(value)) {
            semantic_raise(s, BASIC_ERR_EXPECTED_CONSTANT, node->line);
        }
    }
}

/**
 * Checks a condition: a number, or a record its most precise CAST
 * converts (else NO MATCHING OVERLOADED FUNCTION); a string is INVALID
 * DATA TYPES, as fbc says.
 *
 * @param s     the analysis
 * @param node  the condition
 */
static void check_condition(semantic_t *s, ast_node_t *node) {
    convert(s, node, TOK_NONE, BASIC_ERR_NO_MATCHING_OVERLOAD);
    if (check_expression(s, node) != TYPE_DOUBLE) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, node->line);
    }
}

/**
 * Checks one of SWAP's operands, which must be a variable, an array's
 * element or a field, as fbc says: CANNOT MODIFY A CONSTANT for a string,
 * NO MATCHING OVERLOADED FUNCTION for a property, INVALID DATA TYPES for
 * anything else; a whole array as expect_indexed says; CANNOT MODIFY A
 * CONSTANT for what is declared AS CONST type. A conversion may stand for
 * one (expect_converted_variable).
 *
 * @param s     the analysis
 * @param node  the operand
 * @return      its type
 */
static basic_type_t swap_operand(semantic_t *s, ast_node_t *node) {
    semantic_expect_typed(s, node);
    if (node->kind == AST_INDEX) {
        return index_target(s, node);
    }

    /* What a pointer points to, *p: a place, unless it is CONST. */
    if (node->kind == AST_DEREF) {
        basic_type_t type = check_expression(s, node);
        if (node->symbol->flags & SYM_READONLY) {
            semantic_raise(s, BASIC_ERR_CANNOT_MODIFY_CONSTANT, node->line);
        }
        return type;
    }
    expect_converted_variable(s, node);
    const symbol_t *sym = node->symbol;
    if (node->kind == AST_NAME && sym && sym->kind == SYM_ARRAY) {
        expect_indexed(s, node);
    }
    if (node->kind == AST_STRING) {
        semantic_raise(s, BASIC_ERR_CANNOT_MODIFY_CONSTANT, node->line);
    }
    if (node->kind == AST_MEMBER && sym && (sym->flags & SYM_PROPERTY)) {
        semantic_raise(s, BASIC_ERR_NO_MATCHING_OVERLOAD, node->line);
    }
    bool variable = sym && (sym->kind == SYM_VARIABLE || sym->kind == SYM_ARRAY);
    bool field    = node->kind == AST_MEMBER && sym && !symbols_is_method(sym);
    if (!((node->kind == AST_NAME && variable) || field)) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, node->line);
    }
    if (semantic_readonly(node)) {
        semantic_raise(s, BASIC_ERR_CANNOT_MODIFY_CONSTANT, node->line);
    }
    return check_expression(s, node);
}

/**
 * Checks the MID statement as fbc does: a constant string, or anything
 * declared AS CONST type, cannot be changed (CANNOT MODIFY A CONSTANT);
 * then, part by part, the string and
 * the text are strings and where from and how many numbers (TYPE
 * MISMATCH). A STRING * n is changed, and read as text, in all its n
 * characters, as fbc hands it to fb_StrAssignMid.
 *
 * @param s     the analysis
 * @param node  the MID
 */
static void check_mid(semantic_t *s, ast_node_t *node) {
    if (semantic_constant(node->a) || semantic_readonly(node->a)) {
        semantic_raise(s, BASIC_ERR_CANNOT_MODIFY_CONSTANT, node->line);
    }
    expect(s, node->a, TYPE_STRING);
    expect(s, node->b, TYPE_DOUBLE);
    if (node->c) {
        expect(s, node->c, TYPE_DOUBLE);
    }
    expect(s, node->d, TYPE_STRING);
    fixed_read_whole(node->a);
    fixed_read_whole(node->d);
}

/**
 * Whether an LSET's target or record value is something fbc finds a
 * symbol for: a variable, element, field or a FUNCTION's value. Anything
 * else (a value in parentheses with operators, TYPE<T>(...)) is EXPECTED
 * IDENTIFIER.
 *
 * @param node  the target or value
 * @return      true if it is
 */
static bool lset_named(const ast_node_t *node) {
    return node->kind == AST_NAME || node->kind == AST_MEMBER || node->kind == AST_CALL;
}

/**
 * Checks LSET's or RSET's target, with fbc's errors: a whole array is
 * ARRAY ACCESS, INDEX EXPECTED; anything but a string or record (and a
 * record for RSET) INVALID DATA TYPES; a constant string, or one declared
 * AS CONST type, CANNOT MODIFY A CONSTANT; what has no symbol EXPECTED
 * IDENTIFIER.
 *
 * @param s     the analysis
 * @param node  the LSET
 * @return      the target's type
 */
static basic_type_t lset_target(semantic_t *s, ast_node_t *node) {
    ast_node_t *target = node->a;
    if (target->kind == AST_NAME && target->symbol && target->symbol->kind == SYM_ARRAY) {
        expect_indexed(s, target);
    }
    basic_type_t type = check_expression(s, target);
    if ((type != TYPE_STRING && type != TYPE_RECORD)
        || (type == TYPE_RECORD && node->op == TOK_RSET)) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, node->line);
    }
    if (semantic_constant(target) || semantic_readonly(target)) {
        semantic_raise(s, BASIC_ERR_CANNOT_MODIFY_CONSTANT, node->line);
    }
    if (!lset_named(target)) {
        semantic_raise(s, BASIC_ERR_EXPECTED_IDENTIFIER, node->line);
    }
    return type;
}

/**
 * Checks LSET or RSET as fbc does (lset_target): the value is a string
 * or a record, a record only for a record (INVALID DATA TYPES), and a
 * record value has a symbol (EXPECTED IDENTIFIER); a record of another
 * TYPE is copied byte by byte (exec_lset). A STRING * n is set, and read,
 * in all its n characters.
 *
 * @param s     the analysis
 * @param node  the LSET
 */
static void check_lset(semantic_t *s, ast_node_t *node) {
    basic_type_t type  = lset_target(s, node);
    basic_type_t value = check_expression(s, node->b);
    if ((value != TYPE_STRING && value != TYPE_RECORD) || value != type) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, node->line);
    }
    if (type == TYPE_RECORD && !lset_named(node->b)) {
        semantic_raise(s, BASIC_ERR_EXPECTED_IDENTIFIER, node->line);
    }
    fixed_read_whole(node->a);
    fixed_read_whole(node->b);
}

/**
 * Checks what GET fills or PUT writes, as fbc does: a whole array, a()
 * (a alone is ARRAY ACCESS, INDEX EXPECTED), of anything but STRINGs
 * (INVALID DATA TYPES); for GET a place it may change (check_target), for
 * PUT any value but a number known before the program runs (EXPECTED
 * IDENTIFIER, as fbc says of PUT #1, , 5). A count is for neither an
 * array nor a STRING (ELEMENTS MUST BE EMPTY FOR STRINGS AND ARRAYS).
 *
 * @param s     the analysis
 * @param node  the GET or PUT
 */
static void check_file_data(semantic_t *s, ast_node_t *node) {
    ast_node_t *data  = node->c;
    bool        count = node->d && node->d->kind != AST_OMITTED;
    if (is_whole_array(data)) {
        if (!(data->flags & AST_PARENS)) {
            expect_indexed(s, data);
        }
        whole_array(s, data);
        data->type = data->symbol->type;
        if (data->type == TYPE_STRING && !data->symbol->width) {
            semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, data->line);
        }
        if (count) {
            semantic_raise(s, BASIC_ERR_ELEMENTS_NOT_EMPTY, data->line);
        }
        return;
    }

    /* One value: a place for GET (not a CONST); for PUT no constant number. */
    double value;
    if (node->kind == AST_GET) {
        if (data->kind == AST_NAME && data->symbol && data->symbol->kind == SYM_CONST) {
            semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, data->line);
        }
        check_target(s, data);
    } else if (check_expression(s, data) == TYPE_DOUBLE && semantic_fold(data, &value)) {
        semantic_raise(s, BASIC_ERR_EXPECTED_IDENTIFIER, data->line);
    }
    if (count && data->type == TYPE_STRING) {
        semantic_raise(s, BASIC_ERR_ELEMENTS_NOT_EMPTY, data->line);
    }
}

/**
 * Checks the variable GET puts the number of bytes read into: fbc's
 * parameter is BYREF AS UINTEGER, so it must be a place of a whole number
 * of 8 bytes; anything else is INVALID DATA TYPES.
 *
 * @param s     the analysis
 * @param node  the variable
 */
static void expect_bytes_read(semantic_t *s, ast_node_t *node) {
    if (!symbols_is_place(node) || check_target(s, node) != TYPE_DOUBLE) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, node->line);
    }
    token_type_t kind = numeric_keyword(node);
    if (!numeric_whole(kind) || numeric_bytes(kind) != 8) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, node->line);
    }
}

/**
 * Checks GET #n, place, data, count, bytes or PUT #n, place, data, count:
 * numbers (check_file_data for the data, expect_bytes_read for the bytes).
 * As a function it gives the error's number, a LONG.
 *
 * @param s     the analysis
 * @param node  the GET or PUT
 * @return      TYPE_DOUBLE
 */
static basic_type_t get_put_type(semantic_t *s, ast_node_t *node) {
    expect(s, node->a, TYPE_DOUBLE);
    if (node->b) {
        expect(s, node->b, TYPE_DOUBLE);
    }
    check_file_data(s, node);
    if (node->d && node->d->kind != AST_OMITTED) {
        expect(s, node->d, TYPE_DOUBLE);
    }
    if (node->d && node->d->next) {
        expect_bytes_read(s, node->d->next);
    }
    node->type = TYPE_DOUBLE;
    return TYPE_DOUBLE;
}

/**
 * Checks ERASE's arrays, with fbc's errors: an array with indexes is a
 * TYPE MISMATCH (fbc passes the element where the array is wanted), a
 * CONST or any other value INVALID DATA TYPES, a variable, field or
 * FUNCTION EXPECTED ARRAY, an array declared AS CONST type CANNOT MODIFY
 * A CONSTANT.
 *
 * @param s     the analysis
 * @param node  the ERASE
 */
static void check_erase(semantic_t *s, const ast_node_t *node) {
    for (const ast_node_t *target = node->a; target; target = target->next) {
        bool named = target->kind == AST_NAME || target->kind == AST_MEMBER;
        if (!named || target->symbol->kind == SYM_CONST) {
            semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, target->line);
        }
        if (target->symbol->kind != SYM_ARRAY) {
            semantic_raise(s, BASIC_ERR_EXPECTED_ARRAY, target->line);
        }
        if (semantic_readonly(target)) {
            semantic_raise(s, BASIC_ERR_CANNOT_MODIFY_CONSTANT, target->line);
        }
        if (target->a) {
            semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, target->line);
        }
        if (target->kind == AST_MEMBER && !type_qualified(target)) {
            check_expression(s, target->b); /* the record the field is of */
        }
    }
}

/**
 * Checks SWAP a, b: two variables of the same kind, two numbers (of any
 * of the number types: each is converted to the other's), two strings or
 * two records of one TYPE; else TYPE MISMATCH.
 *
 * @param s     the analysis
 * @param node  the SWAP
 */
static void check_swap(semantic_t *s, ast_node_t *node) {
    basic_type_t a = swap_operand(s, node->a);
    basic_type_t b = swap_operand(s, node->b);
    if (a != b || (a == TYPE_RECORD && node->a->symbol->record != node->b->symbol->record)) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line);
    }
}

/**
 * Checks a statement's values as the walk reaches it; the walk goes on
 * into its blocks.
 *
 * @param v     the pass
 * @param node  the statement
 * @return      false: its expressions are checked here
 */
static bool enter(ast_visitor_t *v, ast_node_t *node) {
    checker_t  *c = (checker_t *)v;
    semantic_t *s = c->s;
    switch (node->kind) {
    case AST_SUB:
    case AST_FUNCTION:
        check_parameters(s, node);
        check_parameter_defaults(s, node, node->symbol->owner);
        c->procedure = node->symbol;
        s->procedure = node->symbol;
        s->within    = node->symbol->owner;
        break;
    case AST_DECLARE:
        check_parameters(s, node);
        check_parameter_defaults(s, node, NULL);
        break;
    case AST_ASSIGN:
        check_assign(s, node);
        break;
    case AST_SWAP:
        check_swap(s, node);
        break;
    case AST_MID:
        check_mid(s, node);
        break;
    case AST_LSET:
        check_lset(s, node);
        break;
    case AST_ERASE:
        check_erase(s, node);
        break;
    case AST_DELETE:
        check_delete(s, node);
        break;
    case AST_INDIRECT:
        indirect_type(s, node, true);
        break;
    case AST_CALL:
    case AST_COMMAND:
    case AST_RETURN:
    case AST_RESULT:
        check_call(c, node);
        break;
    case AST_BASE_INIT:
        check_base_init(c, node);
        break;
    case AST_REMAKE:
        check_remake(s, node);
        break;
    case AST_END:
        if (node->a) {
            expect(s, node->a, TYPE_DOUBLE); /* the exit code */
        }
        break;
    case AST_DIM:
    case AST_REDIM:
    case AST_VAR:
    case AST_CONST:
        check_declaration(s, node);
        break;
    case AST_TYPE: {
        const symbol_t *within = s->within;
        s->within              = node->symbol; /* its fields' starting values */
        expect_alignment(s, node);
        check_declaration(s, node);
        for (const ast_node_t *member = node->b; member; member = member->next) {
            check_parameters(s, member);
            check_parameter_defaults(s, member, node->symbol);
        }
        s->within = within;
        break;
    }
    case AST_PRINT:
    case AST_INPUT:
    case AST_READ:
        check_io(s, node);
        break;
    case AST_WIDTH:
        width_type(s, node);
        break;
    case AST_DATA:
        check_data(s, node);
        break;
    case AST_IF:
    case AST_WHILE:
    case AST_DO:
        if (node->a) {
            check_condition(s, node->a);
        }
        break;
    case AST_FOR:
        check_for(s, node);
        break;
    case AST_WITH:
        if (check_expression(s, node->a) != TYPE_RECORD) {
            semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, node->a->line); /* WITH n, as fbc */
        }
        break;
    case AST_SELECT:
        check_select(s, node);
        break;
    case AST_PSET:
    case AST_LINE:
    case AST_CIRCLE:
        check_graphics(s, node);
        break;
    case AST_PAINT:
        check_paint(s, node);
        break;
    case AST_DRAW:
        if (node->body) {
            expect_image(s, node->body);
        }
        expect(s, node->a, TYPE_STRING);
        break;
    case AST_VIEW:
    case AST_WINDOW:
        check_view(s, node);
        break;
    case AST_VIEW_PRINT:
        view_print_type(s, node);
        break;
    case AST_DRAW_STRING:
    case AST_IMAGE_GET:
    case AST_IMAGE_PUT:
        check_image_statement(s, node);
        break;
    case AST_OPEN:
        expect(s, node->a, TYPE_STRING);
        expect(s, node->b, TYPE_DOUBLE);
        if (node->c) {
            expect(s, node->c, TYPE_DOUBLE); /* LEN = n */
        }
        break;
    case AST_GET:
    case AST_PUT:
        get_put_type(s, node);
        break;
    case AST_SEEK:
        expect(s, node->a, TYPE_DOUBLE);
        expect(s, node->b, TYPE_DOUBLE);
        break;
    case AST_CLOSE:
        expect_numbers(s, node->a);
        break;
    case AST_SHOW:
        if (node->a) {
            expect(s, node->a, TYPE_STRING); /* SixtyFour.Show's word */
        }
        if (node->b) {
            expect(s, node->b, TYPE_STRING); /* SHOW DISPLAY's ID */
        }
        break;
    case AST_ON:
    case AST_ERROR:
        if (node->a) {
            convert(s, node->a, TOK_INTEGER, BASIC_ERR_TYPE_MISMATCH);
            expect(s, node->a, TYPE_DOUBLE);
        }
        break;
    default:
        break;
    }
    return false;
}

/**
 * Notes a procedure ending.
 *
 * @param v     the pass
 * @param node  the node
 */
static void leave(ast_visitor_t *v, const ast_node_t *node) {
    if (node->kind == AST_SUB || node->kind == AST_FUNCTION) {
        ((checker_t *)v)->procedure    = NULL;
        ((checker_t *)v)->s->procedure = NULL;
        ((checker_t *)v)->s->within    = NULL;
    }
    if (node->kind == AST_FOR && (node->flags & AST_RECORD_FOR)) {
        check_for_operators(((checker_t *)v)->s, node);
    }
}

/**
 * Checks that a name used is no STATIC field without its DIM Type.name,
 * nor an EXTERN variable nothing defines, which fbc's linker reports
 * (UNDEFINED REFERENCE), after every other error. LBOUND and UBOUND of
 * an array of known bounds use none: fbc works them out beforehand.
 *
 * @param v     the walk
 * @param node  a node
 * @return      true if the walk goes on into its operands
 */
static bool expect_defined_static(ast_visitor_t *v, ast_node_t *node) {
    const symbol_t *sym = node->symbol;
    if (node->kind == AST_BUILTIN && (node->op == TOK_LBOUND || node->op == TOK_UBOUND)
        && node->a->symbol && node->a->symbol->kind == SYM_ARRAY
        && !(node->a->symbol->flags & (SYM_DYNAMIC | SYM_VAR_LENGTH))) {
        return false;
    }
    bool variable = sym && (sym->kind == SYM_VARIABLE || sym->kind == SYM_ARRAY);
    bool unmade   = variable
                    && (((sym->flags & SYM_STATIC_MEMBER) && !(sym->flags & SYM_DEFINED))
                        || (sym->flags & SYM_EXTERN));
    if (node->kind == AST_NAME && unmade) {
        semantic_raise(((checker_t *)v)->s, BASIC_ERR_UNDEFINED_REFERENCE, node->line);
    }
    return true;
}

/**
 * Runs the pass, then looks for STATIC fields and EXTERN variables used
 * but never defined.
 *
 * @param s        the analysis
 * @param program  the program's statements
 */
void check_types(semantic_t *s, ast_node_t *program) {
    checker_t c = {
        { enter, leave, NULL, NULL },
        s, NULL
    };
    ast_walk(&c.base, program);

    checker_t statics = {
        { expect_defined_static, NULL, NULL, NULL },
        s, NULL
    };
    ast_walk(&statics.base, program);
}
