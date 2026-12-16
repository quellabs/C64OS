/*
 * Choosing among a member procedure's overloads: several of one name in a
 * TYPE, each taking other arguments (r.f(1) and r.f("A")). As FreeBASIC
 * does, the one that fits the arguments best is called: each argument
 * must be of its parameter's type, and fits best when of the same type as
 * written, then of the type closest to it as fbc ranks them (convert.c),
 * or else be a record that a CAST of its TYPE converts; a record of a
 * TYPE that extends the parameter's fits less the further it is from it.
 * A record parameter also takes what a constructor of its TYPE takes, or
 * a record whose TYPE has a CAST to it (record_score).
 * Scores and their oddities are fbc's (symb-proc.bas). An expression's
 * numeric type follows FreeBASIC's (numeric.h).
 *
 * Constructors are chosen alike, among a TYPE's, and a PROPERTY's getters
 * for a value, its setters for an assignment.
 *
 * Errors: ARGUMENT COUNT MISMATCH when there is only one, or when there
 * are two or more arguments more than any overload has parameters (fbc
 * stops reading them there, parser-proccall-args.bas); NO MATCHING
 * OVERLOADED FUNCTION when none fits, AMBIGUOUS CALL TO OVERLOADED
 * FUNCTION when two fit as well.
 */
#include "basic/numeric.h"
#include "basic/visitors/visitors.h"

/**
 * The numeric type of a built-in function's value (numeric_builtin), and
 * where fbc works it out beforehand, the constant's it makes: ASC of a
 * string known then is an INTEGER, as is SGN of a whole number known then
 * (of its own type, promoted); SGN of any other whole number is a LONG,
 * as fbc's run-time function gives it. SCREEN without a cell gives the
 * pages, a LONG, as SCREENSET does.
 *
 * @param node  the BUILTIN, checked
 * @return      its type
 */
static token_type_t builtin_keyword(const ast_node_t *node) {
    token_type_t arg =
        node->a && node->a->type == TYPE_DOUBLE ? numeric_keyword(node->a) : TOK_DOUBLE;
    if (node->op == TOK_ASC && semantic_constant(node)) {
        return TOK_INTEGER;
    }
    if (node->op == TOK_SGN && numeric_whole(arg) && !semantic_constant(node->a)) {
        return TOK_LONG;
    }
    if (node->op == TOK_SCREEN && !node->a) {
        return TOK_LONG; /* the pages, as SCREENSET gives them */
    }
    return numeric_builtin(node->op, arg);
}

/**
 * The numeric type of an expression, as FreeBASIC sees it (numeric.h): a
 * literal's as written, a variable's as declared (a bit field's as it
 * reads: symbols_bits_type), an operator's or built-in function's from
 * its operands'.
 *
 * @param node  the expression, checked to be a number
 * @return      TOK_DOUBLE, or a whole-number type such as TOK_INTEGER
 */
token_type_t numeric_keyword(const ast_node_t *node) {
    switch (node->kind) {
    case AST_NUMBER:
        return node->numeric != TOK_NONE ? node->numeric : TOK_DOUBLE;
    case AST_NAME:
    case AST_MEMBER:
        if (node->symbol->bits) {
            return symbols_bits_type(node->symbol);
        }
        return node->symbol->declared != TOK_NONE ? node->symbol->declared : TOK_DOUBLE;
    case AST_UNARY:
        return numeric_unary(node->op, numeric_keyword(node->a));
    case AST_BINARY:
        if (node->a->type != TYPE_DOUBLE || node->b->type != TYPE_DOUBLE) {
            return TOK_INTEGER; /* a comparison of strings */
        }
        if (node->op == TOK_MINUS && node->a->target && node->b->target) {
            return TOK_INTEGER; /* how many lie between two pointers */
        }
        return numeric_binary(node->op, numeric_keyword(node->a), numeric_keyword(node->b));
    case AST_BUILTIN:
        return builtin_keyword(node);
    case AST_IS:
        return TOK_INTEGER;
    case AST_INDEX:
        return TOK_UBYTE; /* a character of a string */
    case AST_WIDTH:
    case AST_VIEW_PRINT:
    case AST_GET:
    case AST_PUT:
        return TOK_LONG;
    case AST_CONVERT:
        return pointer_declared(node->op);
    case AST_ADDRESS:
        return TOK_UINTEGER;
    case AST_DEREF:
        return node->symbol && node->symbol->declared != TOK_NONE ? node->symbol->declared
                                                                  : TOK_DOUBLE;
    case AST_IIF:
        return numeric_higher(numeric_keyword(node->b), numeric_keyword(node->c));
    default:
        return TOK_DOUBLE;
    }
}

