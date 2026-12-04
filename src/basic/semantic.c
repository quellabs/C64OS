/*
 * BASIC's semantic analysis (semantic.h): runs the passes in visitors/.
 */
#include "basic/semantic.h"
#include "basic/interpreter/number.h"
#include "basic/visitors/visitors.h"

/**
 * Sets up the analysis of a program, or of a line typed at READY.
 *
 * @param s        the analysis
 * @param symbols  the main program's symbols (at READY., the prompt's)
 * @param arena    where scopes, labels and other symbols are taken from
 * @param prompt   true for a line typed at READY.
 * @param errors   where errors are raised to
 */
void semantic_init(semantic_t *s, symbols_t *symbols, ast_arena_t *arena, bool prompt,
                   basic_error_t *errors) {
    s->symbols = symbols;
    s->arena   = arena;
    s->errors  = errors;
    s->prompt  = prompt;
    s->labels  = NULL;
}

/**
 * Raises an error found by the analysis.
 *
 * @param s     the analysis
 * @param code  what went wrong
 * @param line  the line it is on
 */
__attribute__((noreturn)) void semantic_raise(semantic_t *s, basic_error_code_t code,
                                              uint32_t line) {
    basic_raise(s->errors, code, line);
}

/**
 * The type of value a type's keyword stands for: STRING for STRING, DOUBLE
 * for DOUBLE and the whole-number types (stored as DOUBLE for now), RECORD
 * for the name of a TYPE.
 *
 * @param keyword  the type's keyword, such as TOK_INTEGER; TOK_IDENTIFIER
 *                 for a TYPE's name
 * @return         its type
 */
basic_type_t semantic_keyword_type(token_type_t keyword) {
    if (keyword == TOK_IDENTIFIER) {
        return TYPE_RECORD;
    }
    return keyword == TOK_STRING ? TYPE_STRING : TYPE_DOUBLE;
}

/**
 * The TYPE a declaration names as its type, if it names one.
 *
 * @param s      the analysis
 * @param typed  the DECL or FUNCTION
 * @return       the TYPE's symbol, or NULL for a keyword's type; raises
 *               UNDEFINED TYPE for a name that is no TYPE
 */
const symbol_t *semantic_record(semantic_t *s, const ast_node_t *typed) {
    if (typed->op != TOK_IDENTIFIER) {
        return NULL;
    }
    const ast_node_t *name = typed->c;
    const symbol_t   *sym  = symbols_find(s->symbols->main.symbols, name->text, name->length);
    if (!sym || sym->kind != SYM_TYPE) {
        semantic_raise(s, BASIC_ERR_UNDEFINED_TYPE, name->line);
    }
    return sym;
}

/**
 * Works out an operator on two numbers known before running, as the
 * interpreter would (expression.c, arithmetic).
 *
 * @param op     the operator's token
 * @param a      the left operand
 * @param b      the right operand
 * @param value  gets the result
 * @return       false for an operator not worked out here, or an error
 */
static bool fold_operator(token_type_t op, double a, double b, double *value) {
    double ia = number_round(a), ib = number_round(b);
    switch (op) {
    case TOK_PLUS:
        *value = a + b;
        return true;
    case TOK_MINUS:
        *value = a - b;
        return true;
    case TOK_STAR:
        *value = a * b;
        return true;
    case TOK_CARET:
        *value = number_power(a, b);
        return true;
    case TOK_SLASH:
        *value = a / b;
        return b != 0;
    case TOK_BACKSLASH:
    case TOK_MOD:
        if (ib == 0 || ia < -9e15 || ia > 9e15 || ib < -9e15 || ib > 9e15) {
            return false;
        }
        *value = (double)(op == TOK_MOD ? (int64_t)ia % (int64_t)ib : (int64_t)ia / (int64_t)ib);
        return true;
    default:
        return false;
    }
}

/**
 * Works out a number before the program runs, where it can be: numbers,
 * CONSTs known so, and the arithmetic of them. An array with starting
 * values needs its bounds known so, as in FreeBASIC.
 *
 * @param node   the expression, resolved
 * @param value  gets the number
 * @return       true if it could be worked out
 */
bool semantic_fold(const ast_node_t *node, double *value) {
    double a, b;
    switch (node->kind) {
    case AST_NUMBER:
        *value = node->number;
        return true;
    case AST_NAME:
        *value = node->symbol ? node->symbol->value : 0;
        return node->symbol && (node->symbol->flags & SYM_FOLDED);
    case AST_UNARY:
        if (node->op == TOK_NOT || !semantic_fold(node->a, &a)) {
            return false;
        }
        *value = node->op == TOK_MINUS ? -a : a;
        return true;
    case AST_BINARY:
        return semantic_fold(node->a, &a) && semantic_fold(node->b, &b)
               && fold_operator(node->op, a, b, value);
    default:
        return false;
    }
}

/**
 * Checks a program, or a line, and notes symbols and types on its tree.
 *
 * @param s        the analysis
 * @param program  the parser's statements
 */
void semantic_analyze(semantic_t *s, ast_node_t *program) {
    validate_placement(s, program);
    collect_types(s, program);
    collect_procedures(s, program);
    collect_labels(s, program);
    resolve_symbols(s, program);
    validate_jumps(s, program);
    check_types(s, program);
}
