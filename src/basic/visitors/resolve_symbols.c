/*
 * The resolve_symbols pass: declarations, scopes, and what every name
 * stands for (symbols.h). It goes through the program in order, so a name
 * must be declared above where it is used (docs/basic.md, "Declaring
 * variables"); SUBs, FUNCTIONs and labels were collected beforehand, and
 * resolve_labels resolved GOTO and RESTORE.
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
 * BASE is THIS seen as of the TYPE's base (BASE.x, BASE.show), and a
 * constructor may start with BASE(arguments), which makes the base part.
 *
 * "name = value" inside FUNCTION name, or Type.name in a member FUNCTION,
 * sets the result, as FUNCTION = value does (it becomes a RESULT); in a
 * PROPERTY's getter, only if it is not indexed (FreeBASIC's hProcSymbol),
 * else it is the setter's call. The bounds of a
 * TYPE's array fields may only name CONSTs (EXPECTED CONSTANT).
 */
#include "basic/builtins.h"
#include "basic/numeric.h"
#include "basic/interpreter/number.h"
#include "basic/visitors/visitors.h"
#include "lib/analyzer.h"
#include "lib/lib.h"

typedef struct {
    ast_visitor_t base;
    semantic_t   *s;
    scope_t      *scope;     /* the innermost scope */
    symbol_t     *procedure; /* the SUB or FUNCTION being resolved, or NULL */

    /* For fbc's error for "(" after a name that takes none (semantic_cut):
     * the statement's targets, and the error for the list of arguments
     * being resolved if one ended there, short of the ones it needs. */
    const ast_node_t  *assigned;  /* an assignment's target */
    const ast_node_t  *addressed; /* the operand of @ or PROCPTR: a SUB's or FUNCTION's name
                                     there is no call */
    const ast_node_t  *inputs;    /* INPUT's or READ's targets, a list */
    basic_error_code_t cut_short;
    bool     qualifier; /* the MEMBER about to be resolved has another after it: Type.Enum.name */
    scope_t *outside;   /* the scope a procedure is written in, while it is resolved from its
                         namespace's (SUB Space.name) */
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
    *scope         = (scope_t){ .outer = r->scope, .procedure = procedure };
    r->scope       = scope;
    r->s->scope    = scope;
}

/**
 * Closes the current scope.
 *
 * @param r  the pass
 */
static void pop(resolver_t *r) {
    r->scope    = r->scope->outer;
    r->s->scope = r->scope == &r->s->symbols->main ? NULL : r->scope;
}

/**
 * Whether a variable or array lives in the frame of the procedure being
 * resolved, not in a global slot.
 *
 * @param r      the pass
 * @param flags  the variable's SYM_* flags
 * @return       true if it does
 */
static bool in_frame(const resolver_t *r, uint32_t flags) {
    return r->procedure && !(flags & SYM_STATIC);
}

/**
 * Gives a variable or array the slot its value lives in: in the frame of
 * the procedure it belongs to, or a global one.
 *
 * @param r    the pass
 * @param sym  the symbol
 */
static void give_slot(resolver_t *r, symbol_t *sym) {
    symbols_give_slot(r->s->symbols, in_frame(r, sym->flags) ? r->procedure : NULL, sym);
}

/**
 * Lets a CONST take over the name of TRUE or FALSE, FreeBASIC's own
 * CONSTs, as fbc allows (symbSetCanRedef); any other name declared so, in
 * any scope, is a DUPLICATED DEFINITION.
 *
 * @param r     the pass
 * @param decl  the DECL that names it
 * @param kind  what it is
 * @return      TRUE's or FALSE's symbol, for the CONST to take over; NULL
 *              for a name that is neither
 */
static symbol_t *literal_name(resolver_t *r, const ast_node_t *decl, symbol_kind_t kind) {
    symbol_t *seen = symbols_lookup(r->scope, decl->text, decl->length);
    if (!seen || !(seen->flags & SYM_LITERAL)) {
        return NULL;
    }
    if (kind != SYM_CONST) {
        semantic_raise(r->s, BASIC_ERR_DUPLICATED_DEFINITION, decl->line);
        return NULL;
    }
    return r->scope == &r->s->symbols->main ? seen : NULL;
}

/**
 * Makes TRUE's or FALSE's symbol a CONST of the program's (literal_name).
 *
 * @param r       the pass
 * @param sym     the symbol
 * @param decl    the CONST's DECL
 * @param type    its type of value
 * @param record  its TYPE, for a record; else NULL
 * @param flags   SYM_SHARED and the others
 * @return        the symbol
 */
static symbol_t *take_over(resolver_t *r, symbol_t *sym, ast_node_t *decl, basic_type_t type,
                           const symbol_t *record, uint32_t flags) {
    sym->type     = type;
    sym->record   = record;
    sym->declared = pointer_declared(decl->op);
    sym->target   = pointer_target(r->s, decl);
    sym->flags    = flags | (sym->flags & SYM_SLOTTED); /* once on the globals' list */
    sym->line     = decl->line;
    sym->node     = decl;
    give_slot(r, sym);
    decl->symbol = sym;
    return sym;
}

/**
 * What declares a name, for semantic_expect_free_name.
 *
 * @param kind   what the name is
 * @param flags  its symbol's flags
 * @return       a CONST's, a parameter's, or a variable's or array's
 */
static semantic_name_t name_kind(symbol_kind_t kind, uint32_t flags) {
    if (kind == SYM_CONST) {
        return SEMANTIC_NAME_OTHER;
    }
    return (flags & SYM_PARAMETER) ? SEMANTIC_NAME_PARAMETER : SEMANTIC_NAME_DIM;
}

/**
 * Whether a name declared again at READY. has the type it had, as a line
 * run again declares it: the same kind of symbol and type, the same
 * keyword (a VAR's or CONST's from its value, as valued_statement gives
 * it), what a pointer points to, a fixed string's length, CONST and
 * BYREF. Its memory is used again only then.
 *
 * @param r         the pass
 * @param existing  the symbol it had
 * @param decl      the DECL that declares it again
 * @param kind      what it is now
 * @param type      its type of value
 * @param record    its TYPE, for a record; else NULL
 * @param flags     its flags, SYM_BYREF included
 * @return          true if the type is the same
 */
static bool same_declaration(resolver_t *r, const symbol_t *existing, const ast_node_t *decl,
                             symbol_kind_t kind, basic_type_t type, const symbol_t *record,
                             uint32_t flags) {
    if (existing->kind != kind || existing->type != type || existing->record != record
        || ((existing->flags ^ flags) & SYM_BYREF)) {
        return false;
    }

    /* A number without a type written takes its value's (VAR n = 5). */
    bool            valued   = decl->op == TOK_NONE && type == TYPE_DOUBLE && decl->b;
    token_type_t    declared = valued ? numeric_keyword(decl->b) : pointer_declared(decl->op);
    const symbol_t *target   = valued ? decl->b->target : pointer_target(r->s, decl);
    if (existing->declared != declared || !symbols_same_type(existing->target, target)) {
        return false;
    }

    /* AS CONST type, or a VAR of a CONST value; a CONST's own is apart. */
    bool readonly = kind == SYM_VARIABLE
                    && ((decl->flags & AST_READONLY)
                        || (decl->op == TOK_NONE && decl->b && semantic_readonly(decl->b)));
    if (kind == SYM_VARIABLE && readonly != !!(existing->flags & SYM_READONLY)) {
        return false;
    }
    uint32_t width = decl->op == TOK_STRING && decl->c ? fixed_length(r->s, decl) : 0;
    return existing->width == width
           && (!width
               || !((existing->flags & SYM_ZSTRING)
                    ^ (decl->flags & AST_ZSTRING ? SYM_ZSTRING : 0)));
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
 *                with the same type (same_declaration)
 */
static symbol_t *declare(resolver_t *r, ast_node_t *decl, symbol_kind_t kind, basic_type_t type,
                         const symbol_t *record, uint32_t flags) {
    bool      main     = r->scope == &r->s->symbols->main;
    symbol_t *existing = symbols_find_kind(r->scope->symbols, decl->text, decl->length, false);
    symbol_t *literal  = literal_name(r, decl, kind);
    if (existing && existing->kind == SYM_NAMESPACE) {
        existing = NULL; /* a namespace below: namespace_statement's to find */
    }
    semantic_expect_free_name(r->s, decl, name_kind(kind, flags));
    if (decl->kind == AST_DECL && (decl->flags & AST_BYREF)) {
        flags |= SYM_BYREF; /* a BYREF parameter, or a reference */
    }
    if (literal) {
        return take_over(r, literal, decl, type, record, flags);
    }

    /* Twice in one scope is an error, but for re-running a line at READY;
     * fbc says it where the second stands, a SUB or FUNCTION's further on. */
    if (existing) {
        if (!r->s->prompt || !main
            || !same_declaration(r, existing, decl, kind, type, record, flags)) {
            bool later = (existing->kind == SYM_SUB || existing->kind == SYM_FUNCTION)
                         && existing->line > decl->line;
            semantic_raise(r->s, BASIC_ERR_DUPLICATED_DEFINITION,
                           later ? existing->line : decl->line);
        }
        existing->declared = pointer_declared(decl->op);
        existing->target   = pointer_target(r->s, decl);
        existing->node     = decl;
        decl->symbol       = existing;
        return existing;
    }

    /* A variable with a global slot lives as long as the main program (at
     * READY., for good), also one in a block: the list of those slots keeps
     * it. One in a frame lives only as long as the analysis. */
    ast_arena_t *arena = main || !in_frame(r, flags) ? r->s->symbols->arena : r->s->arena;
    symbol_t    *sym   = symbols_add(arena, &r->scope->symbols, decl, kind);
    sym->type          = type;
    sym->record        = record;
    sym->declared      = pointer_declared(decl->op);
    sym->target        = pointer_target(r->s, decl);
    sym->flags         = flags;
    sym->node          = decl;
    if (decl->kind == AST_DECL && (decl->flags & AST_READONLY)) {
        sym->flags |= SYM_READONLY; /* AS CONST type */
    }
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
 * Whether two lists of dimensions have the same bounds, each known before
 * the program runs (a lower bound not written is 0).
 *
 * @param a  the RANGEs of one
 * @param b  the RANGEs of the other, as many
 * @return   true if they have
 */
static bool same_bounds(const ast_node_t *a, const ast_node_t *b) {
    for (; a && b; a = a->next, b = b->next) {
        double la = 0, lb = 0, ua, ub;
        if ((a->a && !semantic_fold(a->a, &la)) || (b->a && !semantic_fold(b->a, &lb))
            || !semantic_fold(a->b, &ua) || !semantic_fold(b->b, &ub)
            || number_round(la) != number_round(lb) || number_round(ua) != number_round(ub)) {
            return false;
        }
    }
    return true;
}

/**
 * Checks that a STATIC field's DIM Type.name has the dimensions its TYPE
 * declares: as many (WRONG NUMBER OF DIMENSIONS), sized later if they are
 * (EXPECTED VAR-LEN ARRAY), and the same bounds (ARRAY BOUNDARIES DO NOT
 * MATCH THE ORIGINAL EXTERN DECLARATION).
 *
 * @param s     the analysis
 * @param decl  the DIM's DECL
 * @param sym   the STATIC field
 */
static void expect_same_dimensions(semantic_t *s, const ast_node_t *decl, const symbol_t *sym) {
    bool array = decl->flags & AST_ARRAY;
    if (array != (sym->kind == SYM_ARRAY)) {
        semantic_raise(s, BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, decl->line);
    }
    if (!array) {
        return;
    }
    bool dynamic = !decl->a || !decl->a->b;
    if (dynamic != ((sym->flags & SYM_DYNAMIC) != 0)) {
        semantic_raise(
            s, dynamic ? BASIC_ERR_EXPECTED_VAR_LEN_ARRAY : BASIC_ERR_EXTERN_BOUNDS_MISMATCH,
            decl->line);
    }
    if (dynamic) {
        return;
    }
    if (ast_list_count(decl->a) != sym->dimensions) {
        semantic_raise(s, BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, decl->line);
    }
    if (!same_bounds(decl->a, sym->node->a)) {
        semantic_raise(s, BASIC_ERR_EXTERN_BOUNDS_MISMATCH, decl->line);
    }
}

/**
 * The EXTERN variable a DIM, STATIC, VAR or REDIM defines: one its name
 * declared by EXTERN in the scope, where the statement stands in the
 * program itself or in a namespace, outside any block or procedure, as
 * fbc defines one only there (hAddVar); elsewhere the name declares a
 * variable of its own.
 *
 * @param r     the pass
 * @param decl  the statement's DECL
 * @return      the EXTERN's variable, or NULL
 */
static symbol_t *external(const resolver_t *r, const ast_node_t *decl) {
    if (r->procedure || (r->scope != &r->s->symbols->main && !r->scope->space)) {
        return NULL;
    }
    symbol_t *sym = symbols_find_kind(r->scope->symbols, decl->text, decl->length, false);
    return sym && (sym->flags & SYM_EXTERN) ? sym : NULL;
}

/**
 * Checks that what defines an EXTERN variable, or an EXTERN of it again,
 * gives it its type, as fbc does: another keyword, a STRING * n for a
 * STRING, or CONST on one only, is DUPLICATED DEFINITION; another TYPE,
 * BYREF on one only or another n is TYPE MISMATCH (hCheckExternVar).
 *
 * @param s       the analysis
 * @param typed   the DECL, or one with a VAR's type
 * @param record  its TYPE, for a record
 * @param sym     the EXTERN's variable
 */
static void expect_extern_type(semantic_t *s, const ast_node_t *typed, const symbol_t *record,
                               const symbol_t *sym) {
    const ast_node_t *was   = sym->node;
    bool              fixed = typed->op == TOK_STRING && typed->c;
    if (typed->op != was->op || fixed != (was->op == TOK_STRING && was->c)
        || ((typed->flags ^ was->flags) & (AST_READONLY | AST_ZSTRING))) {
        semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, typed->line);
    }

    double n = 0, m = 0;
    bool   lengths = !fixed || (semantic_fold(typed->c, &n) && semantic_fold(was->c, &m));
    if (record != sym->record || ((typed->flags ^ was->flags) & AST_BYREF) || !lengths
        || number_round(n) != number_round(m)) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, typed->line);
    }
}

/**
 * Checks that what defines an EXTERN variable, or an EXTERN of it again,
 * gives it its dimensions, in fbc's order (hCheckExternVar): sized later
 * on both or neither (EXPECTED VAR-LEN ARRAY), as many where both give
 * them (WRONG NUMBER OF DIMENSIONS), the same bounds (ARRAY BOUNDARIES DO
 * NOT MATCH THE ORIGINAL EXTERN DECLARATION).
 *
 * @param s        the analysis
 * @param decl     the DECL
 * @param dynamic  true if it declares an array sized later (a REDIM's)
 * @param sym      the EXTERN's variable
 */
static void expect_extern_dimensions(semantic_t *s, const ast_node_t *decl, bool dynamic,
                                     const symbol_t *sym) {
    const ast_node_t *was = sym->node;
    if (dynamic != ((sym->flags & SYM_DYNAMIC) != 0)) {
        semantic_raise(s, BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, decl->line);
    }
    bool     array = decl->flags & AST_ARRAY;
    uint32_t count = ast_list_count(decl->a), had = ast_list_count(was->a);
    if (array != (sym->kind == SYM_ARRAY) || (count && had && count != had)) {
        semantic_raise(s, BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, decl->line);
    }
    if (array && !dynamic && !same_bounds(decl->a, was->a)) {
        semantic_raise(s, BASIC_ERR_EXTERN_BOUNDS_MISMATCH, decl->line);
    }
}

/**
 * Makes an EXTERN variable defined by a statement of its name: SHARED, as
 * fbc makes it, and, for a DIM, STATIC or VAR, made as the program starts
 * as a DIM SHARED's is (its starting value known by then: check_types).
 *
 * @param node  the DIM, VAR or REDIM
 * @param decl  its DECL that defines it
 * @param sym   the EXTERN's variable
 */
static void define_extern(ast_node_t *node, ast_node_t *decl, symbol_t *sym) {
    sym->flags   = (sym->flags & ~SYM_EXTERN) | SYM_SHARED;
    decl->symbol = sym;
    if (node->kind != AST_REDIM) {
        sym->node   = decl;
        node->flags = (node->flags & ~AST_STATIC) | AST_SHARED;
    }
}

/**
 * Resolves a name of EXTERN: declares its variable, SHARED, which a DIM,
 * STATIC, VAR or REDIM further on defines (external). One declared by
 * EXTERN already may be declared so again, with its type and dimensions.
 *
 * @param r     the pass
 * @param decl  the DECL
 */
