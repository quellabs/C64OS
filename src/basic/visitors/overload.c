/*
 * Choosing among a member procedure's overloads: several of one name in a
 * TYPE, each taking other arguments (r.f(1) and r.f("A")). As FreeBASIC
 * does, the one that fits the arguments best is called: each argument
 * must be of its parameter's type, and fits best when of the same type as
 * written, then of the type closest to it as fbc ranks them (convert.c),
 * or else be a record that a CAST of its TYPE converts; a record of a
 * TYPE that extends the parameter's fits less the further it is from it.
 * Scores and their
 * oddities are fbc's (symb-proc.bas). An expression's numeric
 * type follows FreeBASIC's: 1 is an INTEGER and 1.5 a DOUBLE, a variable
 * has its declared type, "/" and "^" give a DOUBLE, "\" and MOD a whole
 * number, and "+" "-" "*" give a whole number for two whole numbers.
 *
 * Constructors are chosen alike, among a TYPE's, and a PROPERTY's getters
 * for a value, its setters for an assignment.
 *
 * Errors: ARGUMENT COUNT MISMATCH when there is only one, NO MATCHING
 * OVERLOADED FUNCTION when none fits, AMBIGUOUS CALL TO OVERLOADED
 * FUNCTION when two fit as well.
 */
#include "basic/visitors/visitors.h"

/**
 * Whether a number is written with a fraction or an exponent (1.0, 1E3),
 * which makes it a DOUBLE, or with a type's suffix of one.
 *
 * @param node  the NUMBER
 * @return      true for such a number
 */
static bool fractional_literal(const ast_node_t *node) {
    if (!node->text || node->text[0] == '&') {
        return false; /* &HFF and the others are whole numbers */
    }
    for (uint32_t i = 0; i < node->length; i++) {
        char c = node->text[i];
        if (c == '.' || c == 'E' || c == 'e' || c == 'D' || c == 'd' || c == '#' || c == '!') {
            return true;
        }
    }
    return false;
}

/**
 * The numeric type an operator's result has.
 *
 * @param node  the BINARY
 * @return      TOK_DOUBLE, or a whole-number type
 */
static token_type_t binary_keyword(const ast_node_t *node) {
    switch (node->op) {
    case TOK_SLASH:
    case TOK_CARET:
        return TOK_DOUBLE;
    case TOK_PLUS:
    case TOK_MINUS:
    case TOK_STAR: {
        token_type_t a = numeric_keyword(node->a);
        token_type_t b = numeric_keyword(node->b);
        if (a == b) {
            return a;
        }
        return semantic_whole_number(a) && semantic_whole_number(b) ? TOK_INTEGER : TOK_DOUBLE;
    }
    default:
        return TOK_INTEGER; /* "\", MOD, comparisons, AND and the others */
    }
}

/**
 * The numeric type of an expression, as FreeBASIC sees it.
 *
 * @param node  the expression, checked to be a number
 * @return      TOK_DOUBLE, or a whole-number type such as TOK_INTEGER
 */
token_type_t numeric_keyword(const ast_node_t *node) {
    switch (node->kind) {
    case AST_NUMBER:
        return fractional_literal(node) ? TOK_DOUBLE : TOK_INTEGER;
    case AST_NAME:
    case AST_MEMBER:
        return node->symbol->declared != TOK_NONE ? node->symbol->declared : TOK_DOUBLE;
    case AST_UNARY:
        return node->op == TOK_NOT ? TOK_INTEGER : numeric_keyword(node->a);
    case AST_IS:
        return TOK_INTEGER;
    case AST_BINARY:
        return binary_keyword(node);
    default:
        return TOK_DOUBLE;
    }
}

/**
 * Whether an argument is a whole array: a name or array field without
 * indexes.
 *
 * @param arg  the argument, resolved
 * @return     true if it is
 */
static bool whole_array(const ast_node_t *arg) {
    return (arg->kind == AST_NAME || arg->kind == AST_MEMBER) && !arg->a
           && arg->symbol->kind == SYM_ARRAY;
}

/**
 * How well a record fits a number or string parameter through a CAST of
 * its TYPE, as fbc scores it (symb-proc.bas, hCheckCastOvlEx): a CAST to
 * a STRING as well as another number fits the parameter; one to a number
 * of the parameter's type, oddly, not at all, and one to another number
 * only a little.
 *
 * @param arg    the record, checked
 * @param param  the parameter's type
 * @return       the score; -1 if it does not fit
 */
static int cast_score(const ast_node_t *arg, token_type_t param) {
    const symbol_t *cast = cast_find(arg->symbol->record, param, NULL);
    if (!cast) {
        return -1;
    }

    /* fbc rescores the CAST's type against the parameter's (FULL for a
     * STRING, HALF for the same number, less for another): FULL becomes
     * FULL less TYPE plus CAST, HALF less TYPE plus CONV is nothing, and
     * anything less is CONV less STRUCT's place. */
    if (cast->declared == TOK_STRING) {
        return CONVERT_FULL - CONVERT_TYPE + CONVERT_CAST;
    }
    if (cast->declared == param) {
        return -1;
    }
    return CONVERT_CONV - CONVERT_STRUCT;
}

