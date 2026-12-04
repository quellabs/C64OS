/*
 * The resolve_symbols pass: declarations, scopes, and what every name
 * stands for (symbols.h). It goes through the program in order, so a name
 * must be declared above where it is used (docs/basic.md, "Declaring
 * variables"); SUBs, FUNCTIONs and labels were collected beforehand.
 *
 * Errors: VARIABLE NOT DECLARED for an unknown name; DUPLICATED DEFINITION
 * for a name declared twice in one scope (at READY., only with another
 * type: with the same one the declaration just assigns again);
 * ARGUMENT COUNT MISMATCH for a SUB or FUNCTION called with the wrong
 * number of arguments; WRONG NUMBER OF DIMENSIONS for an array used with
 * the wrong number of indexes; UNDEFINED LABEL for GOTO or RESTORE to a
 * missing label; TYPE MISMATCH for a variable used as an array or a SUB
 * as a value; SYNTAX for a call of something that is no SUB.
 *
 * A record's field (room.exits(2)) is resolved to the field of its
 * record's TYPE: ELEMENT NOT DEFINED if that has none of the name, TYPE
 * MISMATCH if what comes before the "." is no record. The bounds of a
 * TYPE's array fields may only name CONSTs (EXPECTED CONSTANT).
 */
#include "basic/interpreter/number.h"
#include "basic/visitors/visitors.h"

typedef struct {
    ast_visitor_t base;
    semantic_t   *s;
    scope_t      *scope;     /* the innermost scope */
    symbol_t     *procedure; /* the SUB or FUNCTION being resolved, or NULL */
} resolver_t;

/**
 * Opens a scope inside the current one.
 *
 * @param r          the pass
 * @param procedure  true for a SUB's or FUNCTION's own scope
 * @param line       the line it starts on
 */
static void push(resolver_t *r, bool procedure, uint32_t line) {
    scope_t *scope = ast_alloc(r->s->arena, sizeof(scope_t), line);
    *scope         = (scope_t){ r->scope, NULL, procedure };
    r->scope       = scope;
}

/**
 * Closes the current scope.
 *
 * @param r  the pass
 */
static void pop(resolver_t *r) {
    r->scope = r->scope->outer;
}

/**
 * Gives a variable or array the slot its value lives in: in the frame of
 * the procedure it belongs to, or a global one.
 *
 * @param r    the pass
 * @param sym  the symbol
 */
static void give_slot(resolver_t *r, symbol_t *sym) {
    if (r->procedure && !(sym->flags & SYM_STATIC)) {
        sym->flags |= SYM_LOCAL;
        sym->slot = r->procedure->frame++;
    } else {
        sym->slot = r->s->symbols->globals++;
    }
}

/**
 * Declares a name in the current scope.
 *
 * @param r      the pass
 * @param decl   the DECL that names it
 * @param kind   what it is
 * @param type    its type of value
 * @param record  its TYPE, for a record; else NULL
 * @param flags   SYM_SHARED and the others
 * @return        its symbol; at READY., the one it had if declared again
 *                with the same type
 */
static symbol_t *declare(resolver_t *r, ast_node_t *decl, symbol_kind_t kind, basic_type_t type,
                         const symbol_t *record, uint32_t flags) {
    bool      main     = r->scope == &r->s->symbols->main;
    symbol_t *existing = symbols_find(r->scope->symbols, decl->text, decl->length);

    /* Twice in one scope is an error, but for re-running a line at READY. */
    if (existing) {
        if (!r->s->prompt || !main || existing->kind != kind || existing->type != type
            || existing->record != record) {
            semantic_raise(r->s, BASIC_ERR_DUPLICATED_DEFINITION, decl->line);
        }
        existing->declared = decl->op;
        decl->symbol       = existing;
        return existing;
    }

    /* The main program's symbols live as long as it does (at READY., for
     * good); the others only as long as the analysis. */
    ast_arena_t *arena = main ? r->s->symbols->arena : r->s->arena;
    symbol_t    *sym   = symbols_add(arena, &r->scope->symbols, decl, kind);
    sym->type          = type;
    sym->record        = record;
    sym->declared      = decl->op;
    sym->flags         = flags;
    give_slot(r, sym);
    decl->symbol = sym;
    return sym;
}

/**
 * Declares a name with the type its DECL gives: a keyword's, or a TYPE's.
 *
 * @param r      the pass
 * @param decl   the DECL
 * @param kind   what it is
 * @param flags  SYM_SHARED and the others
 * @return       its symbol
 */