static void extern_name(resolver_t *r, ast_node_t *decl) {
    bool      array   = decl->flags & AST_ARRAY;
    bool      dynamic = array && (!decl->a || !decl->a->b);
    symbol_t *sym     = symbols_find_kind(r->scope->symbols, decl->text, decl->length, false);
    if (sym && (sym->flags & SYM_EXTERN)) {
        expect_extern_type(r->s, decl, semantic_record(r->s, decl), sym);
        expect_extern_dimensions(r->s, decl, dynamic, sym);
        decl->symbol = sym;
        return;
    }
    uint32_t flags  = SYM_SHARED | SYM_EXTERN | (dynamic ? SYM_DYNAMIC : 0);
    sym             = declare_typed(r, decl, array ? SYM_ARRAY : SYM_VARIABLE, flags);
    sym->dimensions = ast_list_count(decl->a);
}

/**
 * Declares a name of a DIM or STATIC, or defines the EXTERN variable of
 * its name (external), which must then have its type and dimensions.
 *
 * @param r      the pass
 * @param node   the DIM
 * @param decl   the DECL
 * @param flags  its symbol's flags, for a new one
 * @return       its symbol
 */
static symbol_t *dim_symbol(resolver_t *r, ast_node_t *node, ast_node_t *decl, uint32_t flags) {
    symbol_t *sym = external(r, decl);
    if (!sym) {
        return declare_typed(r, decl, (decl->flags & AST_ARRAY) ? SYM_ARRAY : SYM_VARIABLE, flags);
    }
    expect_extern_type(r->s, decl, semantic_record(r->s, decl), sym);
    expect_extern_dimensions(r->s, decl, (flags & SYM_DYNAMIC) != 0, sym);
    define_extern(node, decl, sym);
    return sym;
}

/**
 * The basic type a type as written ends in, behind its pointers: a TYPE
 * and a procedure count as one kind each, as fbc's data types do.
 *
 * @param typed  the DECL or POINTEE
 * @param depth  receives how many pointers lead to it
 * @return       the type's keyword, TOK_IDENTIFIER for a TYPE, TOK_FUNCTION
 *               for a procedure
 */
static token_type_t data_type(const ast_node_t *typed, int *depth) {
    *depth = 0;
    while (typed->op == TOK_PTR && typed->c) {
        (*depth)++;
        typed = typed->c;
    }
    return typed->op == TOK_SUB ? TOK_FUNCTION : typed->op;
}

/**
 * Whether two types as written have the same data type as fbc sees it:
 * the same basic type behind as many pointers.
 *
 * @param a  the one DECL
 * @param b  the other
 * @return   true if they have
 */
static bool same_data_type(const ast_node_t *a, const ast_node_t *b) {
    int depth_a, depth_b;
    return data_type(a, &depth_a) == data_type(b, &depth_b) && depth_a == depth_b;
}

/**
 * Resolves DIM Type.name, which defines a TYPE's STATIC field: only in the
 * main program outside any block (DECLARATION OUTSIDE THE ORIGINAL
 * NAMESPACE in a member procedure, else DUPLICATED DEFINITION, as fbc
 * says), once (... NAMESPACE OR CLASS), with its type (... NAMESPACE for
 * another basic type or pointer depth, TYPE MISMATCH for another TYPE or
 * procedure behind them) and dimensions. Anything but a STATIC field is DEFAULT TYPES ..., as fbc
 * reads the "." then.
 *
 * @param r     the pass
 * @param decl  the DECL, the TYPE's NAME in d
 */
static void define_static(resolver_t *r, ast_node_t *decl) {
    if (r->procedure && r->procedure->owner) {
        semantic_raise(r->s, BASIC_ERR_DECLARATION_OUTSIDE_NAMESPACE, decl->line);
    }
    if (r->scope != &r->s->symbols->main && !r->scope->space) {
        semantic_raise(r->s, BASIC_ERR_DUPLICATED_DEFINITION, decl->line);
    }
    const symbol_t *type = semantic_type(r->s, decl->d);
    symbol_t       *sym  = type ? symbols_find(type->statics, decl->text, decl->length) : NULL;
    if (!sym || sym->kind == SYM_CONST) {
        semantic_raise(r->s, BASIC_ERR_DEFAULT_TYPES, decl->line);
    }
    if (sym->flags & SYM_DEFINED) {
        semantic_raise(r->s, BASIC_ERR_DECLARATION_OUTSIDE_CLASS, decl->line);
    }
    /* fbc looks the field up by its basic type and pointer depth, then
     * wants the same TYPE or procedure behind them (hCheckExternVar). */
    if (!same_data_type(decl, sym->node)) {
        semantic_raise(r->s, BASIC_ERR_DECLARATION_OUTSIDE_NAMESPACE, decl->line);
    }
    if (semantic_record(r->s, decl) != sym->record || !pointer_same(r->s, decl, sym->node)) {
        semantic_raise(r->s, BASIC_ERR_TYPE_MISMATCH, decl->line);
    }
    expect_same_dimensions(r->s, decl, sym);
    sym->flags |= SYM_DEFINED;
    decl->symbol = sym;
}

static void resolve_typeof(resolver_t *r, ast_node_t *typed);
static void resolve_result(resolver_t *r, ast_node_t *node);
static void retype(resolver_t *r, symbol_t *sym, const ast_node_t *node);
static void parameter_defaults(resolver_t *r, const ast_node_t *node, const symbol_t *owner);
static void resolve_length(resolver_t *r, ast_node_t *typed);

/**
 * Resolves a procedure pointer's type, where a type written with PTR is
 * one (or points to one): its parameters' types and values, its result's
 * type, as a procedure's are where it is declared (parameter_defaults).
 *
 * @param r      the pass
 * @param typed  the node with the type, of TOK_PTR
 */
static void procedure_type(resolver_t *r, const ast_node_t *typed) {
    const ast_node_t *pointee = typed->c;
    while (pointee && pointee->op == TOK_PTR) {
        pointee = pointee->c;
    }
    if (pointee && pointee->body && (pointee->op == TOK_SUB || pointee->op == TOK_FUNCTION)) {
        parameter_defaults(r, pointee->body, NULL);
        resolve_length(r, pointee->body);
    }
}

/**
 * Resolves a TYPEOF in what a type written with PTR points to, TYPEOF(n)
 * PTR, at any depth: the type it stands for, before the pointer's target
 * is made of it (pointer_target).
 *
 * @param r      the pass
 * @param typed  the node with the type, of TOK_PTR
 */
static void pointee_typeof(resolver_t *r, const ast_node_t *typed) {
    for (ast_node_t *pointee = typed->c; pointee; pointee = pointee->c) {
        if (pointee->op == TOK_TYPEOF) {
            resolve_typeof(r, pointee);
            pointee->symbol = NULL; /* made again, of the type now known */
        }
        if (pointee->op != TOK_PTR) {
            return;
        }
    }
}

/**
 * Resolves the length of a STRING * n or ZSTRING * n, where a type has
 * one: the CONSTs it may name; and the size of an INTEGER<n> the parser
 * left to it (a BITS), which makes the type BYTE ... LONGINT (EXPECTED
 * CONSTANT if not known before the program runs, INVALID SIZE if of no
 * type).
 *
 * @param r      the pass
 * @param typed  the DECL, CONVERT or other node with the type
 */
static void resolve_length(resolver_t *r, ast_node_t *typed) {
    if (typed->op == TOK_TYPEOF) {
        resolve_typeof(r, typed);
    }
    if (typed->op == TOK_PTR) {
        pointee_typeof(r, typed);
        procedure_type(r, typed);
    }
    if (typed->op == TOK_STRING && typed->c) {
        ast_walk(&r->base, typed->c);
    }
    if (!typed->c || typed->c->kind != AST_BITS) {
        return;
    }

    double value;
    ast_walk(&r->base, typed->c->a);
    if (!semantic_fold(typed->c->a, &value)) {
        semantic_raise(r->s, BASIC_ERR_EXPECTED_CONSTANT, typed->c->line);
    }
    token_type_t sized = numeric_sized(value, typed->op == TOK_UINTEGER);
    if (sized == TOK_NONE) {
        semantic_raise(r->s, BASIC_ERR_INVALID_SIZE, typed->c->line);
    }
    typed->op = sized;
    typed->c  = NULL;
}

/**
 * Checks a DIM, STATIC or VAR in a namespace, whose variables are made
 * before the program starts, as fbc makes them (in its data, not by code):
 * SHARED, seen in procedures, and STATIC, so a starting value must be
 * known by then (check_types). An array sized as the program runs needs
 * code, ILLEGAL INSIDE A NAMESPACE BLOCK, as fbc says.
 *
 * @param r     the pass
 * @param node  the DIM or VAR
 */
static void namespace_dim(resolver_t *r, ast_node_t *node) {
    if (!r->scope->space) {
        return;
    }
    for (const ast_node_t *decl = node->a; decl; decl = decl->next) {
        if (decl->a && decl->a->b && !semantic_known_bounds(decl->a)) {
            semantic_raise(r->s, BASIC_ERR_ILLEGAL_INSIDE_NAMESPACE, decl->line);
        }
    }
    node->flags |= AST_SHARED | AST_STATIC;
}

/**
 * Resolves DIM and STATIC: each name's bounds and starting value, then
 * the name itself, so that a starting value cannot name it (VARIABLE NOT
 * DECLARED; fbc reads the variable before it has a value, a bug not
 * copied). One declared AS CONST type must have a starting value
 * (EXPECTED INITIALIZER), and a reference what it refers to (REFERENCE
 * NOT INITIALIZED), as nothing may give them one later.
 *
 * @param r     the pass
 * @param node  the DIM
 */
static void dim_statement(resolver_t *r, ast_node_t *node) {
    namespace_dim(r, node);
    for (ast_node_t *decl = node->a; decl; decl = decl->next) {
        ast_walk(&r->base, decl->a);
        ast_walk(&r->base, decl->b);
        resolve_length(r, decl);
        if (decl->d) {
            define_static(r, decl);
            continue;
        }
        if (node->flags & AST_EXTERN) {
            extern_name(r, decl);
            continue;
        }
        bool byref = decl->flags & AST_BYREF;
        if ((decl->flags & AST_READONLY) && !decl->b && !byref) {
            semantic_raise(r->s, BASIC_ERR_EXPECTED_INITIALIZER, decl->line);
        }

        bool     array = decl->flags & AST_ARRAY;
        uint32_t flags = (node->flags & AST_SHARED) ? SYM_SHARED : 0;
        flags |= ((node->flags & AST_STATIC) && r->procedure) ? SYM_STATIC : 0;
        flags |= ((node->flags & AST_STATIC) && !r->procedure) ? SYM_MAIN_STATIC : 0;
        flags = r->scope->space ? SYM_SHARED : flags; /* a namespace's (namespace_dim) */
        flags |= (array && (!decl->a || !decl->a->b)) ? SYM_DYNAMIC : 0;

        symbol_t *sym   = dim_symbol(r, node, decl, flags);
        sym->dimensions = ast_list_count(decl->a);
        if (sym->node == decl) {
            fixed_declare_early(r->s, decl, sym);
        }

        /* A reference always refers to something, as fbc checks once it
         * has declared it. */
        if (byref && !decl->b) {
            semantic_raise(r->s, BASIC_ERR_REFERENCE_NOT_INITIALIZED, decl->line);
        }
    }
}

/**
 * The type of a VAR's or CONST's value, resolved: the one CONST gives, else
 * the value's. A VAR may hold a record; a CONST may not (TYPE MISMATCH).
 *
 * @param r         the pass
 * @param decl      the DECL, its value resolved
 * @param constant  true for a CONST
 * @return          the type
 */
static basic_type_t valued_type(resolver_t *r, const ast_node_t *decl, bool constant) {
    basic_type_t type =
        decl->op != TOK_NONE ? semantic_keyword_type(decl->op) : check_expression(r->s, decl->b);
    if (type == TYPE_RECORD && constant) {
        semantic_raise(r->s, BASIC_ERR_TYPE_MISMATCH, decl->line);
    }
    return type;
}

/**
 * Makes a VAR define the EXTERN variable of its name, which must have the
 * type the VAR's value gives (expect_extern_type).
 *
 * @param r     the pass
 * @param node  the VAR
 * @param decl  its DECL, its value resolved
 * @param sym   the EXTERN's variable
 */
static void var_defines_extern(resolver_t *r, ast_node_t *node, ast_node_t *decl, symbol_t *sym) {
    basic_type_t type  = decl->b->type;
    ast_node_t   shape = { .line = decl->line, .flags = decl->flags & AST_BYREF };
    shape.op           = type == TYPE_DOUBLE   ? numeric_keyword(decl->b)
                         : type == TYPE_STRING ? TOK_STRING
                                               : TOK_IDENTIFIER;
    shape.flags |= semantic_readonly(decl->b) ? AST_READONLY : 0;
    expect_extern_type(r->s, &shape, type == TYPE_RECORD ? decl->b->symbol->record : NULL, sym);
    expect_extern_dimensions(r->s, decl, false, sym);
    define_extern(node, decl, sym);
}

/**
 * Resolves VAR or CONST: each value, then the name, typed by the value
 * unless CONST gives a type. A VAR may hold a record; a CONST may not.
 *
 * @param r     the pass
 * @param node  the VAR or CONST
 */
static void valued_statement(resolver_t *r, ast_node_t *node) {
    if (node->kind == AST_VAR) {
        namespace_dim(r, node);
    }
    for (ast_node_t *decl = node->a; decl; decl = decl->next) {
        ast_walk(&r->base, decl->b);
        if (decl->op == TOK_TYPEOF) {
            resolve_typeof(r, decl); /* CONST k AS TYPEOF(...) */
        }
        basic_type_t    type   = valued_type(r, decl, node->kind == AST_CONST);
        const symbol_t *record = type == TYPE_RECORD ? decl->b->symbol->record : NULL;
        uint32_t        flags  = (node->flags & AST_STATIC) && r->procedure ? SYM_STATIC : 0;
        flags |= r->scope->space && node->kind == AST_VAR ? SYM_SHARED : 0;
        flags |= (node->flags & AST_SHARED) ? SYM_SHARED : 0; /* VAR SHARED */
        symbol_t *sym = node->kind == AST_VAR ? external(r, decl) : NULL;
        if (sym) {
            var_defines_extern(r, node, decl, sym);
        } else {
            sym = declare(r, decl, node->kind == AST_CONST ? SYM_CONST : SYM_VARIABLE, type, record,
                          flags);
        }

        /* A number without a type written is of its value's type, as in
         * fbc: VAR n = 5 is an INTEGER. A VAR of a CONST value is CONST
         * too, as the type it takes is the value's whole type. */
        if (type == TYPE_DOUBLE && decl->op == TOK_NONE) {
            sym->declared = numeric_keyword(decl->b);
            sym->target   = decl->b->target; /* VAR p = @x: a pointer too */
        }
        const symbol_t *of = node->kind == AST_VAR ? enum_of(decl->b) : NULL;
        if (of) {
            decl->op = TOK_INTEGER; /* of the value's ENUM, as fbc's VAR is */
            decl->c  = of->node->c;
        }
        if (node->kind == AST_VAR && semantic_readonly(decl->b)) {
            sym->flags |= SYM_READONLY;
        }
        if (node->kind == AST_CONST) {
            semantic_fold_constant(sym, decl);
        }
    }
}

/**
 * Whether a REDIM's type is its array's, as fbc requires (DUPLICATED
 * DEFINITION else): the same keyword (INTEGER and LONGINT differ) or
 * TYPE, and for a string the same kind, a STRING, a STRING * n or a
 * ZSTRING * n, whatever n (the array keeps its own).
 *
 * @param r     the pass
 * @param decl  the REDIM's DECL, with a type
 * @param sym   the array
 * @return      true if it is
 */
static bool same_type(resolver_t *r, const ast_node_t *decl, const symbol_t *sym) {
    const ast_node_t *was       = sym->node;
    bool              fixed     = decl->op == TOK_STRING && decl->c;
    bool              was_fixed = was->op == TOK_STRING && was->c;
    return decl->op == was->op && semantic_record(r->s, decl) == sym->record && fixed == was_fixed
           && (decl->flags & AST_ZSTRING) == (was->flags & AST_ZSTRING);
}

/**
 * Whether REDIM may size an array again: one sized later (DIM a(), a
 * REDIM's, an array parameter) or one DIM sized with bounds known only as
 * it runs, which FreeBASIC makes dynamic too.
 *
 * @param sym  the array
 * @return     true if it may
 */
static bool resizable(const symbol_t *sym) {
    if (sym->flags & SYM_DYNAMIC) {
        return true;
    }
    return sym->node && sym->node->kind == AST_DECL && !sym->node->d
           && !semantic_known_bounds(sym->node->a);
}

