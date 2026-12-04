/*
 * BASIC's semantic analysis (semantic.h): runs the passes in visitors/.
 */
#include "basic/semantic.h"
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