static symbol_t *declare_typed(resolver_t *r, ast_node_t *decl, symbol_kind_t kind,
                               uint32_t flags) {
    return declare(r, decl, kind, semantic_keyword_type(decl->op), semantic_record(r->s, decl),
                   flags);
}

/**
 * Resolves DIM and STATIC: each name's bounds and starting value, then
 * the name itself.
 *
 * @param r     the pass
 * @param node  the DIM
 */
static void dim_statement(resolver_t *r, const ast_node_t *node) {
    for (ast_node_t *decl = node->a; decl; decl = decl->next) {
        ast_walk(&r->base, decl->a);
        ast_walk(&r->base, decl->b);

        bool     array = decl->flags & AST_ARRAY;
        uint32_t flags = (node->flags & AST_SHARED) ? SYM_SHARED : 0;
        flags |= ((node->flags & AST_STATIC) && r->procedure) ? SYM_STATIC : 0;
        flags |= (array && (!decl->a || !decl->a->b)) ? SYM_DYNAMIC : 0;

        symbol_t *sym   = declare_typed(r, decl, array ? SYM_ARRAY : SYM_VARIABLE, flags);
        sym->dimensions = ast_list_count(decl->a);
    }
}

/**
 * Whether a type keyword is a whole-number type, whose values are rounded.
 *
 * @param type  the keyword, or TOK_NONE
 * @return      true for INTEGER and the others
 */
static bool whole_number(token_type_t type) {
    return type != TOK_NONE && type != TOK_DOUBLE && type != TOK_STRING;
}

/**
 * Resolves VAR or CONST: each value, then the name, typed by the value
 * unless CONST gives a type. A VAR may hold a record; a CONST may not.
 *
 * @param r     the pass
 * @param node  the VAR or CONST
 */
static void valued_statement(resolver_t *r, const ast_node_t *node) {
    for (ast_node_t *decl = node->a; decl; decl = decl->next) {
        ast_walk(&r->base, decl->b);
        basic_type_t type = decl->op != TOK_NONE ? semantic_keyword_type(decl->op)
                                                 : check_expression(r->s, decl->b);
        if (type == TYPE_RECORD && node->kind == AST_CONST) {
            semantic_raise(r->s, BASIC_ERR_TYPE_MISMATCH, decl->line);
        }
        const symbol_t *record = type == TYPE_RECORD ? decl->b->symbol->record : NULL;
        symbol_t       *sym =
            declare(r, decl, node->kind == AST_CONST ? SYM_CONST : SYM_VARIABLE, type, record, 0);

        /* A CONST's number known now can size an array with starting values. */
        double value;
        if (node->kind == AST_CONST && type == TYPE_DOUBLE && semantic_fold(decl->b, &value)
            && (whole_number(decl->op) ? value == number_round(value) : true)) {
            sym->flags |= SYM_FOLDED;
            sym->value = value;
        }
    }
}

/**
 * Resolves one name of a REDIM: an existing array sized later (names()),
 * or a new one if REDIM gives its type, as FreeBASIC allows.
 *
 * @param r     the pass
 * @param decl  the DECL
 */
static void redim_name(resolver_t *r, ast_node_t *decl) {
    uint32_t  count = ast_list_count(decl->a);
    symbol_t *sym   = symbols_lookup(r->scope, decl->text, decl->length);
    if (count == 0) {
        semantic_raise(r->s, BASIC_ERR_SYNTAX, decl->line);
    }

    /* A new array, or an existing one sized later, with the same type and
     * number of dimensions as before. */
    if (!sym) {
        if (decl->op == TOK_NONE) {
            semantic_raise(r->s, BASIC_ERR_VARIABLE_NOT_DECLARED, decl->line);
        }
        sym = declare_typed(r, decl, SYM_ARRAY, SYM_DYNAMIC);
    } else if (sym->kind != SYM_ARRAY || !(sym->flags & SYM_DYNAMIC)) {
        semantic_raise(r->s, BASIC_ERR_DUPLICATED_DEFINITION, decl->line);
    } else if (decl->op != TOK_NONE
               && (semantic_keyword_type(decl->op) != sym->type
                   || semantic_record(r->s, decl) != sym->record)) {
        semantic_raise(r->s, BASIC_ERR_TYPE_MISMATCH, decl->line);
    } else if (sym->dimensions != 0 && sym->dimensions != count) {
        semantic_raise(r->s, BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, decl->line);
    }
    sym->dimensions = count;
    decl->symbol    = sym;
}