/**
 * Checks the array a REDIM names, as fbc's hVarDecl does: without a type
 * it must be an array REDIM may size again (EXPECTED VAR-LEN ARRAY), and
 * a name that is no array or no variable seen here is DEFAULT TYPES, as
 * it would declare one of the default type; with a type, anything else
 * of its name is DUPLICATED DEFINITION, as is another type.
 *
 * @param r     the pass
 * @param decl  the DECL
 * @param sym   what its name names, or NULL
 */
static void expect_resizable(resolver_t *r, const ast_node_t *decl, const symbol_t *sym) {
    bool typed = decl->op != TOK_NONE;
    if (!typed && (!sym || sym->kind != SYM_ARRAY)) {
        semantic_raise(r->s, BASIC_ERR_DEFAULT_TYPES, decl->line);
    }
    if (!sym) {
        return;
    }
    if (sym->kind != SYM_ARRAY || !resizable(sym)) {
        semantic_raise(r->s,
                       typed ? BASIC_ERR_DUPLICATED_DEFINITION : BASIC_ERR_EXPECTED_VAR_LEN_ARRAY,
                       decl->line);
    }
    if (typed && !same_type(r, decl, sym)) {
        semantic_raise(r->s, BASIC_ERR_DUPLICATED_DEFINITION, decl->line);
    }
}

/**
 * Resolves one name of a REDIM: an existing array sized later (names()),
 * or a new one if REDIM gives its type, as FreeBASIC allows: SHARED
 * after REDIM SHARED, which procedures see; STATIC in a procedure written
 * ... STATIC.
 *
 * @param r      the pass
 * @param decl   the DECL
 * @param flags  the REDIM's: AST_SHARED, AST_STATIC
 */
static void redim_name(resolver_t *r, ast_node_t *decl, uint32_t flags) {
    uint32_t  count = ast_list_count(decl->a);
    symbol_t *sym   = symbols_lookup(r->scope, decl->text, decl->length);
    if (count == 0) {
        semantic_raise(r->s, BASIC_ERR_SYNTAX, decl->line);
    }
    symbol_t *ext = external(r, decl);
    if (ext && decl->op != TOK_NONE) {
        expect_extern_type(r->s, decl, semantic_record(r->s, decl), ext);
    }
    if (ext) {
        expect_extern_dimensions(r->s, decl, true, ext); /* a REDIM defines it */
        ext->flags = (ext->flags & ~SYM_EXTERN) | SYM_SHARED;
    }
    expect_resizable(r, decl, sym);

    /* A new array, or an existing one sized again, with the same number
     * of dimensions as before. */
    if (!sym) {
        if (decl->flags & AST_READONLY) {
            semantic_raise(r->s, BASIC_ERR_EXPECTED_INITIALIZER, decl->line); /* never filled */
        }
        bool kept = (flags & AST_STATIC) && r->procedure;
        sym       = declare_typed(r, decl, SYM_ARRAY,
                                  SYM_DYNAMIC | ((flags & AST_SHARED) ? SYM_SHARED : 0)
                                      | (kept ? SYM_STATIC : 0));
    } else if (sym->dimensions != 0 && sym->dimensions != count) {
        semantic_raise(r->s, BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, decl->line);
    }
    sym->dimensions = count;
    decl->symbol    = sym;
}

/**
 * Resolves a REDIM of a record's array field, "REDIM r.list(5)": a field
 * sized later (ANY) of a variable's, an element's or a field's record; or
 * of a namespace's array, "REDIM Space.list(5)", which is then sized as
 * any other.
 *
 * @param r     the pass
 * @param decl  the DECL, its MEMBER in d
 */