/**
 * The ENUM an expression's value is of, as FreeBASIC types it: a
 * variable's, array's, parameter's, field's or element's declared so, a
 * FUNCTION's result, a conversion to one, or IIF's when both its values
 * are of it. An operation on one gives an INTEGER (ast-node-bop.bas).
 *
 * @param node  the expression, checked
 * @return      the ENUM, or NULL for any other value
 */
const symbol_t *enum_of(const ast_node_t *node) {
    switch (node->kind) {
    case AST_NAME:
    case AST_MEMBER:
        return node->symbol && node->symbol->node ? semantic_enum(node->symbol->node) : NULL;
    case AST_CONVERT:
        return semantic_enum(node);
    case AST_IIF: {
        const symbol_t *e = enum_of(node->b);
        return e == enum_of(node->c) ? e : NULL;
    }
    default:
        return NULL;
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

/* Choosing a constructor that converts a value: its own parameters are
 * not converted by constructors again (fbc's FB_SYMBFINDOPT_NO_CTOR). */
static bool constructing;

/**
 * The constructor of a TYPE that makes a record of a value alone, as fbc
 * finds it (symbFindCtorOvlProc): its parameters after the first must
 * have values, and the value is not converted by another constructor to
 * fit the first.
 *
 * @param s       the analysis
 * @param record  the TYPE
 * @param value   the value
 * @return        the constructor, or NULL if none takes the value
 */
symbol_t *select_constructor(semantic_t *s, const symbol_t *record, const ast_node_t *value) {
    if (!record->constructors || constructing) {
        return NULL;
    }
    ast_node_t alone = *value;
    alone.next       = NULL;
    constructing     = true;
    symbol_t *ctor   = select_overload(s, record->constructors, record->constructors, &alone,
                                       value->line, OVERLOAD_OPTIONAL);
    constructing     = false;
    return ctor;
}

/**
 * How well a value of another type fits a record parameter, as fbc scores
 * it (symb-proc.bas, hCheckCtorOvl and hCheckCastOvlEx): one a
 * constructor of the parameter's TYPE takes alone fits half, less the
 * STRUCT's place; failing that, a record whose TYPE has a CAST to the
 * parameter's fits as a CAST does.
 *
 * @param s       the analysis
 * @param arg     the argument, checked
 * @param record  the parameter's TYPE
 * @return        the score; -1 if it does not fit
 */
static int record_score(semantic_t *s, const ast_node_t *arg, const symbol_t *record) {
    if (select_constructor(s, record, arg)) {
        return CONVERT_HALF - CONVERT_STRUCT;
    }
    if (arg->type == TYPE_RECORD && cast_find(arg->symbol->record, TOK_IDENTIFIER, record)) {
        return CONVERT_FULL - CONVERT_TYPE + CONVERT_CAST;
    }
    return -1;
}

/**
 * The score of an argument of its parameter's very type, as CONST changes
 * it in fbc (hCheckOvlParam, symbCheckConstAssignTopLevel): where one is
 * CONST and the other not, a BYREF parameter that is not CONST takes no
 * CONST argument, else the fit is less than a full one; a BYVAL
 * parameter takes either, the CONST one a little better.
 *
 * @param arg    the argument, checked
 * @param param  the parameter's DECL
 * @param score  its score as for a full fit (less for a base TYPE's)
 * @return       the score, or -1 if it does not fit
 */
static int readonly_score(const ast_node_t *arg, const ast_node_t *param, int score) {
    bool have  = semantic_readonly(arg);
    bool want  = param->flags & AST_READONLY;
    bool byref = semantic_byref(param);
    if (have == want) {
        return score;
    }
    if (byref && have) {
        return -1;
    }
    if (score > CONVERT_TYPE) {
        score -= CONVERT_CONV; /* fbc: OvlMatchScore(FB_DATATYPES, 0) */
    }
    return byref ? score : score + CONVERT_LEVEL * (want ? 2 : 1);
}

/**
 * How well a number fits a parameter where either is of an ENUM, as fbc
 * scores it (symb-proc.bas, hCheckOvlParam and hCalcTypesDiff): an ENUM
 * parameter takes only its own ENUM, fully; another number parameter
 * takes an ENUM as the INTEGER it stands for, though not fully.
 *
 * @param arg    the argument, a number, checked
 * @param param  the parameter's DECL, of a number
 * @return       the score; -1 if it does not fit
 */
static int enum_score(const ast_node_t *arg, const ast_node_t *param) {
    const symbol_t *want = semantic_enum(param);
    if (want) {
        return enum_of(arg) == want ? readonly_score(arg, param, CONVERT_FULL) : -1;
    }
    return CONVERT_HALF - 10 * convert_rank(TOK_INTEGER, param->op);
}

/**
 * How well what one pointer points to fits what another does, the rest
 * alike, as fbc's typeCalcMatch scores it: the same type fully; with
 * CONST added a little less (CONST taken away does not fit); a record
 * of a TYPE extending the one wanted half, as a whole number of the same
 * size (INTEGER for LONGINT).
 *
 * @param s     the analysis
 * @param want  the parameter's pointer's target
 * @param have  the argument's
 * @return      the score; -1 if it does not fit
 */
static int target_score(semantic_t *s, const symbol_t *want, const symbol_t *have) {
    if (symbols_same_type(want, have)) {
        return CONVERT_FULL;
    }
    if ((have->flags & SYM_READONLY) && !(want->flags & SYM_READONLY)) {
        return -1;
    }
    bool alike = want->declared == have->declared && want->record == have->record
                 && want->width == have->width && !((want->flags ^ have->flags) & SYM_ZSTRING)
                 && symbols_same_type(want->target, have->target);
    if (alike) {
        return CONVERT_TYPE + CONVERT_LEVEL; /* fbc: TYPEMATCH + OvlMatchScore(1, 0) */
    }
    if (want->record && have->record && symbols_base_level(have->record, want->record) > 0) {
        return CONVERT_HALF;
    }
    bool whole = semantic_whole_number(want->declared) && semantic_whole_number(have->declared)
                 && !want->target && !have->target;
    if (whole && pointer_size(s, want) == pointer_size(s, have)) {
        return CONVERT_HALF - 10 * convert_rank(want->declared, have->declared);
    }
    return -1;
}

/**
 * How well a number fits a parameter where either is a pointer, as fbc
 * scores it (symb-proc.bas, hCalcTypesDiff): a pointer takes a pointer
 * by what they point to (target_score), any pointer half where either is
 * an ANY PTR, and a constant 0 as little as anything fits; a pointer
 * fits no other number.
 *
 * @param s      the analysis
 * @param arg    the argument, a number, checked
 * @param param  the parameter's DECL, of a number
 * @return       the score; -1 if it does not fit
 */
static int pointer_score(semantic_t *s, const ast_node_t *arg, const ast_node_t *param) {
    const symbol_t *want = param->op == TOK_PTR ? param->symbol->target : NULL;
    const symbol_t *have = arg->target;
    if (!want || !have) {
        bool zero = want && arg->kind == AST_NUMBER && arg->number == 0
                    && semantic_whole_number(arg->numeric);
        return zero ? 1 : -1; /* fbc: FB_OVLPROC_LOWEST_MATCH */
    }
    if (want->declared == TOK_ANY || have->declared == TOK_ANY) {
        return CONVERT_HALF;
    }
    return target_score(s, want, have);
}

/**
 * Whether a string is a ZSTRING for fbc: a literal, a ZSTRING * n, or
 * what a ZSTRING PTR points to. Any other string is a STRING (or a STRING
 * * n), which fits a ZSTRING PTR or STRING parameter differently.
 *
 * @param arg  the argument, a string, checked
 * @return     true if it is
 */
static bool zstring_value(const ast_node_t *arg) {
    const symbol_t *sym   = arg->kind == AST_NAME || arg->kind == AST_MEMBER ? arg->symbol : NULL;
    bool            named = sym && (sym->kind == SYM_VARIABLE || sym->kind == SYM_ARRAY);
    return arg->kind == AST_STRING || pointer_reaches_zstring(arg)
           || (named && (sym->flags & SYM_ZSTRING));
}

/**
 * How well a string fits a ZSTRING PTR parameter, whose argument it
 * becomes the address of (pass_text), as fbc scores it (hCalcTypesDiff's
 * string table): a ZSTRING one less than fully, a STRING two less.
 *
 * @param arg  the argument, a string, checked
 * @return     the score
 */
static int text_score(const ast_node_t *arg) {
    return CONVERT_FULL - (zstring_value(arg) ? 1 : 2);
}

/**
 * How well what a ZSTRING PTR points to (*z, z[i]) fits a number
 * parameter: as fbc scores it (hCalcTypesDiff), as its first character's
 * UBYTE would; the call then stops at it, a TYPE MISMATCH, as fbc's does.
 * Any other string, or value of another type, does not fit.
 *
 * @param arg    the argument, checked: not of the parameter's type
 * @param param  the parameter's DECL
 * @return       the score; -1 if it does not fit
 */
static int zstring_score(const ast_node_t *arg, const ast_node_t *param) {
    bool number = semantic_keyword_type(param->op) == TYPE_DOUBLE && param->op != TOK_PTR
                  && !semantic_enum(param);
    if (!number || !pointer_reaches_zstring(arg)) {
        return -1;
    }
    return convert_score(param->op, NULL, TOK_UBYTE, NULL);
}

/**
 * How well an argument fits a parameter.
 *
 * @param s      the analysis
 * @param arg    the argument
 * @param param  the parameter's DECL
 * @return       FULL for the same type, less for another number
 *               (convert_score) and for a record of a TYPE that extends
 *               the one wanted (the more, the further), a little less
 *               for a string of the other kind (text_score), 1 for a
 *               TYPE(...) record, a record's CAST's (cast_score), a
 *               value converted to a record parameter's TYPE
 *               (record_score); -1 if it does not fit
 */
static int arg_score(semantic_t *s, ast_node_t *arg, const ast_node_t *param) {
    basic_type_t    want   = semantic_keyword_type(param->op);
    const symbol_t *record = semantic_record(s, param);
    if (param->flags & AST_ARRAY) {
        bool same = whole_array(arg) && arg->symbol->type == want && arg->symbol->record == record
                    && enum_of(arg) == semantic_enum(param);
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
    uint32_t level = type == TYPE_RECORD && record && arg->symbol->record != record
                         ? symbols_base_level(arg->symbol->record, record)
                         : 0;
    if (record && (type != want || (arg->symbol->record != record && !level))) {
        return record_score(s, arg, record);
    }
    if (type == TYPE_STRING && pointer_takes_text(param)) {
        return text_score(arg);
    }
    if (type != want) {
        return zstring_score(arg, param);
    }
    if (type == TYPE_STRING && zstring_value(arg) && !(param->flags & AST_ZSTRING)) {
        return readonly_score(arg, param, CONVERT_FULL - 2); /* fbc: a ZSTRING to a STRING */
    }
    if (level) {
        return readonly_score(arg, param, CONVERT_FULL - CONVERT_LEVEL * (int)level);
    }
    if (type == TYPE_DOUBLE && (param->op == TOK_PTR || arg->target)) {
        return pointer_score(s, arg, param);
    }
    if (type == TYPE_DOUBLE && (semantic_enum(param) || enum_of(arg))) {
        return enum_score(arg, param);
    }
    token_type_t keyword = pointer_declared(param->op);
    if (type == TYPE_DOUBLE && numeric_keyword(arg) != keyword) {
        return convert_score(keyword, NULL, numeric_keyword(arg), NULL);
    }
    return readonly_score(arg, param, CONVERT_FULL);
}

/**
 * How well a call's arguments fit a member procedure. One left out fits
 * fully a parameter that has a value to pass, and so do those past the
 * last given, though they add nothing (fbc's hCheckOvlProc); one left out
 * at the end of the list is passed over, f(1, ), as fbc counts none
 * there.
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
    uint32_t          exact = 0, i = 0;
    const ast_node_t *param = proc->node->a;
    ast_node_t       *arg   = args;
    for (; arg && param; arg = arg->next, param = param->next, i++) {
        bool omitted = arg->kind == AST_OMITTED;
        int  score   = omitted ? (symbols_parameter_default(proc, i) ? CONVERT_FULL : -1)
                               : arg_score(s, arg, param);
        if (score < 0) {
            return -1;
        }
        exact += score >= CONVERT_TYPE;
        total += score;
    }
    if (arg && arg->kind == AST_OMITTED && !arg->next) {
        arg = NULL;
    }
    for (; param; param = param->next, i++) {
        if (!symbols_parameter_default(proc, i)) {
            return -1;
        }
    }
    if (arg || (binary && !exact)) {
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
 * The most parameters any of the procedures a call chooses among has.
 *
 * @param list   the procedures
 * @param first  the one resolved
 * @return       the most
 */
uint32_t overload_most_parameters(const symbol_t *list, const symbol_t *first) {
    uint32_t most = 0;
    for (const symbol_t *m = list; m; m = m->next) {
        if (candidate(m, first) && m->parameters > most) {
            most = m->parameters;
        }
    }
    return most;
}

/**
 * The error for a call that no overload fits: fbc reads no more arguments
 * than the most any overload takes, and one more past a comma, so two or
 * more past them are ARGUMENT COUNT MISMATCH; else NO MATCHING OVERLOADED
 * FUNCTION.
 *
 * @param args  the call's arguments
 * @param most  the most parameters an overload has
 * @return      the error
 */
basic_error_code_t overload_unmatched(const ast_node_t *args, uint32_t most) {
    return ast_list_count(args) > most + 1 ? BASIC_ERR_ARGUMENT_COUNT_MISMATCH
                                           : BASIC_ERR_NO_MATCHING_OVERLOAD;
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
        semantic_expect_arguments(s, first, args, line);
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
        semantic_raise(s, overload_unmatched(args, overload_most_parameters(list, first)), line);
    }
    if (tie) {
        semantic_raise(s, BASIC_ERR_AMBIGUOUS_OVERLOAD, line);
    }
    return best;
}