/**
 * Resolves a REDIM of a record's array field, "REDIM r.list(5)": a field
 * sized later (ANY) of a variable's, an element's or a field's record.
 *
 * @param r     the pass
 * @param decl  the DECL, its MEMBER in d
 */
static void redim_field(resolver_t *r, ast_node_t *decl) {
    ast_walk(&r->base, decl->d);
    symbol_t *field = decl->d->symbol;
    if (field->kind != SYM_ARRAY || !(field->flags & SYM_DYNAMIC)) {
        semantic_raise(r->s, BASIC_ERR_DUPLICATED_DEFINITION, decl->line);
    }
    if (!symbols_is_place(decl->d)) {
        semantic_raise(r->s, BASIC_ERR_SYNTAX, decl->line);
    }
    if (decl->op != TOK_NONE
        && (semantic_keyword_type(decl->op) != field->type
            || semantic_record(r->s, decl) != field->record)) {
        semantic_raise(r->s, BASIC_ERR_TYPE_MISMATCH, decl->line);
    }
    if (ast_list_count(decl->a) != field->dimensions) {
        semantic_raise(r->s, BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, decl->line);
    }
    decl->symbol = field;
}

/**
 * Resolves a FOR loop's head: its range, then its variable, which a FOR
 * that declares it keeps in a scope of the loop's own.
 *
 * @param r     the pass
 * @param node  the FOR
 */
static void for_statement(resolver_t *r, ast_node_t *node) {
    push(r, false, node->line);
    ast_walk(&r->base, node->b);
    ast_walk(&r->base, node->c);
    ast_walk(&r->base, node->d);
    if (node->a->kind == AST_DECL) {
        declare_typed(r, node->a, SYM_VARIABLE, 0);
    } else {
        ast_walk(&r->base, node->a);
    }
}

/**
 * Starts a WITH block: its record, then a scope of its own with the
 * block's variable for the record. That has no name: ".field" in the block
 * is a field of it (rule_with_record), of the innermost WITH's.
 *
 * @param r     the pass
 * @param node  the WITH
 */
static void with_statement(resolver_t *r, ast_node_t *node) {
    ast_walk(&r->base, node->a);
    const symbol_t *sym = node->a->symbol;
    if (!sym || !sym->record) {
        semantic_raise(r->s, BASIC_ERR_TYPE_MISMATCH, node->line);
    }
    push(r, false, node->line);
    declare(r, node, SYM_VARIABLE, TYPE_RECORD, sym->record, 0);
}

/**
 * Whether a parameter changes the caller's variable: when written BYREF,
 * and, as FreeBASIC passes them by default, a STRING or a record unless
 * written BYVAL. Arrays are always passed by reference.
 *
 * @param param  the parameter's DECL
 * @return       true if it is passed by reference
 */
static bool passed_byref(const ast_node_t *param) {
    if (param->flags & AST_BYREF) {
        return true;
    }
    return !(param->flags & AST_BYVAL) && (param->op == TOK_STRING || param->op == TOK_IDENTIFIER);
}

/**
 * Starts a SUB or FUNCTION: its scope, with its parameters, which take
 * the first slots of its frame.
 *
 * @param r     the pass
 * @param node  the SUB or FUNCTION
 */
static void procedure(resolver_t *r, ast_node_t *node) {
    r->procedure = node->symbol;
    push(r, true, node->line);

    for (ast_node_t *param = node->a; param; param = param->next) {
        bool     array = param->flags & AST_ARRAY;
        uint32_t flags = SYM_PARAMETER | (array ? SYM_DYNAMIC : 0);
        flags |= passed_byref(param) ? SYM_BYREF : 0;
        declare_typed(r, param, array ? SYM_ARRAY : SYM_VARIABLE, flags);
    }
}

/**
 * Resolves a name used in an expression or as a target: a variable, an
 * array element, a whole array, or a FUNCTION's call.
 *
 * @param r     the pass
 * @param node  the NAME
 */
