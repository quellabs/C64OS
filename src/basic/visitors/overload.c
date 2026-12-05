/*
 * Choosing among a member procedure's overloads: several of one name in a
 * TYPE, each taking other arguments (r.f(1) and r.f("A")). As FreeBASIC
 * does, the one that fits the arguments best is called: each argument
 * must be of its parameter's type, and fits best when of the same type as
 * written, then of the same kind (whole numbers for INTEGER, LONG and the
 * others; numbers with a fraction for DOUBLE), and of those the larger
 * type (fbc takes INTEGER over LONG, SHORT over BYTE). An expression's numeric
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

static token_type_t numeric_keyword(const ast_node_t *node);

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
static token_type_t numeric_keyword(const ast_node_t *node) {
    switch (node->kind) {
    case AST_NUMBER:
        return fractional_literal(node) ? TOK_DOUBLE : TOK_INTEGER;
    case AST_NAME:
    case AST_MEMBER:
        return node->symbol->declared != TOK_NONE ? node->symbol->declared : TOK_DOUBLE;
    case AST_UNARY:
        return node->op == TOK_NOT ? TOK_INTEGER : numeric_keyword(node->a);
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
 * The size of a numeric type in bytes, as FreeBASIC's on 64 bits.
 *
 * @param type  the type's keyword
 * @return      its size
 */
static int numeric_size(token_type_t type) {
    switch (type) {
    case TOK_BYTE:
    case TOK_UBYTE:
        return 1;
    case TOK_SHORT:
    case TOK_USHORT:
        return 2;
    case TOK_LONG:
    case TOK_ULONG:
        return 4;
    default:
        return 8; /* INTEGER, LONGINT, DOUBLE and the others */
    }
}

/**
 * How well a number fits a numeric parameter.
 *
 * @param arg    the argument, a number
 * @param param  the parameter's type
 * @return       100 for the same type; else more for the same kind of
 *               number than for the other, and more for a larger type
 */
static int number_score(const ast_node_t *arg, token_type_t param) {
    token_type_t keyword = numeric_keyword(arg);
    if (keyword == param) {
        return 100;
    }
    bool same_kind = semantic_whole_number(keyword) == semantic_whole_number(param);
    return (same_kind ? 50 : 10) + numeric_size(param);
}

/**
 * How well an argument fits a parameter.
 *
 * @param s      the analysis
 * @param arg    the argument
 * @param param  the parameter's DECL
 * @return       100 for the same type, less for another number
 *               (number_score), 1 for a TYPE(...) record; -1 if it does
 *               not fit
 */
static int arg_score(semantic_t *s, ast_node_t *arg, const ast_node_t *param) {
    basic_type_t    want   = semantic_keyword_type(param->op);
    const symbol_t *record = semantic_record(s, param);
    if (param->flags & AST_ARRAY) {
        bool same = whole_array(arg) && arg->symbol->type == want && arg->symbol->record == record;
        return same ? 100 : -1;
    }
    if (arg->kind == AST_RECORD && !arg->symbol) {
        return record ? 1 : -1; /* TYPE(...) takes the TYPE wanted */
    }
    if (whole_array(arg)) {
        return -1;
    }

    /* The same type of value; for numbers, how close. */
    basic_type_t type = check_expression(s, arg);
    if (type != want || (record && arg->symbol->record != record)) {
        return -1;
    }
    return type == TYPE_DOUBLE ? number_score(arg, param->op) : 100;
}

/**
 * How well a call's arguments fit a member procedure.
 *
 * @param s     the analysis
 * @param proc  the member procedure
 * @param args  the arguments
 * @return      the sum of the arguments' scores; -1 if they do not fit
 */
static int candidate_score(semantic_t *s, const symbol_t *proc, ast_node_t *args) {
    int               total = 0;
    const ast_node_t *param = proc->node->a;
    ast_node_t       *arg   = args;
    for (; arg && param; arg = arg->next, param = param->next) {
        int score = arg_score(s, arg, param);
        if (score < 0) {
            return -1;
        }
        total += score;
    }
    return arg || param ? -1 : total;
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
 * @param required  false to give NULL when none fits, rather than an error
 * @return          the one that fits the arguments best
 */
symbol_t *select_overload(semantic_t *s, symbol_t *list, const symbol_t *first, ast_node_t *args,
                          uint32_t line, bool required) {
    uint32_t count = 0;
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
        int fit = candidate(m, first) ? candidate_score(s, m, args) : -1;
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