/**
 * How well an argument fits a parameter.
 *
 * @param s      the analysis
 * @param arg    the argument
 * @param param  the parameter's DECL
 * @return       FULL for the same type, less for another number
 *               (convert_score) and for a record of a TYPE that extends
 *               the one wanted (the more, the further), 1 for a
 *               TYPE(...) record, a record's CAST's (cast_score); -1 if
 *               it does not fit
 */
static int arg_score(semantic_t *s, ast_node_t *arg, const ast_node_t *param) {
    basic_type_t    want   = semantic_keyword_type(param->op);
    const symbol_t *record = semantic_record(s, param);
    if (param->flags & AST_ARRAY) {
        bool same = whole_array(arg) && arg->symbol->type == want && arg->symbol->record == record;
        return same ? CONVERT_FULL : -1;
    }
    if (arg->kind == AST_RECORD && !arg->symbol) {
        return record ? 1 : -1; /* TYPE(...) takes the TYPE wanted */
    }
    if (whole_array(arg)) {
        return -1;
    }

    /* The same type of value; for numbers, how close. */
    basic_type_t type = check_expression(s, arg);
    if (type == TYPE_RECORD && want != TYPE_RECORD) {
        return cast_score(arg, param->op);
    }
    if (type != want) {
        return -1;
    }
    if (record && arg->symbol->record != record) {
        uint32_t level = symbols_base_level(arg->symbol->record, record);
        return level ? CONVERT_FULL - CONVERT_LEVEL * (int)level : -1;
    }
    return type == TYPE_DOUBLE ? convert_score(param->op, NULL, numeric_keyword(arg), NULL)
                               : CONVERT_FULL;
}

/**
 * How well a call's arguments fit a member procedure.
 *
 * @param s       the analysis
 * @param proc    the member procedure
 * @param args    the arguments
 * @param binary  true for a binary OPERATOR, which one argument at least
 *                must fit with its type (fbc's FB_SYMBFINDOPT_BOP_OVL)
 * @return        the sum of the arguments' scores; -1 if they do not fit
 */
static int candidate_score(semantic_t *s, const symbol_t *proc, ast_node_t *args, bool binary) {
    int               total = 0;
    uint32_t          exact = 0;
    const ast_node_t *param = proc->node->a;
    ast_node_t       *arg   = args;
    for (; arg && param; arg = arg->next, param = param->next) {
        int score = arg_score(s, arg, param);
        if (score < 0) {
            return -1;
        }
        exact += score >= CONVERT_TYPE;
        total += score;
    }
    if (arg || param || (binary && !exact)) {
        return -1;
    }
    return total;
}

/**
 * Whether a member procedure is one of those a call chooses among: of the
 * name of the one resolved; for a PROPERTY, of its kind too (getters for a
 * value, setters for an assignment).
 *
 * @param m      the member procedure
 * @param first  the one resolved, of the kind wanted
 * @return       true if it is one
 */
static bool candidate(const symbol_t *m, const symbol_t *first) {
    return symbols_named(m, first->name, first->length)
           && (!(first->flags & SYM_PROPERTY) || m->kind == first->kind);
}

/**
 * Chooses the member procedure or constructor a call is of, among those
 * of its name in a list.
 *
 * @param s         the analysis
 * @param list      the TYPE's member procedures or constructors
 * @param first     one of them, as resolved
 * @param args      the call's arguments, resolved
 * @param line      the call's line, for errors
 * @param mode      OVERLOAD_REQUIRED to raise an error when none fits
 *                  (else NULL), OVERLOAD_BINARY for a binary OPERATOR
 * @return          the one that fits the arguments best
 */
symbol_t *select_overload(semantic_t *s, symbol_t *list, const symbol_t *first, ast_node_t *args,
                          uint32_t line, overload_mode_t mode) {
    bool     required = mode == OVERLOAD_REQUIRED;
    uint32_t count    = 0;
    for (const symbol_t *m = list; m; m = m->next) {
        count += symbols_named(m, first->name, first->length);
    }
    if (count == 1 && required) {
        if (ast_list_count(args) != first->parameters) {
            semantic_raise(s, BASIC_ERR_ARGUMENT_COUNT_MISMATCH, line);
        }
        return (symbol_t *)first;
    }

    /* The best fit, which must be the only one that fits that well. */
    symbol_t *best  = NULL;
    int       score = -1;
    bool      tie   = false;
    for (symbol_t *m = list; m; m = m->next) {
        int fit = candidate(m, first) ? candidate_score(s, m, args, mode == OVERLOAD_BINARY) : -1;
        if (fit > score) {
            best  = m;
            score = fit;
            tie   = false;
        } else if (fit >= 0 && fit == score) {
            tie = true;
        }
    }
    if (!best && !required) {
        return NULL;
    }
    if (!best) {
        semantic_raise(s, BASIC_ERR_NO_MATCHING_OVERLOAD, line);
    }
    if (tie) {
        semantic_raise(s, BASIC_ERR_AMBIGUOUS_OVERLOAD, line);
    }
    return best;
}