static void resolve_name(resolver_t *r, ast_node_t *node) {
    symbol_t *sym = symbols_lookup(r->scope, node->text, node->length);
    if (!sym) {
        semantic_raise(r->s, BASIC_ERR_VARIABLE_NOT_DECLARED, node->line);
    }

    /* Indexes and arguments, as the symbol's kind wants them. */
    uint32_t count = ast_list_count(node->a);
    bool     ok;
    switch (sym->kind) {
    case SYM_VARIABLE:
    case SYM_CONST:
        ok = !(node->flags & AST_PARENS);
        break;
    case SYM_ARRAY:
        if (count > 0 && sym->dimensions > 0 && count != sym->dimensions) {
            semantic_raise(r->s, BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, node->line);
        }
        ok = true;
        break;
    case SYM_FUNCTION:
        if (count != sym->parameters) {
            semantic_raise(r->s, BASIC_ERR_ARGUMENT_COUNT_MISMATCH, node->line);
        }
        ok = true;
        break;
    default:
        ok = false; /* a SUB gives no value */
        break;
    }
    if (!ok) {
        semantic_raise(r->s, BASIC_ERR_TYPE_MISMATCH, node->line);
    }
    node->symbol = sym;
}

/**
 * Resolves a record's field: to the field of the TYPE of what comes
 * before the ".": a variable, an array element, a field, a FUNCTION's
 * result or TYPE<name>(...), holding a record.
 *
 * @param r     the pass
 * @param node  the MEMBER, its record and indexes resolved
 */
static void resolve_member(resolver_t *r, ast_node_t *node) {
    const symbol_t *base = node->b->symbol;
    if (!base || !base->record) {
        semantic_raise(r->s, BASIC_ERR_TYPE_MISMATCH, node->line);
    }
    symbol_t *field = symbols_find(base->record->fields, node->text, node->length);
    if (!field) {
        semantic_raise(r->s, BASIC_ERR_ELEMENT_NOT_DEFINED, node->line);
    }

    /* Indexes only for an array field, as many as it has dimensions. */
    uint32_t count = ast_list_count(node->a);
    if (field->kind == SYM_VARIABLE && (node->flags & AST_PARENS)) {
        semantic_raise(r->s, BASIC_ERR_TYPE_MISMATCH, node->line);
    }
    if (field->kind == SYM_ARRAY && count > 0 && count != field->dimensions) {
        semantic_raise(r->s, BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, node->line);
    }
    node->symbol = field;
}

/**
 * Checks that the expressions of a list name nothing but CONSTs, as the
 * bounds of a TYPE's array fields must: they are worked out whenever a
 * record is made, wherever that is.
 *
 * @param s     the analysis
 * @param list  the expressions (or RANGEs), resolved
 */
static void expect_constant(semantic_t *s, const ast_node_t *list) {
    for (const ast_node_t *n = list; n; n = n->next) {
        if (n->kind == AST_MEMBER || (n->kind == AST_NAME && n->symbol->kind != SYM_CONST)) {
            semantic_raise(s, BASIC_ERR_EXPECTED_CONSTANT, n->line);
        }
        expect_constant(s, n->a);
        expect_constant(s, n->b);
    }
}

/**
 * Resolves a TYPE where it stands: the bounds of its array fields and the
 * fields' starting values. The TYPE and its fields were entered by
 * collect_types. The values are worked out whenever a record is made,
 * wherever that is, so they see what a SUB would see: SUBs, FUNCTIONs,
 * CONSTs and DIM SHARED variables.
 *
 * @param r     the pass
 * @param node  the TYPE
 */
static void type_statement(resolver_t *r, const ast_node_t *node) {
    for (ast_node_t *decl = node->a; decl; decl = decl->next) {
        ast_walk(&r->base, decl->a);
        expect_constant(r->s, decl->a);
    }

    push(r, true, node->line);
    for (ast_node_t *decl = node->a; decl; decl = decl->next) {
        ast_walk(&r->base, decl->b);
    }
    pop(r);
}

/**
 * Resolves a statement that calls a SUB (or a FUNCTION, whose value is
 * then not used).
 *
 * @param r     the pass
 * @param node  the CALL
 */
static void resolve_call(resolver_t *r, ast_node_t *node) {
    symbol_t *sym = symbols_lookup(r->scope, node->text, node->length);
    if (!sym || (sym->kind != SYM_SUB && sym->kind != SYM_FUNCTION)) {
        semantic_raise(r->s, BASIC_ERR_SYNTAX, node->line);
    }
    if (ast_list_count(node->a) != sym->parameters) {
        semantic_raise(r->s, BASIC_ERR_ARGUMENT_COUNT_MISMATCH, node->line);
    }
    node->symbol = sym;
}

