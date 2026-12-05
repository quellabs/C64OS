/*
 * Choosing a PROPERTY's getter or setter, for check_types (docs/basic.md,
 * "Properties"). r.name is the getter's call, r.name(index) the indexed
 * getter's; r.name = value is the setter's call, r.name(index) = value the
 * indexed setter's. The overloads of the kind wanted are then chosen among
 * by the arguments (select_overload), as for any member procedure.
 *
 * FreeBASIC first asks whether the TYPE has an accessor of the kind at
 * all, whatever its name (PROPERTY HAS NO GET METHOD/ACCESSOR and the
 * like); then a name with no accessor of the kind is NO MATCHING
 * OVERLOADED FUNCTION if it has others, else the error the one it has
 * gives for the call: ARGUMENT COUNT MISMATCH for a setter read, INVALID
 * DATA TYPES for a getter set. As a statement (r.name(1) = 2, or r.name(1)
 * read and thrown away), the parentheses hold one index: EXPECTED
 * EXPRESSION for none, EXPECTED ')' for more.
 */
#include "basic/visitors/visitors.h"

/**
 * Whether a TYPE has a PROPERTY's accessor of a kind, of whatever name.
 *
 * @param type        the TYPE
 * @param kind        SYM_FUNCTION for a getter, SYM_SUB for a setter
 * @param parameters  how many parameters it takes
 * @return            true if it has one
 */
static bool has_accessor(const symbol_t *type, symbol_kind_t kind, uint32_t parameters) {
    for (const symbol_t *m = type->methods; m; m = m->next) {
        if ((m->flags & SYM_PROPERTY) && m->kind == kind && m->parameters == parameters) {
            return true;
        }
    }
    return false;
}

/**
 * Makes a MEMBER name one of its PROPERTY's accessors of a kind, the
 * first of them; select_overload chooses among them later.
 *
 * @param s       the analysis
 * @param member  the MEMBER, naming one of the PROPERTY's accessors
 * @param kind    SYM_FUNCTION for a getter, SYM_SUB for a setter
 * @param single  the error when the name has a single accessor, of the
 *                other kind
 */
static void choose(semantic_t *s, ast_node_t *member, symbol_kind_t kind,
                   basic_error_code_t single) {
    const symbol_t *first = member->symbol;
    symbol_t       *found = NULL;
    uint32_t        count = 0;
    for (symbol_t *m = first->owner->methods; m; m = m->next) {
        if (symbols_named(m, first->name, first->length)) {
            count++;
            found = (!found && m->kind == kind) ? m : found;
        }
    }
    if (!found) {
        semantic_raise(s, count == 1 ? single : BASIC_ERR_NO_MATCHING_OVERLOAD, member->line);
    }
    member->symbol = found;
}

/**
 * Checks that a statement's parentheses after a PROPERTY hold one index.
 *
 * @param s     the analysis
 * @param list  the indexes
 * @param line  the line, for errors
 */
static void expect_one_index(semantic_t *s, const ast_node_t *list, uint32_t line) {
    uint32_t count = ast_list_count(list);
    if (count == 0) {
        semantic_raise(s, BASIC_ERR_EXPECTED_EXPRESSION, line);
    }
    if (count > 1) {
        semantic_raise(s, BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, line);
    }
}

/**
 * Makes a PROPERTY read, r.name or r.name(index), its getter's call.
 *
 * @param s        the analysis
 * @param member   the MEMBER, resolved to the PROPERTY
 * @param indexed  true if parentheses follow the name
 */
void property_get(semantic_t *s, ast_node_t *member, bool indexed) {
    if (!has_accessor(member->symbol->owner, SYM_FUNCTION, indexed ? 1 : 0)) {
        semantic_raise(s, indexed ? BASIC_ERR_NO_INDEXED_GET : BASIC_ERR_NO_GET, member->line);
    }
    choose(s, member, SYM_FUNCTION, BASIC_ERR_ARGUMENT_COUNT_MISMATCH);
}

/**
 * Makes the target of r.name = value or r.name(index) = value its
 * setter's.
 *
 * @param s       the analysis
 * @param member  the MEMBER, resolved to the PROPERTY, with its index
 */
void property_set(semantic_t *s, ast_node_t *member) {
    bool indexed = member->flags & AST_PARENS;
    if (indexed) {
        expect_one_index(s, member->a, member->line);
    }
    if (!has_accessor(member->symbol->owner, SYM_SUB, indexed ? 2 : 1)) {
        semantic_raise(s, indexed ? BASIC_ERR_NO_INDEXED_SET : BASIC_ERR_NO_SET, member->line);
    }
    choose(s, member, SYM_SUB, BASIC_ERR_INVALID_DATA_TYPES);
}

/**
 * Makes a statement that names a PROPERTY, r.name or r.name(index), its
 * getter's call, whose value is thrown away. Values after the name
 * without parentheses (r.name 1, 2) follow a getter's call that takes
 * none: INVALID DATA TYPES, as fbc says.
 *
 * @param s     the analysis
 * @param call  the CALL, the MEMBER in b
 */
void property_call(semantic_t *s, const ast_node_t *call) {
    bool indexed = call->flags & AST_PARENS;
    if (indexed) {
        expect_one_index(s, call->a, call->line);
    }
    property_get(s, call->b, indexed);
    if (call->a && !indexed) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, call->line);
    }
}
