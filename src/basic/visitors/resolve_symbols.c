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
 */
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
 * @param type   its type of value
 * @param flags  SYM_SHARED and the others
 * @return       its symbol; at READY., the one it had if declared again
 *               with the same type
 */
static symbol_t *declare(resolver_t *r, ast_node_t *decl, symbol_kind_t kind, basic_type_t type,
                         uint32_t flags) {
    bool      main     = r->scope == &r->s->symbols->main;
    symbol_t *existing = symbols_find(r->scope->symbols, decl->text, decl->length);

    /* Twice in one scope is an error, but for re-running a line at READY. */
    if (existing) {
        if (!r->s->prompt || !main || existing->kind != kind || existing->type != type) {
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
    sym->declared      = decl->op;
    sym->flags         = flags;
    give_slot(r, sym);
    decl->symbol = sym;
    return sym;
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

        /* An array starts empty: it takes no starting value. */
        bool array = decl->flags & AST_ARRAY;
        if (array && decl->b) {
            semantic_raise(r->s, BASIC_ERR_SYNTAX, decl->line);
        }
        uint32_t flags = (node->flags & AST_SHARED) ? SYM_SHARED : 0;
        flags |= ((node->flags & AST_STATIC) && r->procedure) ? SYM_STATIC : 0;
        flags |= (array && !decl->a) ? SYM_DYNAMIC : 0;

        symbol_t *sym   = declare(r, decl, array ? SYM_ARRAY : SYM_VARIABLE,
                                  semantic_keyword_type(decl->op), flags);
        sym->dimensions = ast_list_count(decl->a);
    }
}

/**
 * Resolves VAR or CONST: each value, then the name, typed by the value
 * unless CONST gives a type.
 *
 * @param r     the pass
 * @param node  the VAR or CONST
 */
static void valued_statement(resolver_t *r, const ast_node_t *node) {
    for (ast_node_t *decl = node->a; decl; decl = decl->next) {
        ast_walk(&r->base, decl->b);
        basic_type_t type = decl->op != TOK_NONE ? semantic_keyword_type(decl->op)
                                                 : check_expression(r->s, decl->b);
        declare(r, decl, node->kind == AST_CONST ? SYM_CONST : SYM_VARIABLE, type, 0);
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
        sym = declare(r, decl, SYM_ARRAY, semantic_keyword_type(decl->op), SYM_DYNAMIC);
    } else if (sym->kind != SYM_ARRAY || !(sym->flags & SYM_DYNAMIC)) {
        semantic_raise(r->s, BASIC_ERR_DUPLICATED_DEFINITION, decl->line);
    } else if (decl->op != TOK_NONE && semantic_keyword_type(decl->op) != sym->type) {
        semantic_raise(r->s, BASIC_ERR_TYPE_MISMATCH, decl->line);
    } else if (sym->dimensions != 0 && sym->dimensions != count) {
        semantic_raise(r->s, BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, decl->line);
    }
    sym->dimensions = count;
    decl->symbol    = sym;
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
        declare(r, node->a, SYM_VARIABLE, semantic_keyword_type(node->a->op), 0);
    } else {
        ast_walk(&r->base, node->a);
    }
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
        flags |= (param->flags & AST_BYREF) ? SYM_BYREF : 0;
        declare(r, param, array ? SYM_ARRAY : SYM_VARIABLE, semantic_keyword_type(param->op),
                flags);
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
            redim_name(r, decl);
        }
        return false;
    case AST_VAR:
    case AST_CONST:
        valued_statement(r, node);
        return false;
    case AST_FOR:
        for_statement(r, node);
        return false;
    case AST_NAME:
        resolve_name(r, node);
        return true;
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
    } else if (node->kind == AST_FOR) {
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
