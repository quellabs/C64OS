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
 * record's TYPE, or to a member procedure (r.show): ELEMENT NOT DEFINED
 * if that has none of the name, TYPE MISMATCH if what comes before the
 * "." is no record. Of a member procedure's overloads, the first is taken
 * here; check_types chooses by the arguments.
 *
 * Inside a member procedure, THIS is its first parameter, the record it
 * was called for, and a name that no local variable or parameter hides
 * may be one of that record's fields or member procedures: x is THIS.x.
 *
 * "name = value" inside FUNCTION name, or Type.name in a member FUNCTION,
 * sets the result, as FUNCTION = value does (it becomes a RESULT); in a
 * PROPERTY's getter, only if it is not indexed (FreeBASIC's hProcSymbol),
 * else it is the setter's call. The bounds of a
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
            && (semantic_whole_number(decl->op) ? value == number_round(value) : true)) {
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
 * Declares one of the records a record's FOR loop keeps, under a name no
 * program can write.
 *
 * @param r       the pass
 * @param value   its value, resolved; NULL for a step not written
 * @param name    its name
 * @param record  its TYPE
 * @param line    the loop's line
 * @return        its DECL, the value its starting value
 */
static ast_node_t *for_record(resolver_t *r, ast_node_t *value, const char *name,
                              const symbol_t *record, uint32_t line) {
    ast_node_t *decl = ast_new(r->s->arena, AST_DECL, line);
    decl->text       = name;
    while (name[decl->length]) {
        decl->length++;
    }
    decl->op = TOK_IDENTIFIER;
    decl->b  = value;
    declare(r, decl, SYM_VARIABLE, TYPE_RECORD, record, 0);
    return decl;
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

    /* A record's loop keeps its end and step in records of its own, as
     * FreeBASIC does: DECLs that hold the values (check_types). */
    const symbol_t *var = node->a->symbol;
    if (var && var->type == TYPE_RECORD) {
        node->c = for_record(r, node->c, " END", var->record, node->line);
        node->d = for_record(r, node->d, " STEP", var->record, node->line);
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
 * Makes a node for THIS, the record a member procedure was called for.
 *
 * @param r     the pass
 * @param kind  AST_DECL for its parameter, AST_NAME for a use
 * @param line  the line it is on
 * @return      the node
 */
static ast_node_t *this_node(resolver_t *r, ast_kind_t kind, uint32_t line) {
    ast_node_t *node = ast_new(r->s->arena, kind, line);
    node->text       = "THIS";
    node->length     = 4;
    return node;
}

/**
 * Starts a SUB or FUNCTION: its scope, with its parameters, which take
 * the first slots of its frame; a member procedure's first is THIS, a
 * reference to the record it was called for.
 *
 * @param r     the pass
 * @param node  the SUB or FUNCTION
 */
static void procedure(resolver_t *r, ast_node_t *node) {
    r->procedure = node->symbol;
    r->s->within = node->symbol->owner;
    push(r, true, node->line);
    if (r->procedure->owner) {
        declare(r, this_node(r, AST_DECL, node->line), SYM_VARIABLE, TYPE_RECORD,
                r->procedure->owner, SYM_PARAMETER | SYM_BYREF);
    }

    for (ast_node_t *param = node->a; param; param = param->next) {
        bool     array = param->flags & AST_ARRAY;
        uint32_t flags = SYM_PARAMETER | (array ? SYM_DYNAMIC : 0);
        flags |= semantic_byref(param) ? SYM_BYREF : 0;
        declare_typed(r, param, array ? SYM_ARRAY : SYM_VARIABLE, flags);
    }
}

/**
 * Whether a name is declared in the procedure being resolved: a local
 * variable, a parameter or THIS, in its blocks or its own scope.
 *
 * @param r     the pass
 * @param node  the node with the name
 * @return      true if it is
 */
static bool is_local(const resolver_t *r, const ast_node_t *node) {
    for (const scope_t *scope = r->scope; scope; scope = scope->outer) {
        if (symbols_find(scope->symbols, node->text, node->length)) {
            return true;
        }
        if (scope->procedure) {
            break;
        }
    }
    return false;
}

/**
 * Finds a TYPE's member procedure by its name; for a PROPERTY, its getter
 * if it has one, as the record r.name.x reads is the getter's (check_types
 * chooses the one a use calls).
 *
 * @param methods  the TYPE's member procedures
 * @param node     the node with the name
 * @return         the member procedure, or NULL if none has the name
 */
static symbol_t *find_method(symbol_t *methods, const ast_node_t *node) {
    symbol_t *first = symbols_find(methods, node->text, node->length);
    if (!first || !(first->flags & SYM_PROPERTY)) {
        return first;
    }
    for (symbol_t *m = methods; m; m = m->next) {
        if (m->kind == SYM_FUNCTION && symbols_named(m, node->text, node->length)) {
            return m;
        }
    }
    return first;
}

/**
 * The field or member procedure a name stands for inside a member
 * procedure, when no local name hides it: x for THIS.x.
 *
 * @param r     the pass
 * @param node  the NAME or CALL
 * @return      the field or member procedure, or NULL if it is none
 */
static const symbol_t *own_member(const resolver_t *r, const ast_node_t *node) {
    const symbol_t *owner = r->procedure ? r->procedure->owner : NULL;
    if (!owner || is_local(r, node)) {
        return NULL;
    }
    const symbol_t *sym = symbols_find(owner->fields, node->text, node->length);
    return sym ? sym : find_method(owner->methods, node);
}

/**
 * Whether an assignment's target names the result of the FUNCTION being
 * resolved: its own name, or Type.name in a member FUNCTION.
 *
 * @param r       the pass
 * @param target  the target
 * @return        true if it does
 */
static bool names_result(const resolver_t *r, const ast_node_t *target) {
    const symbol_t *proc = r->procedure;
    if (!proc || proc->kind != SYM_FUNCTION || (target->flags & AST_PARENS)
        || !symbols_named(proc, target->text, target->length)
        || ((proc->flags & SYM_PROPERTY) && proc->parameters > 0)) {
        return false;
    }
    if (target->kind == AST_NAME) {
        return !is_local(r, target);
    }
    const ast_node_t *type = target->b;
    return proc->owner && target->kind == AST_MEMBER && type->kind == AST_NAME
           && !(type->flags & AST_PARENS) && symbols_named(proc->owner, type->text, type->length);
}

/**
 * Whether a name is a constructor's call, Type(arguments), which then
 * becomes the record made on the spot it is, TYPE<Type>(arguments).
 *
 * @param r     the pass
 * @param node  the NAME
 * @return      true if it was made a RECORD
 */
static bool constructor_call(resolver_t *r, ast_node_t *node) {
    /* A procedure sees the program's TYPEs, not its other names. */
    const symbol_t *sym = symbols_lookup(r->scope, node->text, node->length);
    if (!sym) {
        sym = symbols_find(r->s->symbols->main.symbols, node->text, node->length);
    }
    if (!sym || sym->kind != SYM_TYPE || !sym->constructors || !(node->flags & AST_PARENS)) {
        return false;
    }
    ast_node_t *name = ast_new(r->s->arena, AST_NAME, node->line);
    name->text       = node->text;
    name->length     = node->length;
    node->kind       = AST_RECORD;
    node->op         = TOK_IDENTIFIER;
    node->c          = name;
    return true;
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
    if (!sym || sym->kind == SYM_TYPE) {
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
 * result or TYPE<name>(...), holding a record. A PRIVATE field is
 * ILLEGAL MEMBER ACCESS outside its TYPE's member procedures; a member
 * procedure's access is checked once chosen among its overloads.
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
        field = find_method(base->record->methods, node);
    }
    if (!field) {
        semantic_raise(r->s, BASIC_ERR_ELEMENT_NOT_DEFINED, node->line);
    }
    if (!symbols_is_method(field)) {
        semantic_access(r->s, field, BASIC_ERR_ILLEGAL_MEMBER_ACCESS, node->line);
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
    r->s->within = node->symbol;
    for (ast_node_t *decl = node->a; decl; decl = decl->next) {
        ast_walk(&r->base, decl->b);
    }
    r->s->within = NULL;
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
    case AST_DECLARE:
        return false; /* its parameters are its definition's to resolve */
    case AST_ASSIGN:
        if (node->op == TOK_EQUAL && names_result(r, node->a)) {
            node->kind = AST_RESULT;
            node->a    = node->b;
            node->b    = NULL;
            r->procedure->flags |= SYM_RESULT_SET;
        }
        return true;
    case AST_RESULT:
        r->procedure->flags |= SYM_RESULT_SET;
        return true;
    case AST_NAME:
        if (own_member(r, node)) {
            node->kind = AST_MEMBER;
            node->b    = this_node(r, AST_NAME, node->line);
            return enter(v, node);
        }
        if (constructor_call(r, node)) {
            return enter(v, node);
        }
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
        if (!node->b && own_member(r, node)) {
            node->b         = ast_new(r->s->arena, AST_MEMBER, node->line);
            node->b->text   = node->text;
            node->b->length = node->length;
            node->b->b      = this_node(r, AST_NAME, node->line);
        }
        if (node->b) {
            ast_walk(v, node->a);
            ast_walk(v, node->b);
            return false;
        }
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
        r->s->within = NULL;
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