static void redim_field(resolver_t *r, ast_node_t *decl) {
    ast_walk(&r->base, decl->d);
    symbol_t *field = decl->d->symbol;
    if (field->kind != SYM_ARRAY || !(field->flags & SYM_DYNAMIC)) {
        semantic_raise(r->s, BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, decl->line); /* fbc's hVarDecl */
    }
    if (!symbols_is_place(decl->d)) {
        semantic_raise(r->s, BASIC_ERR_SYNTAX, decl->line);
    }
    if (decl->op != TOK_NONE
        && (semantic_keyword_type(decl->op) != field->type
            || semantic_record(r->s, decl) != field->record)) {
        semantic_raise(r->s, BASIC_ERR_TYPE_MISMATCH, decl->line);
    }
    uint32_t count = ast_list_count(decl->a);
    if (field->dimensions != 0 && count != field->dimensions) {
        semantic_raise(r->s, BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, decl->line);
    }
    field->dimensions = count; /* a STATIC field names() takes them now */
    decl->symbol      = field;
    if (decl->d->kind == AST_NAME) {
        decl->d = NULL; /* a namespace's array, REDIM Space.name: no field */
    }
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
 * Checks that a FOR loop's counter may change, as fbc does: one it
 * declares AS CONST type CANNOT MODIFY A CONSTANT; a CONST variable it
 * counts with, or a reference (a BYREF parameter too), is no scalar
 * counter (EXPECTED SCALAR COUNTER).
 *
 * @param r        the pass
 * @param counter  the counter, a DECL or NAME, resolved
 */
static void expect_changing_counter(resolver_t *r, const ast_node_t *counter) {
    if (counter->kind == AST_DECL && (counter->flags & AST_READONLY)) {
        semantic_raise(r->s, BASIC_ERR_CANNOT_MODIFY_CONSTANT, counter->line);
    }
    if (counter->kind != AST_NAME || !counter->symbol) {
        return;
    }
    if (semantic_readonly(counter) || (counter->symbol->flags & SYM_BYREF)) {
        semantic_raise(r->s, BASIC_ERR_EXPECTED_SCALAR_COUNTER, counter->line);
    }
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
    expect_changing_counter(r, node->a);
    if (node->a->kind == AST_MEMBER) {
        semantic_raise(r->s, BASIC_ERR_EXPECTED_SCALAR_COUNTER, node->a->line); /* a field */
        return;
    }
    if (node->a->symbol && node->a->symbol->kind == SYM_CONST) {
        semantic_raise(r->s, BASIC_ERR_VARIABLE_NOT_DECLARED, node->a->line); /* FOR c, FOR true */
        return;
    }

    /* A record's loop keeps its end and step in records of its own, as
     * FreeBASIC does: DECLs that hold the values (check_types). */
    const symbol_t *var = node->a->symbol;
    if (var && var->type == TYPE_RECORD) {
        node->c = for_record(r, node->c, " END", var->record, node->line);
        node->d = for_record(r, node->d, " STEP", var->record, node->line);
    }
}

static void operated_record(resolver_t *r, ast_node_t *base, bool dot);

/**
 * Starts a WITH block: its record, then a scope of its own with the
 * block's variable for the record. That has no name: ".field" in the block
 * is a field of it (rule_with_record), of the innermost WITH's. It is
 * CONST if the record is.
 *
 * @param r     the pass
 * @param node  the WITH
 */
static void with_statement(resolver_t *r, ast_node_t *node) {
    ast_walk(&r->base, node->a);
    operated_record(r, node->a, false); /* WITH a + b */
    semantic_expect_typed(r->s, node->a);
    const symbol_t *sym = node->a->symbol;
    if (!sym || !sym->record) {
        semantic_raise(r->s, BASIC_ERR_INVALID_DATA_TYPES, node->line); /* WITH n, as fbc */
    }
    push(r, false, node->line);
    declare(r, node, SYM_VARIABLE, TYPE_RECORD, sym->record,
            semantic_readonly(node->a) ? SYM_READONLY : 0); /* WITH a CONST record */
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
 * Whether the procedure being resolved has THIS: a member procedure that
 * is not STATIC.
 *
 * @param r  the pass
 * @return   true if it has
 */
static bool has_this(const resolver_t *r) {
    return r->procedure && r->procedure->owner && !(r->procedure->flags & SYM_STATIC_MEMBER);
}

static ast_node_t *type_node(resolver_t *r, uint32_t line);

/**
 * Makes a node for the record a member is used on when only its name is
 * written: THIS in a member procedure, else (a STATIC one, or the TYPE's
 * body) the TYPE's name, as Type.name would be written.
 *
 * @param r     the pass
 * @param line  the line it is on
 * @return      the NAME
 */
static ast_node_t *owner_node(resolver_t *r, uint32_t line) {
    if (has_this(r)) {
        return this_node(r, AST_NAME, line);
    }
    return type_node(r, line);
}

/**
 * Makes a node of the name of the TYPE whose member procedure or body is
 * being resolved, as Type.name would be written.
 *
 * @param r     the pass
 * @param line  the line it is on
 * @return      the NAME
 */
static ast_node_t *type_node(resolver_t *r, uint32_t line) {
    const symbol_t *type = r->s->within;
    ast_node_t     *node = ast_new(r->s->arena, AST_NAME, line);
    node->text           = type->name;
    node->length         = type->length;
    node->symbol         = (symbol_t *)type;
    return node;
}

/**
 * Whether an expression uses a variable or array of the main program's
 * own, not SHARED: one local to the main program, as fbc sees it.
 *
 * @param node  the expression, resolved
 * @return      true if it does
 */
static bool uses_local(const ast_node_t *node) {
    for (; node; node = node->next) {
        const symbol_t *sym = node->kind == AST_NAME ? node->symbol : NULL;
        if (sym && (sym->kind == SYM_VARIABLE || sym->kind == SYM_ARRAY)
            && !(sym->flags & (SYM_SHARED | SYM_STATIC_MEMBER))) {
            return true;
        }
        if (uses_local(node->a) || uses_local(node->b) || uses_local(node->c)
            || uses_local(node->d)) {
            return true;
        }
    }
    return false;
}

/**
 * Resolves the types of a procedure's parameters, and the values they
 * pass when a call leaves them out, where the procedure is declared, as
 * fbc does: outside it, so they see none of its parameters (SUB f(a AS
 * INTEGER, b AS TYPEOF(a)) is VARIABLE NOT DECLARED), and of a member
 * procedure's TYPE only the STATIC fields and CONSTs (a field is ONLY
 * STATIC MEMBERS CAN BE ACCESSED ...). In a value, a variable of the main
 * program's own is LOCAL SYMBOLS CAN'T BE REFERENCED, as fbc says: a call
 * may be anywhere, so only SHARED ones may be used.
 *
 * @param r      the pass
 * @param node   the SUB, FUNCTION or DECLARE
 * @param owner  a member procedure's TYPE; else NULL
 */
static void parameter_defaults(resolver_t *r, const ast_node_t *node, const symbol_t *owner) {
    symbol_t       *procedure = r->procedure;
    const symbol_t *within    = r->s->within;
    r->procedure              = NULL;
    r->s->within              = owner;
    for (ast_node_t *param = node->a; param; param = param->next) {
        resolve_length(r, param);
        ast_walk(&r->base, param->b);
        if (uses_local(param->b)) {
            semantic_raise(r->s, BASIC_ERR_LOCAL_REFERENCED, param->line);
        }
    }
    r->procedure = procedure;
    r->s->within = within;
}

/**
 * Starts a SUB or FUNCTION: its scope, with its parameters, which take
 * the first slots of its frame; a member procedure's first is THIS, a
 * reference to the record it was called for, unless it is STATIC (CONST
 * in a CONST member procedure). A namespace's procedure, or its TYPE's,
 * has its scope inside the namespace's, wherever it is written.
 *
 * @param r     the pass
 * @param node  the SUB or FUNCTION
 */
static void procedure(resolver_t *r, ast_node_t *node) {
    const symbol_t *owner = node->symbol->owner;
    scope_t        *home  = owner ? owner->home : node->symbol->home;
    r->outside            = r->scope;
    if (home) {
        r->scope    = home; /* SUB Space.name sees the namespace's members */
        r->s->scope = home;
    }
    parameter_defaults(r, node, node->symbol->owner);
    collect_late_signature(r->s, node); /* may give it its DECLARE's symbol */
    resolve_result(r, node);
    r->procedure = node->symbol;
    r->s->within = node->symbol->owner;
    push(r, true, node->line);
    if (has_this(r)) {
        uint32_t readonly = (r->procedure->flags & SYM_CONST_SELF) ? SYM_READONLY : 0;
        declare(r, this_node(r, AST_DECL, node->line), SYM_VARIABLE, TYPE_RECORD,
                r->procedure->owner, SYM_PARAMETER | SYM_BYREF | readonly);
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
 * Finds what an ENUM inside a TYPE gives the TYPE of a name: the ENUM
 * itself, or else an element of the first not written EXPLICIT that has
 * one of the name, as fbc looks in the TYPE's imports in order.
 *
 * @param type  the TYPE
 * @param node  the node with the name
 * @return      the ENUM or element, or NULL if none has the name
 */
static symbol_t *inner_member(const symbol_t *type, const ast_node_t *node) {
    symbol_t *inner = semantic_inner_enum(type, node);
    if (inner) {
        return inner;
    }
    for (const symbol_t *e = type->enums; e; e = e->next) {
        symbol_t *element = symbols_find(e->statics, node->text, node->length);
        if (element && !(e->node->flags & AST_EXPLICIT)) {
            return element;
        }
    }
    return NULL;
}

/**
 * Finds a member of a TYPE by its name: a field, STATIC field, CONST or
 * member procedure of its own, else one of its ENUMs or their elements
 * (inner_member), else of its base, and so on; the nearest
 * TYPE that has one of the name has it (a field of a TYPE hides a member
 * procedure of its base, and the other way round).
 *
 * @param type  the TYPE
 * @param node  the node with the name
 * @return      the member, or NULL if none has the name
 */
static symbol_t *find_member(const symbol_t *type, const ast_node_t *node) {
    for (const symbol_t *t = type; t; t = t->base) {
        symbol_t *sym = symbols_find(t->fields, node->text, node->length);
        if (!sym) {
            sym = symbols_find(t->statics, node->text, node->length);
        }
        if (!sym) {
            sym = find_method(t->methods, node);
        }
        if (!sym) {
            sym = inner_member(t, node);
        }
        if (sym) {
            return sym;
        }
    }
    return NULL;
}

/**
 * Whether a member's name is CONSTRUCTOR or DESTRUCTOR, which a record's
 * TYPE has when it has one, its own or of FreeBASIC's making, though it
 * is no member found by name (find_member).
 *
 * @param type  the TYPE
 * @param node  the node with the name
 * @return      TOK_CONSTRUCTOR or TOK_DESTRUCTOR if it has the one named;
 *              else TOK_NONE
 */
static token_type_t special_member(const symbol_t *type, const ast_node_t *node) {
    token_type_t which = token_keyword(node->text, node->length);
    if (which == TOK_CONSTRUCTOR && semantic_initialized(type)) {
        return which;
    }
    return which == TOK_DESTRUCTOR && semantic_destructed(type) ? which : TOK_NONE;
}

/**
 * The field, STATIC field, CONST or member procedure a name stands for
 * inside a member procedure, when no local name hides it (x for THIS.x),
 * or in its TYPE's body: its TYPE's own, or one it inherits.
 *
 * @param r     the pass
 * @param node  the NAME or CALL
 * @return      the field or member procedure, or NULL if it is none
 */
static symbol_t *own_member(const resolver_t *r, const ast_node_t *node) {
    const symbol_t *owner = r->s->within;
    if (!owner || (r->procedure && is_local(r, node))) {
        return NULL;
    }
    return find_member(owner, node);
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
 * The run-time procedure of FreeBASIC's that a name names, if any
 * (token_runtime): LEFT, CLS and the others are names there, not words
 * it reserves.
 *
 * @param node  the node with the name
 * @return      its keyword, or TOK_NONE
 */
static token_type_t runtime_name(const ast_node_t *node) {
    token_type_t type = token_keyword(node->text, node->length);
    return token_runtime(type) ? type : TOK_NONE;
}

/**
 * Notes, for a call of an overloaded run-time procedure, the program's
 * SUB or FUNCTION of the same name, if there is one: check_types calls
 * that one instead if the arguments fit it.
 *
 * @param r     the pass
 * @param node  the BUILTIN or COMMAND
 */
static void runtime_overload(resolver_t *r, ast_node_t *node) {
    if (!token_runtime(node->op) || !token_overloaded(node->op)) {
        return;
    }
    const char *name   = token_name(node->op);
    uint32_t    length = 0;
    while (name[length]) {
        length++;
    }
    symbol_t *sym = symbols_find(r->s->symbols->main.symbols, name, length);
    if (sym && (sym->kind == SYM_SUB || sym->kind == SYM_FUNCTION)) {
        node->symbol = sym;
    }
}

/**
 * Whether a name is a constructor's call, Type(arguments), which then
 * becomes the record made on the spot it is, TYPE<Type>(arguments): for
 * a TYPE with constructors, its own or of FreeBASIC's making.
 *
 * @param r     the pass
 * @param node  the NAME
 * @return      true if it was made a RECORD
 */
static bool constructor_call(resolver_t *r, ast_node_t *node) {
    /* A procedure sees the program's TYPEs, not its other names. */
    const symbol_t *sym = symbols_lookup(r->scope, node->text, node->length);
    if (!sym) {
        sym = semantic_type(r->s, node);
    }
    if (!sym || sym->kind != SYM_TYPE || !semantic_initialized(sym)
        || !(node->flags & AST_PARENS)) {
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

static void use_name(resolver_t *r, ast_node_t *node, symbol_t *sym);

/**
 * Whether an operator binds no tighter than a comparison (rules/
 * expression.c's levels): ANDALSO, ORELSE, XOR, EQV, IMP, OR, AND and the
 * comparisons.
 *
 * @param op  the operator's token
 * @return    true if it does
 */
static bool loose_operator(token_type_t op) {
    switch (op) {
    case TOK_ANDALSO:
    case TOK_ORELSE:
    case TOK_XOR:
    case TOK_EQV:
    case TOK_IMP:
    case TOK_OR:
    case TOK_AND:
        return true;
    default:
        return op >= TOK_EQUAL && op <= TOK_GREATER_EQUAL;
    }
}

/**
 * Makes "(arg) = value" of an assignment "p(arg) = value" to a SUB or
 * FUNCTION, as fbc reads it: the call's one argument, a comparison. The
 * comparison takes the value's first operand under its looser operators,
 * as reading "(arg) = value" from the start would: (1) = 1 AND 2 is
 * ((1) = 1) AND 2.
 *
 * @param r      the pass
 * @param arg    the argument in the parentheses
 * @param value  the value after "="
 * @return       the argument
 */
static ast_node_t *compared_argument(resolver_t *r, ast_node_t *arg, ast_node_t *value) {
    ast_node_t **slot = &value;
    while ((*slot)->kind == AST_BINARY && loose_operator((*slot)->op)) {
        slot = &(*slot)->a;
    }
    ast_node_t *compare = ast_new(r->s->arena, AST_BINARY, arg->line);
    compare->op         = TOK_EQUAL;
    compare->a          = arg;
    compare->b          = *slot;
    *slot               = compare;
    return value;
}

/**
 * Resolves an assignment to a SUB's or FUNCTION's name (not the result of
 * the FUNCTION it is in), as fbc reads one: without parentheses, FUNCTION
 * RESULT ASSIGNMENT OUTSIDE OF THE FUNCTION; "p(arg) = value" calls p
 * with "(arg) = value"; anything else calls it with what the parentheses
 * hold, and the rest is EXPECTED END-OF-LINE (f() = 5).
 *
 * @param r     the pass
 * @param node  the ASSIGN; it becomes the CALL
 * @return      true if it was one
 */
static bool procedure_assign(resolver_t *r, ast_node_t *node) {
    ast_node_t     *name = node->a;
    const symbol_t *sym  = name->kind == AST_NAME && !(node->flags & AST_GROUPED)
                               ? symbols_lookup(r->scope, name->text, name->length)
                               : NULL;
    if (!sym || (sym->kind != SYM_SUB && sym->kind != SYM_FUNCTION)) {
        return false;
    }
    if (!(name->flags & AST_PARENS)) {
        semantic_raise(r->s, BASIC_ERR_RESULT_OUTSIDE_FUNCTION, node->line);
    }
    if (node->op != TOK_EQUAL || !node->b || !name->a || name->a->next) {
        semantic_expect_arguments(r->s, sym, name->a, node->line);
        semantic_raise(r->s, BASIC_ERR_EXPECTED_END_OF_LINE, node->line);
    }

    /* The call, its one argument the comparison. */
    node->kind   = AST_CALL;
    node->text   = name->text;
    node->length = name->length;
    node->flags  = 0;
    node->a      = compared_argument(r, name->a, node->b);
    node->b      = NULL;
    return true;
}

/**
 * Raises fbc's error for "[" after a SUB's name, p[0]: fbc calls the SUB
 * and stops before the "[" (EXPECTED END-OF-LINE), where a SUB's name
 * alone as a value is a SYNTAX ERROR.
 *
 * @param r     the pass
 * @param node  the INDEX
 */
static void expect_no_sub_index(resolver_t *r, const ast_node_t *node) {
    const ast_node_t *name = node->a;
    const symbol_t   *sym  = name->kind == AST_NAME && !name->a && name->length > 0
                                 ? symbols_lookup(r->scope, name->text, name->length)
                                 : NULL;
    if (sym && sym->kind == SYM_SUB) {
        semantic_raise(r->s, BASIC_ERR_EXPECTED_END_OF_LINE, node->line);
    }
}

/**
 * Of a SUB that others of its name overload, a FUNCTION among them, if
 * one is: where a value is wanted, the name is a FUNCTION's (check_types
 * chooses among them by the arguments).
 *
 * @param r    the pass
 * @param sym  what a name stands for
 * @return     the FUNCTION, or sym
 */
static symbol_t *overload_function(const resolver_t *r, symbol_t *sym) {
    if (sym->kind != SYM_SUB || !(sym->flags & SYM_OVERLOADED)) {
        return sym;
    }
    for (symbol_t *m = sym->home ? sym->home->symbols : r->s->symbols->main.symbols; m;
         m           = m->next) {
        if (m->kind == SYM_FUNCTION && (m->flags & SYM_OVERLOADED)
            && symbols_named(m, sym->name, sym->length)) {
            return m;
        }
    }
    return sym;
}

/**
 * Whether a value holds an operand standing in for one past the halt
 * (halted_operand).
 *
 * @param node  the value
 * @return      true if it does
 */
static bool holds_halt(const ast_node_t *node) {
    if (!node) {
        return false;
    }
    if (node->kind == AST_NUMBER && (node->flags & AST_HALTED)) {
        return true;
    }
    return holds_halt(node->a) || holds_halt(node->b) || holds_halt(node->c);
}

/**
 * Whether the source stops for a parse error inside a value, past its
 * start: in an operand or a group in parentheses (halted_operand). One
 * that is nothing but the halt is an argument left out.
 *
 * @param node  the value
 * @return      true if it does
 */
static bool halted_inside(const ast_node_t *node) {
    if (node && node->kind == AST_NUMBER && (node->flags & AST_HALTED)) {
        return node->a != NULL;
    }
    return holds_halt(node);
}

/**
 * Checks a call's arguments against a SUB or FUNCTION: as many as it
 * takes. Of one that others of its name overload, check_types chooses the
 * one that takes them. When the source stops for a parse error inside
 * the last argument, fbc never reaches the list's end, so only too many
 * count (f((1, 2)) is EXPECTED ')', f(1 is ARGUMENT COUNT MISMATCH); a
 * last argument that is nothing but the halt is one left out (f(1,).
 *
 * @param r     the pass
 * @param sym   the SUB or FUNCTION
 * @param call  the NAME or CALL, its arguments in a
 */
static void expect_count(const resolver_t *r, const symbol_t *sym, const ast_node_t *call) {
    const ast_node_t *before = NULL;
    ast_node_t       *last   = call->a;
    while (last && last->next) {
        before = last;
        last   = last->next;
    }
    bool halted = call->flags & AST_HALTED;
    if ((halted && halted_inside(last) && ast_list_count(call->a) <= sym->parameters)
        || (sym->flags & SYM_OVERLOADED)) {
        return;
    }

    /* An argument that is nothing but the halt is left out: f(1, */
    bool left_out =
        halted && before && last->kind == AST_NUMBER && (last->flags & AST_HALTED) && !last->a;
    if (left_out) {
        last->kind = AST_OMITTED;
    }
    semantic_expect_arguments(r->s, sym, call->a, call->line);
    if (left_out) {
        last->kind = AST_NUMBER;
    }
}

/**
 * The element of an ENUM that a name stands for where no symbol has the
 * name, as FreeBASIC imports the elements of an ENUM not written EXPLICIT
 * into the scope it stands in (symb.bas, hsymbLookupNS): of one written
 * above, in this block or one around it. Two ENUMs that have it leave it
 * to their names (AMBIGUOUS SYMBOL ACCESS, EXPLICIT SCOPE RESOLUTION
 * REQUIRED).
 *
 * @param r     the pass
 * @param node  the NAME
 * @return      the element, or NULL if no ENUM has one of the name
 */
static symbol_t *imported(const resolver_t *r, const ast_node_t *node) {
    symbol_t *found = NULL;
    for (const scope_t *at = r->scope; at; at = at->outer) {
        for (const symbol_t *t = at->symbols; t; t = t->next) {
            if (t->kind != SYM_TYPE
                || (t->flags & (SYM_ENUM | SYM_DEFINED)) != (SYM_ENUM | SYM_DEFINED)
                || (t->node->flags & AST_EXPLICIT)) {
                continue;
            }
            symbol_t *element = symbols_find(t->statics, node->text, node->length);
            if (element && found) {
                semantic_raise(r->s, BASIC_ERR_AMBIGUOUS_SYMBOL, node->line);
            }
            found = element ? element : found;
        }
    }
    return found;
}

/**
 * Finds what a name stands for where it is used (symbols_lookup): where
 * only namespaces USING names have it, two of them with one of the name
 * leave it to their names (AMBIGUOUS SYMBOL ACCESS, EXPLICIT SCOPE
 * RESOLUTION REQUIRED, as fbc says).
 *
 * @param r     the pass
 * @param node  the node with the name
 * @return      the symbol, or NULL if the name is not declared there
 */
static symbol_t *lookup(resolver_t *r, const ast_node_t *node) {
    symbol_t *sym       = symbols_lookup_here(r->scope, node->text, node->length);
    bool      ambiguous = false;
    if (!sym) {
        sym = symbols_imported(r->scope, node->text, node->length, false, &ambiguous);
    }
    if (!sym) {
        sym = symbols_imported(r->scope, node->text, node->length, true, &ambiguous);
    }
    if (sym && ambiguous) {
        semantic_raise(r->s, BASIC_ERR_AMBIGUOUS_SYMBOL, node->line);
    }
    return sym;
}

/**
 * Resolves a name used in an expression or as a target: a variable, an
 * array element, a whole array, or a FUNCTION's call; or, where no symbol
 * has the name, an ENUM's element (imported). A namespace's name alone is
 * EXPECTED PERIOD ('.'), as fbc reads the start of Space.name.
 *
 * @param r     the pass
 * @param node  the NAME
 */
static void resolve_name(resolver_t *r, ast_node_t *node) {
    symbol_t *sym = lookup(r, node);
    if (sym && sym->kind == SYM_NAMESPACE) {
        semantic_raise(r->s, BASIC_ERR_EXPECTED_PERIOD, node->line); /* no "." after it */
    }
    if (!sym && !runtime_name(node)) {
        sym = imported(r, node);
    }
    if (!sym && runtime_name(node)) {
        semantic_raise(r->s, BASIC_ERR_RESULT_OUTSIDE_FUNCTION, node->line); /* left = 1 */
    }
    if (!sym || sym->kind == SYM_TYPE) {
        semantic_raise_early(r->s, BASIC_ERR_VARIABLE_NOT_DECLARED, node->line);
    }
    use_name(r, node, overload_function(r, sym));
}

/**
 * Whether a node is one of the targets INPUT or READ fills.
 *
 * @param r     the pass
 * @param node  the node
 * @return      true if it is
 */
static bool is_input(const resolver_t *r, const ast_node_t *node) {
    for (const ast_node_t *t = r->inputs; t; t = t->next) {
        if (t == node) {
            return true;
        }
    }
    return false;
}

/**
 * Raises fbc's error for "(" after a variable or CONST that is no array:
 * ARRAY NOT DIMENSIONED for a variable with indexes; for a record without
 * any, or a CONST that INPUT fills, INVALID DATA TYPES; CANNOT MODIFY A
 * CONSTANT for a CONST assigned to. Otherwise fbc ends the operand at the
 * "(" (semantic_cut).
 *
 * @param r      the pass
 * @param node   the NAME
 * @param sym    the variable or CONST
 * @param count  how many indexes are in the parentheses
 */
static void parens_error(resolver_t *r, const ast_node_t *node, const symbol_t *sym,
                         uint32_t count) {
    if (sym->kind == SYM_VARIABLE && (count > 0 || (node->flags & AST_HALTED))) {
        semantic_raise_early(r->s, BASIC_ERR_ARRAY_NOT_DIMENSIONED, node->line);
    }
    if (sym->kind == SYM_VARIABLE && sym->record) {
        semantic_raise_early(r->s, BASIC_ERR_INVALID_DATA_TYPES, node->line);
    }
    if (sym->kind == SYM_CONST && node == r->assigned) {
        semantic_raise_early(r->s, BASIC_ERR_CANNOT_MODIFY_CONSTANT, node->line);
    }
    if (sym->kind == SYM_CONST && is_input(r, node)) {
        semantic_raise_early(r->s, BASIC_ERR_INVALID_DATA_TYPES, node->line);
    }
    semantic_cut(r->s, node, r->cut_short);
}

/**
 * Resolves the arguments of a list, noting for each the error fbc gives
 * if the list ended after it (semantic_cut) while more are needed.
 *
 * @param r         the pass
 * @param args      the arguments
 * @param needed    how many the list needs
 * @param shortage  the error for one ended short: 0 for EXPECTED ')'
 */
static void resolve_arguments(resolver_t *r, ast_node_t *args, uint32_t needed,
                              basic_error_code_t shortage) {
    basic_error_code_t outer = r->cut_short;
    uint32_t           i     = 0;
    for (ast_node_t *arg = args; arg; i++) {
        ast_node_t *next = arg->next;
        r->cut_short     = i + 1 < needed ? shortage : 0;
        arg->next        = NULL;
        ast_walk(&r->base, arg);
        arg->next = next;
        arg       = next;
    }
    r->cut_short = outer;
}

/**
 * Checks that no index is left out: only a call's arguments may be, so
 * fbc reads none there (EXPECTED EXPRESSION).
 *
 * @param r     the pass
 * @param list  the indexes
 * @param line  their line
 */
static void expect_given(const resolver_t *r, const ast_node_t *list, uint32_t line) {
    for (; list; list = list->next) {
        if (list->kind == AST_OMITTED) {
            semantic_raise_early(r->s, BASIC_ERR_EXPECTED_EXPRESSION, line);
        }
    }
}

/**
 * Whether a variable or field holds a procedure pointer, which arguments
 * after its name call (FreeBASIC's procedure pointers).
 *
 * @param sym  the variable or field
 * @return     true if it does
 */
static bool calls_through(const symbol_t *sym) {
    const symbol_t *target = sym->kind == SYM_VARIABLE ? sym->target : NULL;
    return target && (target->kind == SYM_SUB || target->kind == SYM_FUNCTION);
}

/**
 * Makes a name or field with arguments after it, f(1) or r.op(2), whose
 * value is a procedure pointer, a call through it: an INDIRECT of the
 * name or field alone (b), with the arguments (a).
 *
 * @param r     the pass
 * @param node  the NAME or MEMBER, its symbol found
 */
static void make_indirect(const resolver_t *r, ast_node_t *node) {
    ast_node_t *callee = ast_new(r->s->arena, node->kind, node->line);
    *callee            = *node;
    callee->a          = NULL;
    callee->next       = NULL;
    callee->flags &= ~(uint32_t)(AST_PARENS | AST_HALTED);
    node->kind   = AST_INDIRECT;
    node->b      = callee;
    node->c      = NULL;
    node->d      = NULL;
    node->symbol = (symbol_t *)callee->symbol->target; /* its record, for fields after it */
}

/**
 * Raises fbc's error for a statement that calls a SUB with arguments in
 * parentheses and has more after it, s(1)(2): fbc reads the call, then
 * stops at the "(", EXPECTED END-OF-LINE. In an expression a SUB's call
 * is SYNTAX (use_name).
 *
 * @param r     the pass
 * @param node  the INDIRECT
 */
static void expect_no_sub_call(resolver_t *r, const ast_node_t *node) {
    const ast_node_t *callee = node->b;
    if (!(node->flags & AST_ALONE) || callee->kind != AST_NAME || !(callee->flags & AST_PARENS)) {
        return;
    }
    const symbol_t *sym = lookup(r, callee);
    if (sym && sym->kind == SYM_SUB) {
        semantic_raise(r->s, BASIC_ERR_EXPECTED_END_OF_LINE, node->line);
    }
}

/**
 * Resolves a call through a procedure pointer that follows a value,
 * arr(0)(2) or pick()(6): the value, then the arguments. Where the value
 * is known to be a procedure pointer, the call stands for the procedure
 * type, whose record a field after it is of (check_types checks it).
 *
 * @param r     the pass
 * @param node  the INDIRECT
 */
static void resolve_indirect(resolver_t *r, ast_node_t *node) {
    expect_no_sub_call(r, node);
    ast_walk(&r->base, node->b);
    const symbol_t *callee = node->b->symbol;
    if (callee && callee->target
        && (callee->target->kind == SYM_SUB || callee->target->kind == SYM_FUNCTION)) {
        node->symbol = (symbol_t *)callee->target;
    }
    resolve_arguments(r, node->a, 0, 0);
}

/**
 * Notes what a name used in an expression or as a target stands for,
 * checking its indexes or arguments against it.
 *
 * @param r     the pass
 * @param node  the NAME
 * @param sym   what it stands for
 */
static void use_name(resolver_t *r, ast_node_t *node, symbol_t *sym) {
    /* @f, PROCPTR(f): the procedure itself (check_types). */
    bool callable = sym->kind == SYM_SUB || sym->kind == SYM_FUNCTION;
    if (node == r->addressed && callable && !node->a) { /* @f() too, as fbc takes it */
        node->symbol = sym;
        return;
    }

    /* Indexes and arguments, as the symbol's kind wants them. */
    uint32_t count = ast_list_count(node->a);
    bool     ok;
    switch (sym->kind) {
    case SYM_VARIABLE:
    case SYM_CONST:
        if ((node->flags & AST_PARENS) && calls_through(sym)) {
            node->symbol = sym;
            make_indirect(r, node);
            return;
        }
        if (node->flags & AST_PARENS) {
            parens_error(r, node, sym, count);
        }
        ok = true;
        break;
    case SYM_ARRAY:
        expect_given(r, node->a, node->line);
        if (count > 0 && sym->dimensions > 0 && count != sym->dimensions) {
            semantic_raise(r->s, BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, node->line);
        }
        ok = true;
        break;
    case SYM_FUNCTION:
        expect_count(r, sym, node);
        ok = true;
        break;
    case SYM_SUB:
        semantic_raise(r->s, BASIC_ERR_SYNTAX, node->line); /* it gives no value, as fbc says */
    default:
        ok = false;
        break;
    }
    if (!ok) {
        semantic_raise(r->s, BASIC_ERR_TYPE_MISMATCH, node->line);
    }
    node->symbol = sym;
}

/**
 * Raises fbc's error for a "." after something that holds no record: a
 * variable or an array's element is SYMBOL NOT A CLASS, ENUM, TYPE OR
 * UNION TYPE; after a field, a function's value or an operation on
 * numbers fbc's parser stops at the ".", EXPECTED END-OF-LINE.
 *
 * @param r     the pass
 * @param node  the MEMBER
 */
__attribute__((noreturn)) static void not_a_record(resolver_t *r, const ast_node_t *node) {
    semantic_expect_typed(r->s, node->b); /* TYPE(1, 2).a */
    const symbol_t *base = node->b->symbol;
    if (node->b->kind == AST_NAME && base
        && (base->kind == SYM_VARIABLE || base->kind == SYM_ARRAY)) {
        semantic_raise(r->s, BASIC_ERR_NOT_A_TYPE, node->line);
    }
    bool operation = node->b->kind == AST_BINARY || node->b->kind == AST_UNARY
                     || node->b->kind == AST_BUILTIN; /* (n + 1).x, ABS(n).x */
    semantic_raise(r->s,
                   base || operation ? BASIC_ERR_EXPECTED_END_OF_LINE : BASIC_ERR_TYPE_MISMATCH,
                   node->line);
}

/**
 * The error for a member a TYPE does not have, as fbc says it: ELEMENT
 * NOT DEFINED after a record, VARIABLE NOT DECLARED after a TYPE's name,
 * UNDEFINED SYMBOL after an ENUM's, or a TYPE's that has ENUMs.
 *
 * @param type       the TYPE
 * @param qualified  true after its name (Type.name), false after a record
 * @return           the error
 */
static basic_error_code_t missing_member(const symbol_t *type, bool qualified) {
    if (!qualified) {
        return BASIC_ERR_ELEMENT_NOT_DEFINED;
    }
    return (type->flags & SYM_ENUM) || type->enums ? BASIC_ERR_UNDEFINED_SYMBOL
                                                   : BASIC_ERR_VARIABLE_NOT_DECLARED;
}

/**
 * Resolves Type.Enum, an ENUM inside a TYPE: a name, as the TYPE's, only
 * where a member of the ENUM follows (VARIABLE NOT DECLARED else, as fbc
 * says).
 *
 * @param r          the pass
 * @param node       the MEMBER, which becomes the ENUM's NAME
 * @param inner      the ENUM
 * @param qualifier  true if another MEMBER follows it
 */
static void inner_enum_name(resolver_t *r, ast_node_t *node, symbol_t *inner, bool qualifier) {
    if (!qualifier) {
        semantic_raise(r->s, BASIC_ERR_VARIABLE_NOT_DECLARED, node->line);
    }
    node->kind   = AST_NAME;
    node->b      = NULL;
    node->symbol = inner;
}

/**
 * Works out an operation whose record is used, (a + b).x, ABS(a).x or
 * WITH a + b: one on records is the call of the OPERATOR that fits
 * (check_types), whose result is the record. Its type is checked again
 * with the rest. (fbc ends ABS(a) before the ".", a bug that is not
 * copied: docs/basic.md.)
 *
 * @param r     the pass
 * @param base  the operation, resolved
 * @param dot   true before a "."
 */
static void operated_record(resolver_t *r, ast_node_t *base, bool dot) {
    bool builtin = dot && base->kind == AST_BUILTIN;
    bool pointed = base->kind == AST_DEREF || base->kind == AST_INDEX; /* p->x, p[i].x */
    if (base->kind == AST_BINARY || base->kind == AST_UNARY || builtin || pointed) {
        check_expression(r->s, base);
    }
}

/**
 * Raises fbc's error for a field after a character of a string, s[0].x,
 * where fbc stops at the ".": EXPECTED '=' for an assignment's target,
 * else EXPECTED END-OF-LINE.
 *
 * @param r     the pass
 * @param node  the MEMBER
 */
static void expect_no_character_field(resolver_t *r, const ast_node_t *node) {
    if (node->b->kind != AST_INDEX) {
        return;
    }
    const ast_node_t *target = r->assigned;
    while (target && target->kind == AST_MEMBER && target != node) {
        target = target->b;
    }
    semantic_raise(r->s, target == node ? BASIC_ERR_EXPECTED_EQUAL : BASIC_ERR_EXPECTED_END_OF_LINE,
                   node->line);
}

/**
 * Makes a MEMBER that names a STATIC field or CONST a name: it is the
 * TYPE's own, whatever record it was written on (which is not worked out,
 * as in FreeBASIC).
 *
 * @param node  the MEMBER, its field found
 */
static void static_as_name(ast_node_t *node) {
    if (node->symbol->flags & SYM_STATIC_MEMBER) {
        node->kind = AST_NAME;
        node->b    = NULL;
    }
}

/**
 * Resolves a record's field: to the field of the TYPE of what comes
 * before the ".": a variable, an array element, a field, a FUNCTION's
 * result or TYPE<name>(...), holding a record; or the TYPE's own STATIC
 * field, CONST or member procedure, after the record or the TYPE's name
 * (Type.name: VARIABLE NOT DECLARED for anything else of its own, ILLEGAL
 * NON-STATIC MEMBER ACCESS for a field of a base). A member of a base is
 * found as one of the TYPE's (find_member). A PRIVATE field
 * is ILLEGAL MEMBER ACCESS outside its TYPE's member procedures; a member
 * procedure's access is checked once chosen among its overloads.
 *
 * @param r     the pass
 * @param node       the MEMBER, its record and indexes resolved
 * @param qualifier  true if another MEMBER follows it (r->qualifier)
 */
static void resolve_member(resolver_t *r, ast_node_t *node, bool qualifier) {
    operated_record(r, node->b, true);
    expect_no_character_field(r, node);
    const symbol_t *base = node->b->symbol;
    bool qualified = node->b->kind == AST_NAME && base && base->kind == SYM_TYPE; /* Type.name */
    if ((node->b->kind == AST_NAME && base && base->kind == SYM_CONST)
        || node->b->kind == AST_NUMBER || node->b->kind == AST_STRING) {
        semantic_raise(r->s, BASIC_ERR_EXPECTED_END_OF_LINE, node->line); /* c.x, (3).x, as fbc */
    }
    if (!base || (!qualified && !base->record)) {
        not_a_record(r, node);
    }
    const symbol_t *type   = qualified ? base : base->record;
    symbol_t       *field  = find_member(type, node);
    bool            method = field && symbols_is_method(field);
    if (!field && !qualified && special_member(type, node) != TOK_NONE) {
        semantic_raise(r->s, BASIC_ERR_SYNTAX, node->line); /* PRINT v.Constructor(), as fbc */
    }
    if (!field) {
        semantic_raise_early(r->s, missing_member(type, qualified), node->line);
    }
    if (field->kind == SYM_TYPE) {
        inner_enum_name(r, node, field, qualifier);
        return;
    }
    if (qualified && !method && !(field->flags & SYM_STATIC_MEMBER)) {
        semantic_raise(r->s,
                       field->owner == type ? BASIC_ERR_VARIABLE_NOT_DECLARED
                                            : BASIC_ERR_ILLEGAL_NON_STATIC_ACCESS,
                       node->line);
    }
    if (!method) {
        semantic_access(r->s, field, BASIC_ERR_ILLEGAL_MEMBER_ACCESS, node->line);
    }

    /* Indexes only for an array field, as many as it has dimensions. */
    uint32_t count = ast_list_count(node->a);
    if ((node->flags & AST_PARENS) && calls_through(field)) {
        node->symbol = field;
        make_indirect(r, node);
        static_as_name(node->b);
        return;
    }
    if ((field->kind == SYM_VARIABLE || field->kind == SYM_CONST) && (node->flags & AST_PARENS)) {
        if (field->record && node != r->assigned) {
            semantic_raise(r->s, BASIC_ERR_INVALID_DATA_TYPES, node->line);
        }
        semantic_cut(r->s, node, r->cut_short); /* fbc ends the field at its "(" */
    }
    if (field->kind == SYM_ARRAY) {
        expect_given(r, node->a, node->line);
    }
    if (field->kind == SYM_ARRAY && count > 0 && count != field->dimensions) {
        semantic_raise(r->s, BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, node->line);
    }
    node->symbol = field;
    if (!method) {
        static_as_name(node);
    }
}

/**
 * Whether what comes before a "." is a TYPE's name, Type.name, which
 * names a STATIC field, CONST or member procedure of the TYPE.
 *
 * @param r     the pass
 * @param base  what comes before the "."
 * @return      true if it is (its symbol is then the TYPE)
 */
static bool type_name(resolver_t *r, ast_node_t *base) {
    if (base->kind != AST_NAME || base->a || (base->flags & AST_PARENS)) {
        return false;
    }
    if (base->symbol) {
        return base->symbol->kind == SYM_TYPE;
    }
    symbol_t *member = own_member(r, base);
    if (member && member->kind == SYM_TYPE) {
        base->symbol = member; /* an ENUM of the TYPE: Enum.name */
        return true;
    }
    if (member) {
        return false; /* a field or the like hides the TYPE */
    }
    /* A name that holds no record leaves it to an ENUM of the name, once
     * its elements are reached. */
    symbol_t *sym   = symbols_lookup(r->scope, base->text, base->length);
    symbol_t *named = semantic_type(r->s, base);
    if (!sym || (named && (named->flags & SYM_ENUM) && !sym->record)) {
        sym = named;
    }
    if (!sym || sym->kind != SYM_TYPE || ((sym->flags & SYM_ENUM) && !(sym->flags & SYM_DEFINED))) {
        return false;
    }
    base->symbol = sym;
    return true;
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
 * Declares an ENUM's element, its value resolved, in the scope opened for
 * its elements: a CONST of the ENUM, an INTEGER, and one of its STATIC
 * members, which ENUM.name finds. The value must be a number known before
 * the program runs (EXPECTED CONSTANT, for a string too, as fbc says);
 * an element of the name already there is DUPLICATED DEFINITION.
 *
 * @param r     the pass
 * @param type  the ENUM
 * @param decl  the element's DECL
 */
static void enum_element(resolver_t *r, symbol_t *type, ast_node_t *decl) {
    ast_walk(&r->base, decl->b);
    if (check_expression(r->s, decl->b) != TYPE_DOUBLE || !semantic_constant(decl->b)) {
        semantic_raise(r->s, BASIC_ERR_EXPECTED_CONSTANT, decl->line);
    }
    if (symbols_find(r->scope->symbols, decl->text, decl->length)) {
        semantic_raise(r->s, BASIC_ERR_DUPLICATED_DEFINITION, decl->line);
    }
    symbol_t *sym = symbols_add(r->s->symbols->arena, &r->scope->symbols, decl, SYM_CONST);
    sym->type     = TYPE_DOUBLE;
    sym->declared = TOK_INTEGER;
    sym->flags    = SYM_STATIC_MEMBER;
    sym->owner    = type;
    sym->node     = decl;
    decl->symbol  = sym;
    type->statics = r->scope->symbols; /* ENUM.name finds it from here on */
    semantic_fold_constant(sym, decl);
}

/**
 * Resolves an ENUM where it stands: its elements, in order, in a scope of
 * their own, as fbc opens the ENUM's namespace for them, so a value sees
 * the elements above it first. From here on the elements are its STATIC
 * members, ENUM.name even in a value below them, and named alone where
 * nothing else has the name (imported).
 *
 * @param r     the pass
 * @param node  the ENUM
 */
static void enum_statement(resolver_t *r, const ast_node_t *node) {
    symbol_t *type = node->symbol;
    type->flags |= SYM_DEFINED;
    push(r, false, node->line);
    for (ast_node_t *decl = node->a; decl; decl = decl->next) {
        enum_element(r, type, decl);
    }
    pop(r);
}

/**
 * Resolves the starting values of a TYPE's fields where the TYPE stands,
 * as parameter_defaults does a procedure's: a variable of the main
 * program's own there is LOCAL SYMBOLS CAN'T BE REFERENCED, as fbc says
 * (a record may be made anywhere), and one not declared yet VARIABLE NOT
 * DECLARED.
 *
 * @param r     the pass
 * @param node  the TYPE
 */
static void field_values(resolver_t *r, const ast_node_t *node) {
    symbol_t *outer = r->procedure;
    r->procedure    = NULL;
    for (ast_node_t *decl = node->a; decl; decl = decl->next) {
        if (decl->flags & AST_CONSTANT) {
            continue;
        }
        ast_walk(&r->base, decl->b);
        if (uses_local(decl->b)) {
            semantic_raise(r->s, BASIC_ERR_LOCAL_REFERENCED, decl->line);
        }
    }
    r->procedure = outer;
}

/**
 * Resolves a TYPE where it stands: its ENUMs, its CONSTs, which get their types, the
 * bounds of its array fields and the fields' starting values. The TYPE
 * and its fields were entered by collect_types. The values are worked out
 * whenever a record is made, wherever that is, so they see what a SUB
 * would see: SUBs, FUNCTIONs, CONSTs and DIM SHARED variables, and the
 * TYPE's own STATIC fields and CONSTs. So do the values its member
 * procedures' parameters pass when left out (parameter_defaults).
 *
 * @param r     the pass
 * @param node  the TYPE
 */
static void type_statement(resolver_t *r, const ast_node_t *node) {
    const symbol_t *within = r->s->within;
    r->s->within           = node->symbol;
    for (const ast_node_t *inner = node->op == TOK_NONE ? node->c : NULL; inner;
         inner                   = inner->next) {
        enum_statement(r, inner);
    }
    ast_walk(&r->base, node->body); /* FIELD = n */
    for (ast_node_t *decl = node->a; decl; decl = decl->next) {
        if (decl->flags & AST_CONSTANT) {
            ast_walk(&r->base, decl->b);
            decl->symbol->type = valued_type(r, decl, true);
            semantic_fold_constant(decl->symbol, decl);
        } else {
            bool of = decl->op == TOK_TYPEOF;
            ast_walk(&r->base, decl->a);
            expect_constant(r->s, decl->a);
            resolve_length(r, decl);
            if (of) {
                retype(r, decl->symbol, decl);
            }
        }
    }

    field_values(r, node);
    for (ast_node_t *member = node->b; member; member = member->next) {
        parameter_defaults(r, member, node->symbol);
        collect_late_signature(r->s, member);
    }
    r->s->within = within;
}

/**
 * Resolves a name that stands for a member of the TYPE whose member
 * procedure or body it is in: a STATIC field or CONST as it is, a field
 * or member procedure as a MEMBER of THIS, or of the TYPE's name where
 * there is no THIS (a field is then ONLY STATIC MEMBERS CAN BE ACCESSED
 * ..., as fbc says).
 *
 * @param r     the pass
 * @param node  the NAME
 * @return      true if it is such a member: resolved, or made a MEMBER to
 *              resolve as one
 */
static bool own_name(resolver_t *r, ast_node_t *node) {
    symbol_t *own = own_member(r, node);
    if (!own) {
        return false;
    }
    bool method = symbols_is_method(own);
    if (!method && (own->flags & SYM_STATIC_MEMBER)) {
        use_name(r, node, own);
        return true;
    }
    if (!method && !has_this(r)) {
        semantic_raise(r->s, BASIC_ERR_ONLY_STATIC_MEMBERS, node->line);
    }
    node->kind = AST_MEMBER; /* @name of a member procedure: Type.name, as fbc takes it */
    node->b = method && node == r->addressed ? type_node(r, node->line) : owner_node(r, node->line);
    return true;
}

/**
 * Makes a REDIM's name in a member procedure, or a TYPE's body, the field
 * of its TYPE it stands for when no local name hides it, as fbc takes it:
 * "REDIM items(n)" for "REDIM THIS.items(n)".
 *
 * @param r     the pass
 * @param decl  the DECL, without a record in d
 * @return      true if it names such a field, now a MEMBER in d
 */
static bool own_array_field(resolver_t *r, ast_node_t *decl) {
    const symbol_t *field = own_member(r, decl);
    if (!field || symbols_is_method(field) || symbols_lookup(r->scope, decl->text, decl->length)) {
        return false;
    }

    ast_node_t *member = ast_new(r->s->arena, AST_MEMBER, decl->line);
    member->text       = decl->text;
    member->length     = decl->length;
    member->b          = owner_node(r, decl->line);
    decl->d            = member;
    return true;
}

/**
 * Resolves BASE: the record a member procedure was called for, THIS, seen
 * as of its TYPE's base (BASE.BASE: the base's base, and so on). Only in
 * a member procedure that has THIS (ILLEGAL OUTSIDE A CLASS, TYPE OR
 * UNION METHOD) of a TYPE with as many bases (CLASS, TYPE OR UNION NOT
 * DERIVED), as fbc checks.
 *
 * @param r     the pass
 * @param node  the BASE
 */
static void resolve_base(resolver_t *r, ast_node_t *node) {
    if (!has_this(r)) {
        semantic_raise(r->s, BASIC_ERR_ILLEGAL_OUTSIDE_METHOD, node->line);
    }
    const symbol_t *type = r->procedure->owner;
    for (uint32_t i = 0; i < (uint32_t)node->number; i++) {
        type = type->base;
        if (!type) {
            semantic_raise(r->s, BASIC_ERR_CLASS_NOT_DERIVED, node->line);
        }
    }

    /* THIS, but of the base's TYPE. */
    const symbol_t *self = symbols_lookup(r->scope, "THIS", 4);
    symbol_t       *sym  = ast_alloc(r->s->arena, sizeof(symbol_t), node->line);
    *sym                 = *self;
    sym->record          = type;
    sym->next            = NULL;
    node->symbol         = sym;
}

/**
 * Whether a DIM does something when it runs, as fbc counts it: a starting
 * value, an array, or a record that something makes (a constructor, its
 * own or of FreeBASIC's making).
 *
 * @param node  the DIM, its names resolved
 * @return      true if it does
 */
static bool dim_runs(const ast_node_t *node) {
    for (const ast_node_t *decl = node->a; decl; decl = decl->next) {
        const symbol_t *sym = decl->symbol;
        if (decl->b || (sym && sym->kind == SYM_ARRAY)
            || (sym && sym->record && semantic_initialized(sym->record))) {
            return true;
        }
    }
    return false;
}

/**
 * The first statement of a block that does something when it runs, as
 * fbc counts them (astFindFirstCode): labels, DATA and DIMs that make
 * nothing (dim_runs) do nothing.
 *
 * @param list  the block's statements
 * @return      that statement, or NULL if there is none
 */
static const ast_node_t *first_code(const ast_node_t *list) {
    for (const ast_node_t *node = list; node; node = node->next) {
        if (node->kind != AST_LABEL && node->kind != AST_DATA
            && (node->kind != AST_DIM || dim_runs(node))) {
            return node;
        }
    }
    return NULL;
}

/**
 * The constructor being resolved, for a statement only a constructor may
 * have, BASE(arguments) or CONSTRUCTOR(arguments): ILLEGAL OUTSIDE A
 * CONSTRUCTOR BLOCK anywhere else.
 *
 * @param r     the pass
 * @param node  the statement
 * @return      the constructor
 */
static const symbol_t *own_constructor(const resolver_t *r, const ast_node_t *node) {
    const symbol_t *proc = r->procedure;
    if (!proc || !(proc->flags & SYM_CONSTRUCTOR)) {
        semantic_raise(r->s, BASIC_ERR_ILLEGAL_OUTSIDE_CONSTRUCTOR, node->line);
    }
    return proc;
}

/**
 * Resolves a constructor's BASE(arguments): only in a constructor
 * (ILLEGAL OUTSIDE A CONSTRUCTOR BLOCK) of a TYPE with a base (CLASS, TYPE
 * OR UNION NOT DERIVED), before anything else it does (BASE() INITIALIZER
 * NOT AT TOP OF CONSTRUCTOR), as fbc checks; then its arguments, which
 * check_types gives to a constructor of the base.
 *
 * @param r     the pass
 * @param node  the BASE_INIT
 */
static void base_init(resolver_t *r, const ast_node_t *node) {
    const symbol_t *proc = own_constructor(r, node);
    if (!proc->owner->base) {
        semantic_raise(r->s, BASIC_ERR_CLASS_NOT_DERIVED, node->line);
    }
    if (first_code(proc->node->body) != node) {
        semantic_raise(r->s, BASIC_ERR_BASE_INIT_NOT_FIRST, node->line);
    }
    if (!(node->flags & AST_PARENS)) {
        semantic_raise(r->s, BASIC_ERR_SYNTAX, node->line);
    }
}

/**
 * Resolves a constructor's CONSTRUCTOR(arguments), which makes its record
 * by another of its TYPE's constructors (the one they fit: check_types):
 * only in a constructor (ILLEGAL OUTSIDE A CONSTRUCTOR BLOCK), before
 * anything else it does (CONSTRUCTOR() CHAIN CALL NOT AT TOP OF
 * CONSTRUCTOR), as fbc checks. It becomes a REMAKE without a record.
 *
 * @param r     the pass
 * @param node  the CALL
 */
static void chain_call(resolver_t *r, ast_node_t *node) {
    const symbol_t *proc = own_constructor(r, node);
    if (first_code(proc->node->body) != node) {
        semantic_raise(r->s, BASIC_ERR_CHAIN_NOT_FIRST, node->line);
    }
    node->kind   = AST_REMAKE;
    node->op     = TOK_CONSTRUCTOR;
    node->b      = NULL;
    node->target = proc->owner;
    ast_walk(&r->base, node->a);
}

/**
 * Resolves a call of a record's constructor or destructor by name,
 * v.Constructor(arguments) or p->Destructor(), if the CALL's MEMBER is
 * one: it becomes a REMAKE of the record. One after a TYPE's name is
 * EXPECTED IDENTIFIER, one the TYPE does not have ELEMENT NOT DEFINED, as
 * fbc says.
 *
 * @param r     the pass
 * @param node  the CALL, of a member procedure
 * @return      true if it was one
 */
static bool special_call(resolver_t *r, ast_node_t *node) {
    ast_node_t  *member = node->b;
    token_type_t which  = token_keyword(member->text, member->length);
    if (which != TOK_CONSTRUCTOR && which != TOK_DESTRUCTOR) {
        return false;
    }
    if (member->b->kind == AST_BASE) {
        resolve_base(r, member->b);
    } else if (type_name(r, member->b)) {
        semantic_raise(r->s, BASIC_ERR_EXPECTED_IDENTIFIER, node->line); /* T.Constructor() */
    } else {
        ast_walk(&r->base, member->b);
    }
    operated_record(r, member->b, true);
    const symbol_t *base = member->b->symbol;
    if (!base || !base->record) {
        not_a_record(r, member);
    }
    if (special_member(base->record, member) != which) {
        semantic_raise(r->s, BASIC_ERR_ELEMENT_NOT_DEFINED, node->line);
    }

    ast_walk(&r->base, node->a);
    node->kind   = AST_REMAKE;
    node->op     = which;
    node->b      = member->b;
    node->target = base->record;
    return true;
}

/**
 * Resolves a conversion: CAST's TYPE, which must be one (SYNTAX, as fbc
 * reads no type there), noted on its name, its value, and CINT<n>'s n. A
 * CAST to a TYPE stands for its record (fields may follow it).
 *
 * @param r     the resolver
 * @param node  the CONVERT
 */
static void resolve_convert(resolver_t *r, ast_node_t *node) {
    resolve_length(r, node);
    pointer_target(r->s, node); /* CAST(type PTR, x): its type, where it is written */
    if (node->c && node->op == TOK_IDENTIFIER) {
        ast_node_t *name = node->c;
        symbol_t   *sym  = semantic_type(r->s, name);
        if (!sym) {
            semantic_raise(r->s, BASIC_ERR_SYNTAX, node->line);
        }
        name->symbol = sym;
    }
    if (node->b) {
        ast_walk(&r->base, node->b);
    }
    ast_walk(&r->base, node->a);
    if (node->c && node->op == TOK_IDENTIFIER) {
        node->symbol = node->a->symbol;
    }
}

/**
 * A NAME for a SIZEOF's or LEN's operand as a type's name: a name, or
 * Space.Type or Type.Enum, without indexes, made whatever it names.
 *
 * @param r     the pass
 * @param node  the operand
 * @return      the NAME (a new one), or NULL if the operand cannot be one
 */
static ast_node_t *type_path(resolver_t *r, const ast_node_t *node) {
    bool path = (node->kind == AST_NAME || node->kind == AST_MEMBER) && !node->a
                && !(node->flags & AST_PARENS) && node->length > 0;
    if (!path || (node->kind == AST_NAME && node->b)) {
        return NULL;
    }
    ast_node_t *outer = node->kind == AST_MEMBER ? type_path(r, node->b) : NULL;
    if (node->kind == AST_MEMBER && !outer) {
        return NULL;
    }
    ast_node_t *name = ast_new(r->s->arena, AST_NAME, node->line);
    name->text       = node->text;
    name->length     = node->length;
    name->b          = outer;
    return name;
}

/**
 * What a SIZEOF's or LEN's operand names as a type, as fbc reads a type
 * first (cTypeOrExpression): a TYPE's name, whatever else shares it, or
 * Space.Type, Type.Enum; or Type.field, a field of a TYPE.
 *
 * @param r        the pass
 * @param operand  the operand
 * @param field    gets the field of Type.field, or NULL
 * @return         a NAME of the type, or NULL (also for a field)
 */
static ast_node_t *named_type(resolver_t *r, const ast_node_t *operand, symbol_t **field) {
    ast_node_t *name = type_path(r, operand);
    *field           = NULL;
    if (name && semantic_type(r->s, name)) {
        return name;
    }
    const ast_node_t *outer = operand->kind == AST_MEMBER ? type_path(r, operand->b) : NULL;
    const symbol_t   *type  = outer ? semantic_type(r->s, outer) : NULL;
    symbol_t         *found = type ? find_member(type, operand) : NULL;
    if (found && (found->kind == SYM_VARIABLE || found->kind == SYM_ARRAY)) {
        *field = found;
    }
    return NULL;
}

/**
 * Gives a node with a type the one another has as written (op, c and
 * ZSTRING): a declaration's, an alias's.
 *
 * @param typed  the node that gets the type
 * @param from   the node that has it
 */
static void copy_type(ast_node_t *typed, const ast_node_t *from) {
    typed->op    = from->op;
    typed->c     = from->c;
    typed->flags = (typed->flags & ~AST_ZSTRING) | (from->flags & AST_ZSTRING);
}

static void type_of_symbol(semantic_t *s, ast_node_t *typed, const symbol_t *sym, uint32_t line);

/**
 * Gives a node with a type a pointer type: one to a target known already
 * (a pointer variable's, a pointer value's), which its POINTEE holds, and
 * is described by as written for comparisons (pointer_same).
 *
 * @param s       the analysis
 * @param typed   the node
 * @param target  what the pointer points to
 * @param line    where it is written
 */
static void type_of_target(semantic_t *s, ast_node_t *typed, const symbol_t *target,
                           uint32_t line) {
    ast_node_t *pointee = ast_new(s->arena, AST_POINTEE, line);
    if (target->kind == SYM_SUB || target->kind == SYM_FUNCTION) {
        pointee->op = target->kind == SYM_SUB ? TOK_SUB : TOK_FUNCTION;
    } else if (target->target) {
        type_of_target(s, pointee, target->target, line); /* PTR PTR */
    } else if (target->width) {
        pointee->op         = TOK_STRING; /* STRING * n, ZSTRING * n */
        pointee->c          = ast_new(s->arena, AST_NUMBER, line);
        pointee->c->number  = target->width;
        pointee->c->whole   = target->width;
        pointee->c->numeric = TOK_INTEGER;
    } else {
        type_of_symbol(s, pointee, target, line);
    }
    pointee->flags |= (target->flags & SYM_ZSTRING ? AST_ZSTRING : 0)
                      | (target->flags & SYM_READONLY ? AST_READONLY : 0);
    pointee->symbol = (symbol_t *)target;
    typed->op       = TOK_PTR;
    typed->c        = pointee;
}

/**
 * Gives a node with a type the one a symbol has: a TYPE's (an ENUM's is
 * INTEGER with its name, an alias's what it stands for), or a variable's,
 * array's elements', parameter's or field's as declared (a pointer's:
 * type_of_target).
 *
 * @param s      the analysis
 * @param typed  the node
 * @param sym    the symbol
 * @param line   where it is written
 */
static void type_of_symbol(semantic_t *s, ast_node_t *typed, const symbol_t *sym, uint32_t line) {
    bool fixed = sym->node && sym->node->op == TOK_STRING && sym->node->c;
    if (sym->kind != SYM_TYPE && sym->target) {
        type_of_target(s, typed, sym->target, line);
    } else if (sym->kind == SYM_TYPE && sym->node && sym->node->kind == AST_TYPE
               && sym->node->op != TOK_NONE) {
        copy_type(typed, sym->node); /* an alias */
    } else if (sym->kind == SYM_TYPE || sym->type == TYPE_RECORD) {
        ast_node_t *name = ast_new(s->arena, AST_NAME, line);
        name->symbol     = (symbol_t *)(sym->kind == SYM_TYPE ? sym : sym->record);
        name->text       = name->symbol->name;
        name->length     = name->symbol->length;
        typed->op        = (name->symbol->flags & SYM_ENUM) ? TOK_INTEGER : TOK_IDENTIFIER;
        typed->c         = name;
    } else if (fixed || (sym->node && semantic_enum(sym->node))) {
        copy_type(typed, sym->node); /* STRING * n, ZSTRING * n, an ENUM */
    } else {
        typed->op = sym->type == TYPE_STRING    ? TOK_STRING
                    : sym->declared != TOK_NONE ? sym->declared
                                                : TOK_DOUBLE;
        typed->c  = NULL;
    }
}

/**
 * Gives a node with a type the one an expression's value has, checked: a
 * string literal is a ZSTRING * n of its characters and the NUL, as in
 * fbc; a record its TYPE; a value of an ENUM that ENUM.
 *
 * @param s      the analysis
 * @param typed  the node
 * @param value  the expression, resolved
 */
static void type_of_value(semantic_t *s, ast_node_t *typed, ast_node_t *value) {
    basic_type_t    type = check_expression(s, value);
    const symbol_t *of   = enum_of(value);
    typed->c             = NULL;
    if (of) {
        type_of_symbol(s, typed, of, value->line);
    } else if (value->target) {
        type_of_target(s, typed, value->target, value->line); /* TYPEOF(@n) */
    } else if (type == TYPE_RECORD) {
        typed->op        = TOK_IDENTIFIER;
        typed->c         = ast_new(s->arena, AST_NAME, value->line);
        typed->c->symbol = (symbol_t *)value->symbol->record;
        typed->c->text   = value->symbol->record->name;
        typed->c->length = value->symbol->record->length;
    } else if (type == TYPE_STRING && value->kind == AST_STRING) {
        typed->op = TOK_STRING;
        typed->flags |= AST_ZSTRING;
        typed->c          = ast_new(s->arena, AST_NUMBER, value->line);
        typed->c->number  = value->length + 1;
        typed->c->numeric = TOK_INTEGER;
    } else {
        typed->op = type == TYPE_STRING ? TOK_STRING : numeric_keyword(value);
    }
}

/**
 * Gives TYPEOF(s) * n its length: a string of another length, as in fbc
 * (SYNTAX for any other type).
 *
 * @param s       the analysis
 * @param typed   the node, its TYPEOF resolved
 * @param length  the length's expression, or NULL
 */
static void new_length(semantic_t *s, ast_node_t *typed, ast_node_t *length) {
    if (length && typed->op != TOK_STRING) {
        semantic_raise(s, BASIC_ERR_SYNTAX, length->line);
    }
    if (length) {
        typed->c = length;
    }
}

/**
 * Gives a TYPEOF the type a declaration has as written, before
 * resolve_symbols: TYPEOF(name) in a procedure's signature, of a DIM, VAR
 * or CONST above it (collect_procedures).
 *
 * @param s      the analysis
 * @param typed  the node, its type TOK_TYPEOF
 * @param decl   the declaration's DECL, with a type written
 */
void resolve_typeof_as(semantic_t *s, ast_node_t *typed, const ast_node_t *decl) {
    ast_node_t *length = typed->c->b;
    copy_type(typed, decl);
    new_length(s, typed, length);
}

/**
 * Whether an expression names nothing: literals, operators and
 * conversions to a keyword's type only.
 *
 * @param node  the expression, or NULL
 * @return      true if it does
 */
static bool names_nothing(const ast_node_t *node) {
    if (!node) {
        return true;
    }
    switch (node->kind) {
    case AST_NUMBER:
    case AST_STRING:
        return true;
    case AST_UNARY:
    case AST_BINARY:
        return names_nothing(node->a) && names_nothing(node->b);
    case AST_CONVERT:
        return !node->c && node->op != TOK_TYPEOF && !node->b && names_nothing(node->a);
    default:
        return false;
    }
}

/**
 * Resolves a TYPEOF of an expression that names nothing, TYPEOF(1.5),
 * before resolve_symbols: in parameters, whose types collect_procedures
 * and collect_types compare. Any other waits for resolve_symbols.
 *
 * @param s      the analysis
 * @param typed  the DECL, FUNCTION or other node with the type
 */
void resolve_typeof_early(semantic_t *s, ast_node_t *typed) {
    if (typed->op != TOK_TYPEOF || !names_nothing(typed->c->a)) {
        return;
    }
    ast_node_t *length = typed->c->b;
    typed->flags &= ~AST_ZSTRING;
    type_of_value(s, typed, typed->c->a);
    new_length(s, typed, length);
}

/**
 * Resolves TYPEOF(...): a TYPE's or ENUM's name, Type.field, or a
 * variable, array (its elements) or field stands for its type as
 * declared; any other expression for its value's (type_of_value).
 *
 * @param r      the pass
 * @param typed  the DECL, CONVERT or other node, its type TOK_TYPEOF
 */
static void resolve_typeof(resolver_t *r, ast_node_t *typed) {
    ANALYZER_ASSUME(typed->c); /* a TYPEOF keeps its expression there until resolved */
    ast_node_t       *value  = typed->c->a;
    ast_node_t       *length = typed->c->b;
    symbol_t         *field;
    const ast_node_t *name = named_type(r, value, &field);
    typed->flags &= ~AST_ZSTRING;
    if (name || field) {
        type_of_symbol(r->s, typed, name ? name->symbol : field, value->line);
    } else {
        ast_walk(&r->base, value);
        const symbol_t *sym =
            value->kind == AST_NAME || value->kind == AST_MEMBER ? value->symbol : NULL;
        if (sym && (sym->kind == SYM_VARIABLE || sym->kind == SYM_ARRAY)) {
            type_of_symbol(r->s, typed, sym, value->line);
        } else {
            type_of_value(r->s, typed, value);
        }
    }
    new_length(r->s, typed, length);
}

/**
 * Gives a symbol the type its node has once a TYPEOF in it is resolved:
 * a field's, a FUNCTION's result.
 *
 * @param r    the pass
 * @param sym  the symbol
 * @param node  its DECL, FUNCTION or DECLARE
 */
static void retype(resolver_t *r, symbol_t *sym, const ast_node_t *node) {
    sym->type = semantic_keyword_type(node->op);
    pointer_give_type(r->s, sym, node);
}

/**
 * Resolves a TYPEOF in a SUB's, FUNCTION's or DECLARE's result, which
 * collect_procedures left as it is: the procedure gets the type, which
 * must be its DECLARE's (RETURN TYPE HERE DOES NOT MATCH DECLARE
 * PROTOTYPE, as fbc says).
 *
 * @param r     the pass
 * @param node  the SUB, FUNCTION or DECLARE
 */
static void resolve_result(resolver_t *r, ast_node_t *node) {
    symbol_t *sym = node->symbol;
    if (node->op != TOK_TYPEOF && (!sym || sym->declared != TOK_TYPEOF)) {
        return;
    }
    if (node->op == TOK_TYPEOF) {
        resolve_typeof(r, node);
    }
    if (sym && sym->prototype && sym->node == node
        && (sym->declared != node->op || sym->record != semantic_record(r->s, node))) {
        semantic_raise(r->s, BASIC_ERR_RETURN_TYPE_MISMATCH, node->line);
    }
    if (sym) {
        retype(r, sym, node);
    }
}

/**
 * Takes a SIZEOF's or LEN's operand for a type where it names one
 * (named_type): the node then has the type, or the field as its symbol.
 * An operation that starts with one, Type.field + 1, is EXPECTED ')', as
 * fbc has read the type when it meets the operator.
 *
 * @param r        the pass
 * @param node     the SIZEOF, or LEN's BUILTIN
 * @param operand  the operand
 * @return         true if it was taken for a type
 */
static bool size_of_type_named(resolver_t *r, ast_node_t *node, const ast_node_t *operand) {
    symbol_t         *field;
    const ast_node_t *first = operand;
    while (first->kind == AST_BINARY) {
        first = first->a;
    }
    if (first != operand && first->kind == AST_MEMBER && (named_type(r, first, &field) || field)) {
        semantic_raise(r->s, BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, operand->line);
    }

    ast_node_t *name = named_type(r, operand, &field);
    if (!name && !field) {
        return false;
    }
    *node        = (ast_node_t){ .kind = AST_SIZEOF, .line = node->line, .next = node->next };
    node->op     = name ? TOK_IDENTIFIER : TOK_NONE;
    node->c      = name;
    node->symbol = field;
    return true;
}

/**
 * Resolves SIZEOF: a type as written (the CONSTs of its length, its TYPE),
 * or an operand that names a type (size_of_type_named), else the
 * expression.
 *
 * @param r     the pass
 * @param node  the SIZEOF
 */
static void resolve_sizeof(resolver_t *r, ast_node_t *node) {
    if (!node->a) {
        resolve_length(r, node);
        semantic_record(r->s, node);
        return;
    }
    if (!size_of_type_named(r, node, node->a)) {
        ast_walk(&r->base, node->a);
    }
}

/**
 * Makes TYPE<name>(value), where name stands for a type that is no TYPE
 * (an alias of INTEGER, an ENUM), what TYPE<INTEGER> value is: a
 * conversion as a starting value. One value it takes (EXPECTED
 * EXPRESSION for none, EXPECTED ')' for more).
 *
 * @param r     the pass
 * @param node  the RECORD, which becomes a CONVERT
 */
static void record_as_conversion(resolver_t *r, ast_node_t *node) {
    if (!node->a) {
        semantic_raise(r->s, BASIC_ERR_EXPECTED_EXPRESSION, node->line);
    }
    if (node->a->next) {
        semantic_raise(r->s, BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, node->line);
    }
    node->kind  = AST_CONVERT;
    node->flags = (node->flags & (AST_ZSTRING | AST_READONLY)) | AST_INITIALIZER;
    resolve_length(r, node);
    ast_walk(&r->base, node->a);
}

/**
 * Resolves IIF. It stands for the record of a value that is one, for
 * fields after it (check_types checks the other is alike).
 *
 * @param r     the resolver
 * @param node  the IIF
 */
static void resolve_iif(resolver_t *r, ast_node_t *node) {
    ast_walk(&r->base, node->a);
    ast_walk(&r->base, node->b);
    ast_walk(&r->base, node->c);
    const symbol_t *yes = node->b->symbol, *no = node->c->symbol;
    node->symbol = (symbol_t *)(yes && yes->record ? yes : no && no->record ? no : NULL);
}

/**
 * Resolves IS: its record, and the TYPE it names, if it names one
 * (check_types tells what is wrong in fbc's order).
 *
 * @param r     the pass
 * @param node  the IS
 */
static void resolve_is(resolver_t *r, ast_node_t *node) {
    ast_walk(&r->base, node->a);
    const ast_node_t *name = node->c;
    if (name) {
        node->symbol = semantic_type(r->s, name);
    }
}

/**
 * Raises fbc's error for a statement that starts with a variable but is no
 * assignment ("x 1", "a(1)(2) = 3"), which fbc reads as one: CANNOT MODIFY
 * A CONSTANT for a CONST, ARRAY NOT DIMENSIONED for indexes after a scalar
 * (or a "(" the source was stopped after: semantic_again), else EXPECTED
 * '=' (x() too, as fbc says); an array the source was stopped in has the
 * parse error.
 *
 * @param r     the pass
 * @param node  the CALL
 * @param sym   the variable, array or CONST it names
 */
__attribute__((noreturn)) static void variable_statement(resolver_t *r, const ast_node_t *node,
                                                         const symbol_t *sym) {
    if (sym->kind == SYM_CONST) {
        semantic_raise_early(r->s, BASIC_ERR_CANNOT_MODIFY_CONSTANT, node->line);
    }
    bool indexed = (node->flags & AST_PARENS) && node->a;
    if (sym->kind == SYM_VARIABLE && (indexed || (node->flags & AST_HALTED))) {
        semantic_raise_early(r->s, BASIC_ERR_ARRAY_NOT_DIMENSIONED, node->line); /* not x() */
    }
    if (sym->kind == SYM_ARRAY && (node->flags & AST_HALTED)) {
        semantic_raise(r->s, BASIC_ERR_EXPECTED_EQUAL, node->line); /* a(: the parse error */
    }
    semantic_raise_early(r->s, BASIC_ERR_EXPECTED_EQUAL, node->line);
}

static void call_symbol(resolver_t *r, ast_node_t *node, symbol_t *sym);

/**
 * Resolves a statement that calls a SUB (or a FUNCTION, whose value is
 * then not used). One of a run-time FUNCTION's name, which the program
 * does not have, is that FUNCTION's call: a COMMAND of its keyword.
 *
 * @param r     the pass
 * @param node  the CALL
 */
static void resolve_call(resolver_t *r, ast_node_t *node) {
    symbol_t *sym = lookup(r, node);
    if (!sym && runtime_name(node)) {
        node->kind = AST_COMMAND; /* left("A", 1): a run-time FUNCTION's value not used */
        node->op   = runtime_name(node);
        return;
    }
    call_symbol(r, node, sym);
}

/**
 * Checks a statement that calls what a name stands for: a SUB, or a
 * FUNCTION whose value is then not used; anything else is fbc's error.
 *
 * @param r     the pass
 * @param node  the CALL
 * @param sym   what its name stands for, or NULL for nothing
 */
static void call_symbol(resolver_t *r, ast_node_t *node, symbol_t *sym) {
    if (sym && sym->kind == SYM_NAMESPACE) {
        semantic_raise(r->s, BASIC_ERR_EXPECTED_PERIOD, node->line);
    }
    if (sym && (node->flags & AST_PARENS) && calls_through(sym)) {
        ast_node_t *callee = ast_new(r->s->arena, AST_NAME, node->line);
        callee->text       = node->text;
        callee->length     = node->length;
        callee->symbol     = sym;
        node->symbol       = (symbol_t *)sym->target;
        node->kind         = AST_INDIRECT; /* f(1): a call through a procedure pointer */
        node->b            = callee;
        node->flags |= AST_ALONE;
        return;
    }
    if (sym && (sym->kind == SYM_VARIABLE || sym->kind == SYM_ARRAY || sym->kind == SYM_CONST)) {
        variable_statement(r, node, sym);
    }
    if (!sym) {
        semantic_raise(r->s, BASIC_ERR_VARIABLE_NOT_DECLARED, node->line); /* as fbc: x, x 1 */
    }
    if (sym->kind != SYM_SUB && sym->kind != SYM_FUNCTION) {
        semantic_raise(r->s, BASIC_ERR_SYNTAX, node->line);
    }
    if (!(node->flags & AST_PARENS) && node->a && sym->parameters == 0
        && !(sym->flags & SYM_OVERLOADED)) {
        semantic_raise(r->s, BASIC_ERR_EXPECTED_END_OF_LINE, node->line); /* s 1 */
    }
    expect_count(r, sym, node);
    node->symbol = sym;
}

/**
 * Resolves a NAME's indexes or arguments: a FUNCTION's are all needed
 * (ARGUMENT COUNT MISMATCH if a list ends short), an array's not.
 *
 * @param r     the pass
 * @param node  the NAME, resolved
 */
static void name_arguments(resolver_t *r, ast_node_t *node) {
    const symbol_t *sym = node->symbol;
    if (sym && (sym->kind == SYM_FUNCTION || sym->kind == SYM_SUB)) {
        resolve_arguments(r, node->a, sym->parameters, BASIC_ERR_ARGUMENT_COUNT_MISMATCH);
    } else {
        resolve_arguments(r, node->a, 0, 0);
    }
    ast_walk(&r->base, node->b);
    ast_walk(&r->base, node->c);
    ast_walk(&r->base, node->d);
}

/**
 * Whether every argument a call leaves out has a value to stand in for
 * it: a built-in whose optional parameters (from min on, or written in
 * small letters) may be left out anywhere (BUILTIN_OMIT), as LOCATE(, 7),
 * FILEATTR(1, ) and CLEAR x, , 4.
 *
 * @param sig   the built-in's signature, or NULL
 * @param args  the arguments
 * @return      true if they all may be left out
 */
static bool omitted_optional(const builtin_t *sig, const ast_node_t *args) {
    if (!sig || !(sig->flags & BUILTIN_OMIT)) {
        return false;
    }
    uint32_t i = 0;
    for (; args; args = args->next, i++) {
        bool optional = i < sig->max && sig->args[i] >= 'a' && sig->args[i] <= 'z';
        if (args->kind == AST_OMITTED && i < sig->min && !optional) {
            return false;
        }
    }
    return true;
}

/**
 * Checks the arguments a built-in function's call leaves out, f(, 1), as
 * fbc does: one it parses itself reads none there (EXPECTED EXPRESSION).
 * A run-time procedure, or one of file.bi's, takes none (ARGUMENT COUNT MISMATCH, or EXPECTED
 * ')' for one without parameters), but for its optional parameters
 * (omitted_optional); an overloaded one passes over one left out at the
 * end, VAL("1", ), and fits no overload with another.
 *
 * @param r     the pass
 * @param node  the BUILTIN
 */
static void builtin_omitted(const resolver_t *r, ast_node_t *node) {
    ast_node_t *last = NULL, *before = NULL, *omitted = NULL;
    for (ast_node_t *arg = node->a; arg; arg = arg->next) {
        before  = last;
        last    = arg;
        omitted = arg->kind == AST_OMITTED && !omitted ? arg : omitted;
    }
    if (!omitted || omitted_optional(builtin_function(node->op), node->a)) {
        return;
    }

    token_type_t keyword = node->op;
    if ((keyword == TOK_UBOUND || keyword == TOK_LBOUND) && node->a == omitted) {
        semantic_raise_early(r->s, BASIC_ERR_EXPECTED_IDENTIFIER, node->line); /* the array's */
    }
    if (!token_runtime(keyword) && !token_file_bi(keyword)) {
        semantic_raise_early(r->s, BASIC_ERR_EXPECTED_EXPRESSION, node->line);
    }
    if (!token_overloaded(keyword)) {
        const builtin_t *sig = builtin_function(keyword);
        semantic_raise_early(r->s,
                             sig && sig->max == 0 ? BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS
                                                  : BASIC_ERR_ARGUMENT_COUNT_MISMATCH,
                             node->line);
    }
    if (omitted != last || !before) {
        semantic_raise_early(r->s, BASIC_ERR_NO_MATCHING_OVERLOAD, node->line);
    }
    before->next = NULL;
}

/**
 * Resolves a built-in function's arguments: fbc reads those it needs one
 * after the other, so a list that ends short is EXPECTED ','; one the
 * program overloads is the program's FUNCTION (runtime_overload).
 *
 * @param r     the pass
 * @param node  the BUILTIN
 */
static void builtin_arguments(resolver_t *r, ast_node_t *node) {
    const builtin_t *sig = builtin_function(node->op);
    if (!node->symbol) {
        builtin_omitted(r, node);
    }
    if (node->symbol) {
        resolve_arguments(r, node->a, node->symbol->parameters, BASIC_ERR_ARGUMENT_COUNT_MISMATCH);
    } else {
        resolve_arguments(r, node->a, sig ? sig->min : 0, BASIC_ERR_EXPECTED_COMMA);
    }
    ast_walk(&r->base, node->b);
    ast_walk(&r->base, node->c);
    ast_walk(&r->base, node->d);
}

/**
 * The scope of the namespace what comes before a "." names, without
 * resolving it: a name no member of the TYPE being resolved hides, of a
 * namespace seen here, or Outer.Inner, a namespace's inside another
 * (Space.name); or the main program's for "..", and for "." outside any
 * WITH (rule_with_record).
 *
 * @param r     the pass
 * @param node  what comes before the "."
 * @return      the scope, or NULL if it names none
 */
static scope_t *space_path(resolver_t *r, const ast_node_t *node) {
    if (node->a || (node->flags & AST_PARENS)) {
        return NULL;
    }
    if (node->kind == AST_MEMBER) {
        const scope_t  *outer = space_path(r, node->b);
        const symbol_t *inner = outer ? symbols_member(outer, node->text, node->length) : NULL;
        return inner && inner->kind == SYM_NAMESPACE ? inner->members : NULL;
    }
    if (node->kind == AST_NAME && node->length == 0) {
        bool with = symbols_lookup_here(r->scope, node->text, 0);
        return node->op == TOK_DOT || !with ? &r->s->symbols->main : NULL;
    }
    if (node->kind != AST_NAME || own_member(r, node)) {
        return NULL;
    }
    const symbol_t *sym = lookup(r, node);
    return sym && sym->kind == SYM_NAMESPACE ? sym->members : NULL;
}

/**
 * Makes Space.Type(arguments), a namespace's TYPE's constructor called,
 * the RECORD it makes, as Type(arguments) is.
 *
 * @param r     the pass
 * @param node  the MEMBER, made a NAME, which becomes the RECORD
 * @param type  the TYPE
 */
static void space_record(resolver_t *r, ast_node_t *node, symbol_t *type) {
    ast_node_t *name = ast_new(r->s->arena, AST_NAME, node->line);
    name->text       = node->text;
    name->length     = node->length;
    name->symbol     = type;
    node->kind       = AST_RECORD;
    node->op         = TOK_IDENTIFIER;
    node->c          = name;
}

/**
 * Makes a member of a namespace written Space.name its NAME, the symbol
 * found (UNDEFINED SYMBOL for none, as fbc says; so also for a variable
 * of the program's not SHARED, ..name, which fbc keeps in its main
 * procedure); a namespace or
 * TYPE (or ENUM) only where another "." follows (EXPECTED PERIOD ('.')
 * after a namespace, VARIABLE NOT DECLARED after a TYPE), but a TYPE's
 * constructor call, Space.Type(arguments), which becomes the record it
 * makes, as Type(arguments) does.
 *
 * @param r          the pass
 * @param node       the MEMBER
 * @param space      the namespace's scope (the main program's for ..name)
 * @param qualifier  true if another MEMBER follows it
 * @return           true if it became a RECORD, to resolve as one
 */
static bool space_member(resolver_t *r, ast_node_t *node, const scope_t *space, bool qualifier) {
    symbol_t *sym = symbols_member(space, node->text, node->length);
    bool      local =
        sym && (sym->kind == SYM_VARIABLE || sym->kind == SYM_ARRAY) && !(sym->flags & SYM_SHARED);
    if (!sym || local) {
        semantic_raise_early(r->s, BASIC_ERR_UNDEFINED_SYMBOL, node->line);
    }
    node->kind = AST_NAME;
    node->b    = NULL;
    if (sym->kind == SYM_TYPE && !qualifier && (node->flags & AST_PARENS)
        && semantic_initialized(sym)) {
        space_record(r, node, sym);
        return true;
    }
    if (sym->kind == SYM_TYPE || sym->kind == SYM_NAMESPACE) {
        if (!qualifier) {
            semantic_raise(r->s,
                           sym->kind == SYM_NAMESPACE ? BASIC_ERR_EXPECTED_PERIOD
                                                      : BASIC_ERR_VARIABLE_NOT_DECLARED,
                           node->line);
        }
        node->symbol = sym;
        return false;
    }
    use_name(r, node, overload_function(r, sym));
    name_arguments(r, node);
    return false;
}

/**
 * Resolves a statement that calls a namespace's SUB or FUNCTION,
 * Space.name [arguments]: it becomes a CALL of it, as if named alone.
 *
 * @param r     the pass
 * @param node  the CALL, its MEMBER in b
 * @return      true if it was one
 */
static bool space_call(resolver_t *r, ast_node_t *node) {
    const ast_node_t *member = node->b;
    const scope_t    *space  = member->kind == AST_MEMBER ? space_path(r, member->b) : NULL;
    if (!space) {
        return false;
    }
    symbol_t *sym = symbols_member(space, member->text, member->length);
    if (!sym) {
        semantic_raise_early(r->s, BASIC_ERR_UNDEFINED_SYMBOL, node->line);
    }
    node->text   = member->text;
    node->length = member->length;
    node->b      = NULL;
    call_symbol(r, node, sym);
    resolve_arguments(r, node->a, node->symbol->parameters, BASIC_ERR_ARGUMENT_COUNT_MISMATCH);
    return true;
}

/**
 * Checks a NAMESPACE where it stands: a name the scope it is in has for
 * anything else declared above it, a TYPE or a procedure included, is
 * DUPLICATED DEFINITION, as fbc says (anything below it is EXPECTED
 * PERIOD ('.'): semantic_expect_free_name).
 *
 * @param r     the pass
 * @param node  the NAMESPACE
 */
static void namespace_statement(resolver_t *r, const ast_node_t *node) {
    if (node->symbol) {
        node->symbol->flags |= SYM_DEFINED; /* USING may name it from here on */
    }
    for (const symbol_t *sym = r->scope->symbols; sym && node->length > 0; sym = sym->next) {
        if (sym->kind != SYM_NAMESPACE && symbols_named(sym, node->text, node->length)) {
            semantic_raise(r->s, BASIC_ERR_DUPLICATED_DEFINITION, node->line);
        }
    }
}

/**
 * Whether a namespace is opened above a line: its NAMESPACE statement is
 * reached already, and in the same file stands above the line (an
 * included file's lines are numbered in it, not after the file that
 * includes it).
 *
 * @param space  the namespace
 * @param line   the line
 * @return       true if it is
 */
static bool opened_above(const symbol_t *space, uint32_t line) {
    bool same_file = BASIC_LINE_FILE(space->line) == BASIC_LINE_FILE(line);
    return (space->flags & SYM_DEFINED) && !(same_file && space->line > line);
}

/**
 * Lets a scope, and every one inside it, name the members of the
 * namespaces a USING names alone (symbols_lookup). A name that is no
 * namespace, or one opened only below, is UNDEFINED SYMBOL, as fbc says;
 * collect_types, which replaces aliases before the errors are reported,
 * passes over it.
 *
 * @param s      the analysis
 * @param scope  the scope the USING stands in
 * @param node   the USING
 * @param quiet  true to pass over such a name
 */
void resolve_using(semantic_t *s, scope_t *scope, const ast_node_t *node, bool quiet) {
    for (const ast_node_t *name = node->a; name; name = name->next) {
        const symbol_t *space = semantic_namespace(s, name);
        bool            known = space && opened_above(space, name->line);
        if (!known && !quiet) {
            semantic_raise(s, BASIC_ERR_UNDEFINED_SYMBOL, name->line);
        }
        bool already = !known;
        for (const import_t *i = scope->imports; i; i = i->next) {
            already = already || i->space == space;
        }
        if (already) {
            continue;
        }

        /* The main program's lives as long as its symbols do; one
         * collect_types gives back lives as long as the analysis. */
        bool         lasting = scope == &s->symbols->main && !quiet;
        ast_arena_t *arena   = lasting ? s->symbols->arena : s->arena;
        import_t    *import  = ast_alloc(arena, sizeof(import_t), name->line);
        import->space        = space;
        import->next         = scope->imports;
        scope->imports       = import;
    }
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
            resolve_length(r, decl);
            if (decl->d || own_array_field(r, decl)) {
                redim_field(r, decl);
            } else {
                redim_name(r, decl, node->flags);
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
    case AST_ENUM:
        enum_statement(r, node);
        return false;
    case AST_NAMESPACE:
        namespace_statement(r, node);
        return false;
    case AST_USING:
        resolve_using(r->s, r->scope, node, false);
        return false;
    case AST_DECLARE:
        resolve_result(r, node);
        resolve_length(r, node);
        parameter_defaults(r, node, NULL); /* the rest is its definition's to resolve */
        collect_late_signature(r->s, node);
        return false;
    case AST_INPUT:
        r->inputs = node->b;
        return true;
    case AST_READ:
        r->inputs = node->a;
        return true;
    case AST_ASSIGN:
        r->assigned = node->a;
        if (node->op == TOK_EQUAL && names_result(r, node->a)) {
            node->kind = AST_RESULT;
            node->a    = node->b;
            node->b    = NULL;
            r->procedure->flags |= SYM_RESULT_SET;
        } else if (procedure_assign(r, node)) {
            return enter(v, node);
        }
        return true;
    case AST_RESULT:
        r->procedure->flags |= SYM_RESULT_SET;
        return true;
    case AST_NAME:
        if (own_name(r, node)) {
            return node->kind == AST_MEMBER ? enter(v, node) : true;
        }
        if (constructor_call(r, node)) {
            return enter(v, node);
        }
        resolve_name(r, node);
        name_arguments(r, node);
        return false;
    case AST_MEMBER: {
        bool           qualifier = r->qualifier;
        const scope_t *space     = space_path(r, node->b);
        r->qualifier             = false;
        if (space) {
            return space_member(r, node, space, qualifier) ? enter(v, node) : false;
        }
        if (node->b->kind == AST_BASE) {
            resolve_base(r, node->b);
        } else if (!type_name(r, node->b)) {
            r->qualifier = node->b->kind == AST_MEMBER; /* taken by it at once */
            ast_walk(v, node->b);
        }
        resolve_member(r, node, qualifier);
        resolve_arguments(r, node->a, 0, 0);
        return false;
    }
    case AST_RECORD:
        if (node->op != TOK_NONE && node->op != TOK_IDENTIFIER) {
            record_as_conversion(r, node); /* TYPE<an alias of INTEGER>(x) */
            return false;
        }
        if (node->c) {
            node->symbol = (symbol_t *)semantic_record(r->s, node);
        }
        ast_walk(v, node->a);
        return false;
    case AST_CALL:
        if (!node->b && token_keyword(node->text, node->length) == TOK_CONSTRUCTOR) {
            chain_call(r, node);
            return false;
        }
        if (!node->b && own_member(r, node)) {
            node->b         = ast_new(r->s->arena, AST_MEMBER, node->line);
            node->b->text   = node->text;
            node->b->length = node->length;
            node->b->b      = owner_node(r, node->line);
        }
        if (node->b && (space_call(r, node) || special_call(r, node))) {
            return false;
        }
        if (node->b) {
            ast_walk(v, node->a);
            ast_walk(v, node->b);
            if ((node->flags & AST_PARENS) && node->b->symbol && calls_through(node->b->symbol)) {
                node->kind = AST_INDIRECT; /* r.op(2): through the field's procedure pointer */
                node->flags |= AST_ALONE;
            }
            return false;
        }
        resolve_call(r, node);
        if (node->kind == AST_INDIRECT) {
            ast_walk(v, node->a);
            return false;
        }
        if (node->kind == AST_CALL) {
            resolve_arguments(r, node->a, node->symbol->parameters,
                              BASIC_ERR_ARGUMENT_COUNT_MISMATCH);
            return false;
        }
        return true;
    case AST_BASE:
        resolve_base(r, node);
        semantic_raise(r->s, BASIC_ERR_EXPECTED_PERIOD, node->line); /* no "." after it */
    case AST_BASE_INIT:
        base_init(r, node);
        return true;
    case AST_BUILTIN:
        if (node->op == TOK_LEN && node->a && !node->a->next
            && size_of_type_named(r, node, node->a)) {
            return false; /* LEN(Type) is SIZEOF(Type) */
        }
        runtime_overload(r, node);
        builtin_arguments(r, node);
        return false;
    case AST_SIZEOF:
        resolve_sizeof(r, node);
        return false;
    case AST_COMMAND:
        runtime_overload(r, node);
        return true;
    case AST_IS:
        resolve_is(r, node);
        return false;
    case AST_CONVERT:
        resolve_convert(r, node);
        return false;
    case AST_NEW:
        pointer_target(r->s, node); /* its type, where it is written */
        ast_walk(&r->base, node->d);
        ast_walk(&r->base, node->b);
        ast_walk(&r->base, node->a);
        return false;
    case AST_IIF:
        resolve_iif(r, node);
        return false;
    case AST_INDEX:
        expect_no_sub_index(r, node);
        return true;
    case AST_ADDRESS:
        if (node->a->kind == AST_STRING && node->op != TOK_PROCPTR) {
            resolve_literal(r->s, node);
            return false;
        }
        if (node->body && node->body->op == TOK_PTR) {
            resolve_length(r, node->body); /* PROCPTR(f, SUB(...)): its type, where written */
            pointer_target(r->s, node->body);
        }
        r->addressed = node->op == TOK_STRPTR ? NULL : node->a;
        bool named   = node->a->kind == AST_NAME || node->a->kind == AST_STRING; /* PROCPTR("f") */
        if (node->op == TOK_PROCPTR && named
            && (node->a->kind == AST_STRING || !lookup(r, node->a))) {
            semantic_raise(r->s, BASIC_ERR_UNDEFINED_SYMBOL, node->line); /* as fbc says */
        }
        return true;
    case AST_INDIRECT:
        resolve_indirect(r, node);
        return false;
    default:
        return true;
    }
}

/**
 * Gives a string literal whose address is taken (@"hi", STRPTR("hi")) a
 * place to be at, as fbc keeps a literal's text in the program: a global
 * ZSTRING * n of its characters and the NUL, of no name, which holds a
 * copy of the text (SYM_LITERAL) that pointer_address puts in it. The
 * ADDRESS takes its address instead, a ZSTRING PTR. check_types gives
 * one so to a literal a ZSTRING PTR parameter takes.
 *
 * @param s     the analysis
 * @param node  the ADDRESS, of a STRING
 */
void resolve_literal(semantic_t *s, ast_node_t *node) {
    const ast_node_t *literal = node->a;
    ast_arena_t      *arena   = s->symbols->arena; /* kept as the symbol is (at READY.) */

    /* The text, copied: a line typed at READY. goes, its globals stay. */
    ast_node_t *text = ast_new(arena, AST_STRING, literal->line);
    char       *at   = ast_alloc(arena, literal->length + 1, literal->line);
    memcpy(at, literal->text, literal->length);
    at[literal->length] = '\0';
    text->text          = at;
    text->length        = literal->length;

    symbol_t *sym = ast_alloc(arena, sizeof(symbol_t), literal->line);
    *sym          = (symbol_t){ .kind = SYM_VARIABLE, .line = literal->line };
    sym->type     = TYPE_STRING;
    sym->declared = TOK_STRING;
    sym->width    = literal->length + 1;
    sym->flags    = SYM_ZSTRING | SYM_LITERAL;
    sym->node     = text;
    symbols_give_slot(s->symbols, NULL, sym);

    node->a         = ast_new(s->arena, AST_NAME, literal->line);
    node->a->symbol = sym;
}

/**
 * Closes the scopes of procedures and FOR loops; a procedure's GOTOs are
 * checked then, as fbc does at its END.
 *
 * @param v     the pass
 * @param node  the node
 */
static void leave(ast_visitor_t *v, const ast_node_t *node) {
    resolver_t *r = (resolver_t *)v;
    if (node->kind == AST_SUB || node->kind == AST_FUNCTION) {
        validate_procedure_jumps(r->s, (ast_node_t *)node);
        pop(r);
        r->scope     = r->outside;
        r->s->scope  = r->scope == &r->s->symbols->main ? NULL : r->scope;
        r->procedure = NULL;
        r->s->within = NULL;
    } else if (node->kind == AST_FOR || node->kind == AST_WITH) {
        pop(r);
    }
}

/**
 * Opens a block's scope, with the TYPEs that stand in it. A procedure's
 * body shares the scope its parameters are in; a NAMESPACE's statements
 * are in the namespace's scope.
 *
 * @param v      the pass
 * @param owner  the statement the block belongs to
 * @param list   its statements
 */
static void enter_block(ast_visitor_t *v, const ast_node_t *owner, ast_node_t *list) {
    resolver_t *r = (resolver_t *)v;
    if (owner->kind == AST_NAMESPACE) {
        r->scope    = owner->symbol->members; /* its TYPEs are collected already */
        r->s->scope = r->scope;
        return;
    }
    if (owner->kind != AST_SUB && owner->kind != AST_FUNCTION) {
        push(r, false, owner->line);
    }
    collect_block_types(r->s, r->scope, list);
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
        pop((resolver_t *)v); /* a NAMESPACE's goes back to the scope it is in */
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
        s,
        &s->symbols->main,
        NULL,
        NULL,
        NULL,
        NULL,
        0,
        false,
        NULL
    };
    ast_walk(&r.base, program);
}