/**
 * Resolves the label of a GOTO or RESTORE: in the SUB, FUNCTION or main
 * program it is in; RESTORE may also name one of the main program's.
 *
 * @param r     the pass
 * @param node  the GOTO or RESTORE
 */
static void resolve_label(resolver_t *r, ast_node_t *node) {
    symbol_t *own = r->procedure ? r->procedure->labels : r->s->labels;
    symbol_t *sym = symbols_find(own, node->text, node->length);
    if (!sym && node->kind == AST_RESTORE) {
        sym = symbols_find(r->s->labels, node->text, node->length);
    }
    if (!sym) {
        semantic_raise(r->s, BASIC_ERR_UNDEFINED_LABEL, node->line);
    }
    node->symbol = sym;
}

/**
 * Resolves a node as the walk reaches it. Declarations are resolved here
 * whole, their parts included.
 *
 * @param v     the pass
 * @param node  the node
 * @return      false for declarations: their parts are done
 */
static bool enter(ast_visitor_t *v, ast_node_t *node) {
    resolver_t *r = (resolver_t *)v;
    switch (node->kind) {
    case AST_SUB:
    case AST_FUNCTION:
        procedure(r, node);
        return false;
    case AST_DIM:
        dim_statement(r, node);
        return false;
    case AST_REDIM:
        for (ast_node_t *decl = node->a; decl; decl = decl->next) {
            ast_walk(v, decl->a);
            if (decl->d) {
                redim_field(r, decl);
            } else {
                redim_name(r, decl);
            }
        }
        return false;
    case AST_VAR:
    case AST_CONST:
        valued_statement(r, node);
        return false;
    case AST_FOR:
        for_statement(r, node);
        return false;
    case AST_WITH:
        with_statement(r, node);
        return false;
    case AST_TYPE:
        type_statement(r, node);
        return false;
    case AST_NAME:
        resolve_name(r, node);
        return true;
    case AST_MEMBER:
        ast_walk(v, node->b);
        ast_walk(v, node->a);
        resolve_member(r, node);
        return false;
    case AST_RECORD:
        if (node->op != TOK_NONE && node->op != TOK_IDENTIFIER) {
            semantic_raise(r->s, BASIC_ERR_TYPE_MISMATCH,
                           node->line); /* TYPE<an alias of INTEGER> */
        }
        if (node->c) {
            node->symbol = (symbol_t *)semantic_record(r->s, node);
        }
        ast_walk(v, node->a);
        return false;
    case AST_CALL:
        resolve_call(r, node);
        return true;
    case AST_GOTO:
    case AST_RESTORE:
        if (node->length > 0) {
            resolve_label(r, node);
        }
        return true;
    default:
        return true;
    }
}

/**
 * Closes the scopes of procedures and FOR loops.
 *
 * @param v     the pass
 * @param node  the node
 */
static void leave(ast_visitor_t *v, const ast_node_t *node) {
    resolver_t *r = (resolver_t *)v;
    if (node->kind == AST_SUB || node->kind == AST_FUNCTION) {
        pop(r);
        r->procedure = NULL;
    } else if (node->kind == AST_FOR || node->kind == AST_WITH) {
        pop(r);
    }
}

/**
 * Opens a block's scope. A procedure's body shares the scope its
 * parameters are in.
 *
 * @param v      the pass
 * @param owner  the statement the block belongs to
 * @param list   its statements
 */
static void enter_block(ast_visitor_t *v, const ast_node_t *owner, ast_node_t *list) {
    (void)list;
    if (owner->kind != AST_SUB && owner->kind != AST_FUNCTION) {
        push((resolver_t *)v, false, owner->line);
    }
}

/**
 * Closes a block's scope.
 *
 * @param v      the pass
 * @param owner  the statement the block belongs to
 * @param list   its statements
 */
static void leave_block(ast_visitor_t *v, const ast_node_t *owner, ast_node_t *list) {
    (void)list;
    if (owner->kind != AST_SUB && owner->kind != AST_FUNCTION) {
        pop((resolver_t *)v);
    }
}

/**
 * Runs the pass.
 *
 * @param s        the analysis
 * @param program  the program's statements
 */
void resolve_symbols(semantic_t *s, ast_node_t *program) {
    resolver_t r = {
        { enter, leave, enter_block, leave_block },
        s, &s->symbols->main, NULL
    };
    ast_walk(&r.base, program);
}
