/*
 * The collect_procedures pass: enters every SUB and FUNCTION in the main
 * program's scope before anything else is resolved, since a program may
 * call them before (above) where they are written (docs/basic.md, "SUBs
 * and FUNCTIONs": "there is no DECLARE"). A name used twice is a
 * DUPLICATED DEFINITION, unless the first SUB or FUNCTION of it is written
 * OVERLOAD: then the others of the name overload it, each taking other
 * parameters, and a call chooses among them (check_types).
 *
 * A member procedure's definition, SUB Type.name, is not entered: it is
 * found among the TYPE's (collect_types), by its name and parameters, and
 * becomes that one's body. DECLARATION OUTSIDE THE ORIGINAL NAMESPACE OR
 * CLASS if the TYPE declares none like it, DUPLICATED DEFINITION if it is
 * defined twice or a PROPERTY defines another kind of member procedure
 * (or the other way round), RETURN TYPE HERE DOES NOT MATCH DECLARE
 * PROTOTYPE for one whose result type differs; a definition's ALIAS and
 * calling convention, if it is written with them, must be its DECLARE's
 * (linkage_matches). A TYPE that declares no
 * member procedure, constructor or destructor is no class to fbc, and
 * neither is a name that is no TYPE: SUB name.other is EXPECTED
 * END-OF-LINE (the name stops at the "."), FUNCTION name.other DEFAULT
 * TYPES OR SUFFIXES ARE ONLY VALID IN -LANG DEPRECATED OR FBLITE OR QB,
 * and a PROPERTY of one EXPECTED CLASS OR UDT IDENTIFIER, as is a
 * constructor or destructor of a TYPE that declares none.
 *
 * An OPERATOR that is no member is entered like a FUNCTION, but several
 * of one name may be, each taking other parameters; one that takes the
 * same as another is a DUPLICATED DEFINITION, whatever its result type.
 * One of its parameters must be a record (AT LEAST ONE PARAMETER MUST BE
 * A USER-DEFINED TYPE): the first of a sign or function, either of an
 * operator of two operands. A member OPERATOR's definition is found as
 * any member procedure's is; a CAST's by the type it gives.
 *
 * A SUB or FUNCTION may be declared first, DECLARE SUB name (...), and
 * defined later; the definition must match: RETURN TYPE HERE DOES NOT
 * MATCH DECLARE PROTOTYPE for another kind or result type, ARGUMENT COUNT
 * MISMATCH for other parameters' count, TYPE MISMATCH for a parameter of
 * another type or passed another way. A second DECLARE, or one after the
 * definition, is a DUPLICATED DEFINITION. One declared and never defined
 * cannot be called (check_types).
 *
 * A definition must say VIRTUAL or ABSTRACT only of one declared so, and
 * none may define one declared ABSTRACT. No procedure takes (BYVAL) or
 * gives a record of a TYPE with ABSTRACT member procedures nothing
 * overrides (UDT HAS UNIMPLEMENTED ABSTRACT METHODS).
 *
 * SUBs, FUNCTIONs and DECLAREs stand only in the program itself or in a
 * NAMESPACE (the parser and validate_placement see to that), so this pass
 * needs no walk: the top-level list and the namespaces' are all there is.
 * One in a namespace is entered in the namespace's scope; a definition
 * outside it, SUB Space.name, must have a DECLARE in it.
 */
#include "basic/numeric.h"
#include "basic/visitors/visitors.h"

/**
 * The class a member procedure's definition names: a TYPE that declares
 * member procedures, constructors or a destructor. For no such TYPE, the
 * error fbc gives for the kind of definition.
 *
 * @param s     the analysis
 * @param node  the definition
 * @return      the TYPE
 */
static symbol_t *find_class(semantic_t *s, const ast_node_t *node) {
    const ast_node_t *name = node->d;
    symbol_t         *type = name ? semantic_type(s, name) : NULL;
    if (type && !(type->methods || type->constructors || type->destructor)) {
        type = NULL;
    }

    /* A constructor or destructor needs a TYPE that declares one. */
    bool special = node->flags & (AST_CONSTRUCTOR | AST_DESTRUCTOR | AST_PROPERTY | AST_OPERATOR);
    if ((special && !type) || (type && (node->flags & AST_CONSTRUCTOR) && !type->constructors)
        || (type && (node->flags & AST_DESTRUCTOR) && !type->destructor)) {
        semantic_raise(s, BASIC_ERR_EXPECTED_CLASS_IDENTIFIER, node->line);
    }
    if (!type) {
        semantic_raise(s,
                       node->kind == AST_FUNCTION ? BASIC_ERR_DEFAULT_TYPES
                                                  : BASIC_ERR_EXPECTED_END_OF_LINE,
                       node->line);
    }
    return type;
}

/**
 * Checks a definition's ALIAS against its DECLARE's, where both have one,
 * as fbc does first (hCheckPrototype): ALIAS NAME HERE DOES NOT MATCH
 * ALIAS GIVEN IN DECLARE PROTOTYPE, the names compared as written.
 *
 * @param s         the analysis
 * @param declared  the DECLARE
 * @param node      the SUB or FUNCTION
 */
static void expect_same_alias(semantic_t *s, const ast_node_t *declared, const ast_node_t *node) {
    const ast_node_t *a = declared->b, *b = node->b;
    if (!a || !b || a->length == 0 || b->length == 0) {
        return;
    }
    bool same = a->length == b->length;
    for (uint32_t i = 0; same && i < a->length; i++) {
        same = a->text[i] == b->text[i];
    }
    if (!same) {
        semantic_raise(s, BASIC_ERR_ALIAS_MISMATCH, node->line);
    }
}

/**
 * Checks a definition's calling convention against its DECLARE's, as fbc
 * does after the result type: one written must be the DECLARE's, whose
 * own is STDCALL if it names none (fbc's default on 64-bit Windows); one
 * not written is the DECLARE's.
 *
 * @param s         the analysis
 * @param declared  the DECLARE
 * @param node      the SUB or FUNCTION
 */
static void expect_same_convention(semantic_t *s, const ast_node_t *declared,
                                   const ast_node_t *node) {
    if (!declared->b || !node->b || node->b->op == TOK_NONE) {
        return;
    }
    token_type_t wanted = declared->b->op == TOK_NONE ? TOK_STDCALL : declared->b->op;
    if (node->b->op != wanted) {
        semantic_raise(s, BASIC_ERR_CALLING_CONVENTION_MISMATCH, node->line);
    }
}

/**
 * Whether a procedure's definition gives a result CONST as its DECLARE
 * does, or neither does.
 *
 * @param sym   the procedure, as declared
 * @param node  its definition
 * @return      true if they agree
 */
static bool same_readonly(const symbol_t *sym, const ast_node_t *node) {
    return ((sym->flags & SYM_READONLY) != 0) == ((node->flags & AST_READONLY) != 0);
}

/**
 * Whether a TYPE's member procedure is the one a definition is the body
 * of: of its name and parameters, and for a PROPERTY of its kind, getter
 * or setter (a constructor or destructor: of its parameters). A PROPERTY
 * defined as another kind of member procedure, or the other way round, is
 * DUPLICATED DEFINITION, as is a second definition; one with another
 * result type (CONST or not included), or a FUNCTION for a SUB, RETURN
 * TYPE HERE DOES NOT MATCH DECLARE PROTOTYPE.
 *
 * @param s        the analysis
 * @param m        the member procedure
 * @param node     the SUB or FUNCTION
 * @param special  true for a constructor or destructor
 * @return         true if it is that one
 */
static bool defines(semantic_t *s, const symbol_t *m, const ast_node_t *node, bool special) {
    if (!special && !symbols_named(m, node->text, node->length)) {
        return false;
    }
    if (((m->flags & SYM_PROPERTY) != 0) != ((node->flags & AST_PROPERTY) != 0)) {
        semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, node->line);
    }

    symbol_kind_t kind = node->kind == AST_SUB ? SYM_SUB : SYM_FUNCTION;
    if (((m->flags & SYM_PROPERTY) && m->kind != kind)
        || !semantic_same_parameters(s, m->node->a, node->a)) {
        return false;
    }
    if (node->oper == TOK_CAST
        && (m->declared != node->op || m->record != semantic_record(s, node))) {
        return false; /* another CAST's */
    }
    if (m->node->kind != AST_DECLARE) {
        semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, node->line);
    }
    expect_same_alias(s, m->node, node);
    bool later = m->declared == TOK_TYPEOF || node->op == TOK_TYPEOF; /* resolve_result */
    if (m->kind != kind || (!later && m->declared != node->op)
        || (!special && !later && m->record != semantic_record(s, node))
        || !same_readonly(m, node)) {
        semantic_raise(s, BASIC_ERR_RETURN_TYPE_MISMATCH, node->line);
    }
    expect_same_convention(s, m->node, node);
    return true;
}

/**
 * Checks a member procedure's definition against its DECLARE as to
 * VIRTUAL and ABSTRACT: one written so must be declared so (VIRTUAL USED
 * HERE, BUT NOT THE IN THE DECLARE STATEMENT and the like; one declared
 * so need not say so), and one declared ABSTRACT has no body at all
 * (IMPLEMENTED BODY FOR AN ABSTRACT METHOD).
 *
 * @param s     the analysis
 * @param m     the member procedure, as declared
 * @param node  its definition
 */
static void expect_virtual_as_declared(semantic_t *s, const symbol_t *m, const ast_node_t *node) {
    if ((node->flags & AST_ABSTRACT) && !(m->flags & SYM_ABSTRACT)) {
        semantic_raise(s, BASIC_ERR_ABSTRACT_NOT_IN_DECLARE, node->line);
    }
    if ((node->flags & AST_VIRTUAL) && !(m->flags & SYM_VIRTUAL)) {
        semantic_raise(s, BASIC_ERR_VIRTUAL_NOT_IN_DECLARE, node->line);
    }
    if (m->flags & SYM_ABSTRACT) {
        semantic_raise(s, BASIC_ERR_ABSTRACT_BODY, node->line);
    }
}

/**
 * Checks that every parameter's type is known: a name that is no TYPE
 * is ILLEGAL SPECIFICATION, as fbc says of a parameter (elsewhere it is
 * EXPECTED IDENTIFIER, semantic_record).
 *
 * @param s     the analysis
 * @param node  the SUB, FUNCTION or DECLARE
 */
static void expect_parameter_types(semantic_t *s, const ast_node_t *node) {
    for (const ast_node_t *param = node->a; param; param = param->next) {
        if (param->op == TOK_IDENTIFIER && !semantic_type(s, param->c)) {
            semantic_raise(s, BASIC_ERR_ILLEGAL_SPECIFICATION, param->line);
        }
    }
}

/**
 * Checks that a procedure takes and gives no record of a TYPE with
 * ABSTRACT member procedures nothing overrides, as no such record can be
 * made: a parameter passed BYVAL, or the result.
 *
 * @param s     the analysis
 * @param node  the SUB, FUNCTION or DECLARE
 */
static void expect_concrete_records(semantic_t *s, const ast_node_t *node) {
    for (const ast_node_t *param = node->a; param; param = param->next) {
        if (!semantic_byref(param) && !(param->flags & AST_ARRAY)) {
            semantic_expect_concrete(s, semantic_record(s, param), node->line);
        }
    }
    semantic_expect_concrete(s, semantic_record(s, node), node->line);
}

/**
 * Checks that a destructor of a TYPE with a base may use the base's
 * destructor, which it runs at its END DESTRUCTOR, where fbc reports
 * ACCESSING BASE UDT'S PRIVATE DESTRUCTOR.
 *
 * @param s     the analysis
 * @param type  the TYPE
 * @param node  the definition
 */
static void expect_base_destructor(semantic_t *s, const symbol_t *type, const ast_node_t *node) {
    if (!(node->flags & AST_DESTRUCTOR) || !type->base) {
        return;
    }
    s->within = type;
    semantic_access(s, type->base->destructor, BASIC_ERR_NO_ACCESS_TO_BASE_DESTRUCTOR,
                    (uint32_t)node->number);
    s->within = NULL;
}

/**
 * Makes a procedure's definition the one its symbol stands for, in place
 * of its DECLARE, which it keeps: a call that leaves out an argument
 * passes the DECLARE's value for it, as in fbc, whatever the definition
 * says (symbols_parameter_default).
 *
 * @param sym   the procedure, as declared
 * @param node  its definition
 */
static void take_definition(symbol_t *sym, ast_node_t *node) {
    sym->prototype = sym->node;
    sym->node      = node;
    node->symbol   = sym;
}

/**
 * The list of its TYPE's a member procedure's definition is looked for
 * in: the constructors, the destructor or the member procedures.
 *
 * @param type  the TYPE
 * @param node  the definition
 * @return      the list's first symbol
 */
static symbol_t *member_list(const symbol_t *type, const ast_node_t *node) {
    return (node->flags & AST_CONSTRUCTOR)  ? type->constructors
           : (node->flags & AST_DESTRUCTOR) ? type->destructor
                                            : type->methods;
}

/**
 * Whether a definition must wait for resolve_symbols to find what it
 * defines (collect_late_signature): its parameters' types wait, or those
 * of one it may define do (SYM_LATE).
 *
 * @param list  the symbols it may define
 * @param node  the definition
 * @param any   true if any of the list may be it (a constructor), else
 *              only one of its name
 * @return      true if it must wait
 */
static bool waits(const symbol_t *list, const ast_node_t *node, bool any) {
    if (collect_late(node)) {
        return true;
    }
    for (const symbol_t *m = list; m; m = m->next) {
        if ((m->flags & SYM_LATE) && (any || symbols_named(m, node->text, node->length))) {
            return true;
        }
    }
    return false;
}

/**
 * Gives a definition that waits (waits) a symbol of its own until
 * resolve_symbols finds the one it defines: in no scope's list, with the
 * TYPE or the namespace's scope that resolve_symbols resolves it in.
 *
 * @param s      the analysis
 * @param node   the SUB or FUNCTION
 * @param owner  a member procedure's TYPE, else NULL
 * @param home   the namespace's scope for SUB Space.name, else NULL
 */
static void detach(semantic_t *s, ast_node_t *node, const symbol_t *owner, scope_t *home) {
    symbol_t *none = NULL;
    symbol_t *sym =
        symbols_add(s->symbols->arena, &none, node, node->op == TOK_NONE ? SYM_SUB : SYM_FUNCTION);
    sym->node       = node;
    sym->owner      = owner;
    sym->home       = home;
    sym->parameters = ast_list_count(node->a);
    sym->flags      = SYM_LATE;
    node->symbol    = sym;
}

/**
 * Checks a member procedure's definition against its DECLARE in what it
 * is. One written STATIC must be declared STATIC (STATIC USED HERE, BUT
 * NOT ... IN THE DECLARE STATEMENT); one declared STATIC need not say so.
 * CONST likewise: CONST SUB Type.name only for one declared CONST, which
 * stays CONST without it. One that runs before or after the program (SUB
 * Type.name() CONSTRUCTOR) must be STATIC: it has no record.
 *
 * @param s     the analysis
 * @param m     the member procedure, as declared
 * @param node  its definition
 */
static void expect_member_as_declared(semantic_t *s, const symbol_t *m, const ast_node_t *node) {
    if ((node->flags & (AST_STARTUP | AST_SHUTDOWN)) && !(m->flags & SYM_STATIC_MEMBER)) {
        semantic_raise(s, BASIC_ERR_SYNTAX, node->line);
    }
    if ((node->flags & AST_STATIC) && !(m->flags & SYM_STATIC_MEMBER)) {
        semantic_raise(s, BASIC_ERR_STATIC_NOT_IN_DECLARE, node->line);
    }
    if ((node->flags & AST_CONST_SELF) && !(m->flags & SYM_CONST_SELF)) {
        semantic_raise(s, BASIC_ERR_CONST_SELF_NOT_IN_DECLARE, node->line);
    }
    expect_virtual_as_declared(s, m, node);
}

/**
 * Makes a definition (SUB Type.name) the body of the member procedure it
 * defines: the one of that name, kind and parameters; for a constructor
 * or destructor, the one with those parameters.
 *
 * @param s     the analysis
 * @param type  the TYPE
 * @param node  the SUB or FUNCTION
 */
static void define_member(semantic_t *s, const symbol_t *type, ast_node_t *node) {
    bool special = node->flags & (AST_CONSTRUCTOR | AST_DESTRUCTOR);
    for (symbol_t *m = member_list(type, node); m; m = m->next) {
        if (defines(s, m, node, special)) {
            expect_member_as_declared(s, m, node);
            take_definition(m, node);
            expect_base_destructor(s, type, node);
            return;
        }
    }
    semantic_raise(s, BASIC_ERR_DECLARATION_OUTSIDE_CLASS, node->line);
}

/**
 * Finds the member procedure a definition (SUB Type.name) is the body of
 * (define_member), or, where parameters' types wait for resolve_symbols,
 * lets it find it then.
 *
 * @param s     the analysis
 * @param node  the SUB or FUNCTION, its TYPE's name in d
 */
static void add_member(semantic_t *s, ast_node_t *node) {
    const symbol_t *type    = find_class(s, node);
    bool            special = node->flags & (AST_CONSTRUCTOR | AST_DESTRUCTOR);
    if (waits(member_list(type, node), node, special)) {
        detach(s, node, type, NULL);
        return;
    }
    define_member(s, type, node);
}

/**
 * Whether a procedure's parameters have a type that waits for
 * resolve_symbols: TYPEOF of an expression with names in it, TYPEOF(n +
 * 1), which signature_typeof could not resolve. Its signature is
 * compared with others' once it is resolved (collect_late_signature).
 *
 * @param node  the SUB, FUNCTION or DECLARE
 * @return      true if it has one
 */
bool collect_late(const ast_node_t *node) {
    for (const ast_node_t *param = node->a; param; param = param->next) {
        if (param->op == TOK_TYPEOF) {
            return true;
        }
    }
    return false;
}

/**
 * Checks a definition against the DECLARE of its SUB or FUNCTION, in
 * fbc's order: the ALIAS, the kind and result type (CONST or not too),
 * the calling convention, the parameters' count, each parameter. Where
 * a parameter's type waits for resolve_symbols, the parameters are
 * compared then (SYM_LATE).
 *
 * @param s     the analysis
 * @param sym   the SUB or FUNCTION, as declared
 * @param node  the definition
 */
static void match_declare(semantic_t *s, symbol_t *sym, const ast_node_t *node) {
    symbol_kind_t kind = node->kind == AST_SUB ? SYM_SUB : SYM_FUNCTION;
    expect_same_alias(s, sym->node, node);
    bool later = sym->declared == TOK_TYPEOF || node->op == TOK_TYPEOF; /* resolve_result */
    if (sym->kind != kind
        || (!later && (sym->declared != node->op || sym->record != semantic_record(s, node)))
        || !same_readonly(sym, node)) {
        semantic_raise(s, BASIC_ERR_RETURN_TYPE_MISMATCH, node->line);
    }
    expect_same_convention(s, sym->node, node);
    if (sym->parameters != ast_list_count(node->a)) {
        semantic_raise(s, BASIC_ERR_ARGUMENT_COUNT_MISMATCH, node->line);
    }
    if (collect_late(sym->node) || collect_late(node)) {
        sym->flags |= SYM_LATE;
    } else if (!semantic_same_parameters(s, sym->node->a, node->a)) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line);
    }
}

/**
 * Checks that an OPERATOR that is no member takes a record or an ENUM:
 * as its one operand, or as either of two.
 *
 * @param s     the analysis
 * @param node  the OPERATOR
 */
static void expect_record_parameter(semantic_t *s, const ast_node_t *node) {
    const ast_node_t *first  = node->a;
    const ast_node_t *second = first ? first->next : NULL;
    if ((first && (semantic_record(s, first) || semantic_enum(first)))
        || (second && (semantic_record(s, second) || semantic_enum(second)))) {
        return;
    }
    semantic_raise(s, BASIC_ERR_NEED_UDT_PARAMETER, node->line);
}

/**
 * Makes a symbol for a SUB or FUNCTION, or its DECLARE, in the scope it is
 * declared in: the main program's, or a namespace's, which is then its
 * home (its body sees the namespace's members). The symbol keeps the node,
 * for its parameters and labels.
 *
 * @param s      the analysis
 * @param scope  the scope
 * @param node   the SUB, FUNCTION or DECLARE
 * @param flags  SYM_OVERLOADED for one that others of its name overload,
 *               SYM_OPERATOR for an OPERATOR
 */
static void enter_procedure(semantic_t *s, scope_t *scope, ast_node_t *node, uint32_t flags) {
    symbol_kind_t kind = node->op == TOK_NONE ? SYM_SUB : SYM_FUNCTION;
    symbol_t     *sym  = symbols_add(s->symbols->arena, &scope->symbols, node, kind);
    sym->home          = scope->space ? scope : NULL;
    sym->node          = node;
    sym->parameters    = ast_list_count(node->a);
    sym->declared      = node->op;
    sym->type          = kind == SYM_FUNCTION ? semantic_keyword_type(node->op) : TYPE_NONE;
    sym->record        = semantic_record(s, node);
    sym->flags         = flags | ((node->flags & AST_READONLY) ? SYM_READONLY : 0);
    sym->flags |= collect_late(node) ? SYM_LATE : 0;
    node->symbol = sym;
}

/**
 * Enters one more SUB or FUNCTION of a name others have: an OPERATOR, or
 * one of a name the first of which is written OVERLOAD (it need not be
 * again; SUBs and FUNCTIONs mix). Or else the body of one of them
 * declared. Each must take other parameters than the rest
 * (semantic_same_signature), whatever it gives: else DUPLICATED
 * DEFINITION, as in fbc, unless it is the definition of a DECLARE. One
 * whose parameters' types wait for resolve_symbols, or the others',
 * is compared then (collect_late_signature).
 *
 * @param s      the analysis
 * @param scope  the scope it is declared in
 * @param node   the SUB, FUNCTION or DECLARE
 * @param flags  SYM_OVERLOADED, or SYM_OPERATOR for an OPERATOR
 */
static void add_overload(semantic_t *s, scope_t *scope, ast_node_t *node, uint32_t flags) {
    bool late = collect_late(node);
    for (symbol_t *sym = scope->symbols; sym; sym = sym->next) {
        if ((sym->kind != SYM_SUB && sym->kind != SYM_FUNCTION)
            || (sym->flags & SYM_OPERATOR) != (flags & SYM_OPERATOR)
            || !symbols_named(sym, node->text, node->length) || late || (sym->flags & SYM_LATE)
            || !semantic_same_signature(s, sym->node->a, node->a)) {
            continue;
        }
        if (node->kind == AST_DECLARE || sym->node->kind != AST_DECLARE) {
            semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, node->line);
        }
        match_declare(s, sym, node);
        take_definition(sym, node);
        return;
    }
    enter_procedure(s, scope, node, flags);
}

/**
 * Finds the SUB or FUNCTION a list has of a name, past a namespace of the
 * name (which resolve_symbols checks), or anything else it has of it.
 *
 * @param list  the scope's symbols
 * @param node  the node with the name
 * @return      the symbol, or NULL if there is none
 */
static symbol_t *find_named(symbol_t *list, const ast_node_t *node) {
    for (symbol_t *sym = list; sym; sym = sym->next) {
        if (sym->kind != SYM_TYPE && sym->kind != SYM_NAMESPACE
            && symbols_named(sym, node->text, node->length)) {
            return sym;
        }
    }
    return NULL;
}

/**
 * Enters a SUB or FUNCTION, or its DECLARE; a definition of one declared
 * becomes its body. One named as a run-time procedure of FreeBASIC's is
 * one more overload of it if that is overloaded, else DUPLICATED
 * DEFINITION, as in fbc (token_runtime).
 *
 * @param s     the analysis
 * @param node  the SUB, FUNCTION or DECLARE
 */
static void add_procedure(semantic_t *s, ast_node_t *node) {
    token_type_t runtime = token_keyword(node->text, node->length);
    if (token_runtime(runtime) && !token_overloaded(runtime)) {
        semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, node->line);
    }

    /* One more of a name written OVERLOAD, or the body of a DECLARE. */
    semantic_expect_free_name(s, node, SEMANTIC_NAME_PROCEDURE);
    scope_t  *scope = semantic_scope(s);
    symbol_t *sym   = find_named(scope->symbols, node);
    bool      proc  = sym && (sym->kind == SYM_SUB || sym->kind == SYM_FUNCTION);
    if (proc && (sym->flags & SYM_OVERLOADED)) {
        add_overload(s, scope, node, SYM_OVERLOADED);
        return;
    }
    if (proc && node->kind != AST_DECLARE && sym->node->kind == AST_DECLARE) {
        match_declare(s, sym, node);
        take_definition(sym, node);
        return;
    }
    if (sym) {
        semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, node->line);
    }
    enter_procedure(s, scope, node, (node->flags & AST_OVERLOAD) ? SYM_OVERLOADED : 0);
}

/**
 * Makes a definition outside its namespace, SUB Space.name, the body of
 * the SUB or FUNCTION the namespace declares (DECLARE SUB name), of its
 * name and, among overloads, its parameters. One the namespace does not
 * declare is DECLARATION OUTSIDE THE ORIGINAL NAMESPACE OR CLASS, as fbc
 * says; one defined already, DUPLICATED DEFINITION.
 *
 * @param s        the analysis
 * @param members  the namespace's scope
 * @param node     the SUB or FUNCTION
 */
static void define_outside(semantic_t *s, const scope_t *members, ast_node_t *node) {
    for (symbol_t *sym = members->symbols; sym; sym = sym->next) {
        if ((sym->kind != SYM_SUB && sym->kind != SYM_FUNCTION) || (sym->flags & SYM_OPERATOR)
            || !symbols_named(sym, node->text, node->length)) {
            continue;
        }
        if ((sym->flags & SYM_OVERLOADED) && !semantic_same_signature(s, sym->node->a, node->a)) {
            continue;
        }
        if (sym->node->kind != AST_DECLARE) {
            semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, node->line);
        }
        match_declare(s, sym, node);
        take_definition(sym, node);
        return;
    }
    semantic_raise(s, BASIC_ERR_DECLARATION_OUTSIDE_CLASS, node->line);
}

/**
 * Finds the SUB or FUNCTION a definition outside its namespace is the body
 * of (define_outside), or, where parameters' types wait for
 * resolve_symbols, lets it find it then.
 *
 * @param s      the analysis
 * @param space  the namespace
 * @param node   the SUB or FUNCTION
 */
static void add_outside(semantic_t *s, const symbol_t *space, ast_node_t *node) {
    if (waits(space->members->symbols, node, false)) {
        detach(s, node, NULL, space->members);
        return;
    }
    define_outside(s, space->members, node);
}

/**
 * The namespace a definition outside it names, SUB Space.name: one that is
 * no TYPE's member procedure, constructor, destructor, PROPERTY or
 * OPERATOR.
 *
 * @param s     the analysis
 * @param node  the SUB, FUNCTION or DECLARE
 * @return      the namespace, or NULL if it names none
 */
static const symbol_t *outside_of(semantic_t *s, const ast_node_t *node) {
    uint32_t special = AST_CONSTRUCTOR | AST_DESTRUCTOR | AST_PROPERTY | AST_OPERATOR;
    if (!node->d || (node->flags & special) || node->kind == AST_DECLARE) {
        return NULL;
    }
    return semantic_namespace(s, node->d);
}

/**
 * The declaration of a name above a statement in its list: the DECL of
 * the last DIM, STATIC, VAR or CONST of it there, or of the last CONST.
 *
 * @param list    the statements
 * @param stop    the statement
 * @param name    the NAME
 * @param consts  whether only a CONST counts
 * @return        the DECL, or NULL
 */
static const ast_node_t *declared_above(const ast_node_t *list, const ast_node_t *stop,
                                        const ast_node_t *name, bool consts) {
    const ast_node_t *found = NULL;
    for (const ast_node_t *node = list; node && node != stop; node = node->next) {
        bool variables = node->kind == AST_DIM || node->kind == AST_VAR;
        if (node->kind != AST_CONST && (consts || !variables)) {
            continue;
        }
        for (const ast_node_t *decl = node->a; decl; decl = decl->next) {
            if (!decl->d && symbols_same_name(decl->text, decl->length, name->text, name->length)) {
                found = decl;
            }
        }
    }
    return found;
}

/**
 * Resolves TYPEOF in a SUB's, FUNCTION's or DECLARE's signature before its
 * parameters are compared with others': of an expression that names
 * nothing, or of a variable or CONST declared above it with a type, as
 * fbc, reading the program once, sees it. Any other waits for
 * resolve_symbols.
 *
 * @param s      the analysis
 * @param list   the statements the procedure is in
 * @param node   the procedure
 * @param typed  its result or a parameter
 */
static void signature_typeof(semantic_t *s, const ast_node_t *list, const ast_node_t *node,
                             ast_node_t *typed) {
    resolve_typeof_early(s, typed);
    if (typed->op != TOK_TYPEOF || typed->c->a->kind != AST_NAME || typed->c->a->b) {
        return;
    }
    const ast_node_t *decl = declared_above(list, node, typed->c->a, false);
    if (decl && decl->op != TOK_NONE && decl->op != TOK_TYPEOF) {
        resolve_typeof_as(s, typed, decl);
    }
}

/**
 * Sizes INTEGER<B> or UINTEGER<B> in a signature before its parameters
 * are compared with others', B a CONST above it whose value is a number
 * written there, as fbc, reading the program once, knows it: INTEGER<B>
 * with B = 16 is a SHORT. Any other waits for resolve_symbols, which
 * raises the errors.
 *
 * @param list   the statements the procedure is in
 * @param node   the procedure
 * @param typed  its result or a parameter
 */
static void signature_bits(const ast_node_t *list, const ast_node_t *node, ast_node_t *typed) {
    const ast_node_t *bits = typed->c && typed->c->kind == AST_BITS ? typed->c->a : NULL;
    if (!bits || bits->kind != AST_NAME || bits->a || bits->b) {
        return;
    }
    const ast_node_t *decl = declared_above(list, node, bits, true);
    double            value;
    if (!decl || !decl->b || !semantic_fold(decl->b, &value)) {
        return;
    }
    token_type_t sized = numeric_sized(value, typed->op == TOK_UINTEGER);
    if (sized != TOK_NONE) {
        typed->op = sized;
        typed->c  = NULL;
    }
}

/**
 * Enters a SUB, FUNCTION or DECLARE, or makes a definition the body of
 * the one it defines, looking from where it is declared: a definition
 * outside its namespace (SUB Space.name, SUB Space.Type.name) sees the
 * namespace's TYPEs in its parameters, as one inside does.
 *
 * @param s     the analysis
 * @param list  the statements it is in
 * @param node  the SUB, FUNCTION or DECLARE
 */
static void collect_procedure(semantic_t *s, const ast_node_t *list, ast_node_t *node) {
    const scope_t  *was   = s->scope;
    const symbol_t *space = outside_of(s, node);
    const symbol_t *owner = node->d && !space ? semantic_type(s, node->d) : NULL;
    if (space || (owner && owner->home)) {
        s->scope = space ? space->members : owner->home;
    }

    signature_typeof(s, list, node, node);
    signature_bits(list, node, node);
    for (ast_node_t *param = node->a; param; param = param->next) {
        signature_typeof(s, list, node, param); /* compared below */
        signature_bits(list, node, param);
    }
    expect_parameter_types(s, node);
    if (!(node->flags & (AST_CONSTRUCTOR | AST_DESTRUCTOR))) {
        expect_concrete_records(s, node);
    }
    if (space) {
        add_outside(s, space, node);
    } else if (node->d || (node->flags & AST_PROPERTY)) {
        add_member(s, node);
    } else if (node->flags & AST_OPERATOR) {
        /* An OPERATOR of a namespace's is found from anywhere, by its
         * operands, as the program's are. */
        expect_record_parameter(s, node);
        add_overload(s, &s->symbols->main, node, SYM_OPERATOR);
    } else {
        add_procedure(s, node);
    }
    s->scope = was;
}

/**
 * Collects the procedures of a list of statements, then of the NAMESPACEs
 * in it, each in its namespace's scope.
 *
 * @param s        the analysis
 * @param program  the statements
 */
static void collect_list(semantic_t *s, ast_node_t *program) {
    for (ast_node_t *node = program; node; node = node->next) {
        if (node->kind == AST_NAMESPACE) {
            const scope_t *was = s->scope;
            s->scope           = node->symbol->members;
            collect_list(s, node->body);
            s->scope = was;
        } else if (node->kind == AST_SUB || node->kind == AST_FUNCTION
                   || node->kind == AST_DECLARE) {
            collect_procedure(s, program, node);
        }
    }
}

/**
 * Takes a symbol out of its scope's list.
 *
 * @param scope  the scope
 * @param sym    the symbol
 */
static void drop_symbol(scope_t *scope, const symbol_t *sym) {
    for (symbol_t **at = &scope->symbols; *at; at = &(*at)->next) {
        if (*at == sym) {
            *at = sym->next;
            return;
        }
    }
}

/**
 * Settles two overloads found to take the same parameters once their
 * types are resolved, as add_overload does: the later one is the
 * definition of the first, a DECLARE, and its symbol goes, its labels
 * (collect_labels) with it; else it is DUPLICATED DEFINITION, as in fbc.
 *
 * @param s      the analysis
 * @param scope  the scope they are in
 * @param a      the one
 * @param b      the other
 */
static void late_pair(semantic_t *s, scope_t *scope, symbol_t *a, symbol_t *b) {
    symbol_t   *first = a->line <= b->line ? a : b;
    symbol_t   *later = first == a ? b : a;
    ast_node_t *node  = (ast_node_t *)later->node; /* its definition, to take */
    if (node->kind == AST_DECLARE || first->node->kind != AST_DECLARE) {
        semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, node->line);
        return;
    }
    match_declare(s, first, node);
    take_definition(first, node);
    first->labels = later->labels;
    drop_symbol(scope, later);
}

/**
 * Compares an overload or OPERATOR, its parameters resolved, with the
 * others of its name: the first of them that takes the same (late_pair).
 *
 * @param s     the analysis
 * @param sym   its symbol
 * @param node  the SUB, FUNCTION or DECLARE
 */
static void late_overload(semantic_t *s, symbol_t *sym, const ast_node_t *node) {
    scope_t *scope = sym->home ? sym->home : &s->symbols->main;
    for (symbol_t *other = scope->symbols; other; other = other->next) {
        if (other != sym && (other->kind == SYM_SUB || other->kind == SYM_FUNCTION)
            && !(other->flags & SYM_LATE)
            && (other->flags & SYM_OPERATOR) == (sym->flags & SYM_OPERATOR)
            && symbols_named(other, node->text, node->length)
            && semantic_same_signature(s, other->node->a, node->a)) {
            late_pair(s, scope, sym, other);
            return;
        }
    }
}

/**
 * Finds what a definition that waited (detach) defines: a member
 * procedure of its TYPE, or a SUB or FUNCTION of its namespace. It takes
 * the labels its own symbol has (collect_labels).
 *
 * @param s     the analysis
 * @param sym   its own symbol
 * @param node  the SUB or FUNCTION
 */
static void late_definition(semantic_t *s, const symbol_t *sym, ast_node_t *node) {
    if (sym->owner) {
        define_member(s, sym->owner, node);
    } else {
        define_outside(s, sym->home, node);
    }
    if (node->symbol != sym) {
        node->symbol->labels = sym->labels;
    }
}

/**
 * Compares a SUB's, FUNCTION's or DECLARE's parameters with others' once
 * resolve_symbols has resolved their types where it stands (SYM_LATE),
 * as fbc, reading the program once, does there: a definition with those
 * of its DECLARE (TYPE MISMATCH), one outside its TYPE or namespace with
 * those it may define (late_definition), a member procedure's DECLARE
 * with its TYPE's others, or an overload with the others of its name
 * resolved by then (late_pair). A node may get another symbol.
 *
 * @param s     the analysis
 * @param node  the SUB, FUNCTION or DECLARE, its parameters resolved
 */
void collect_late_signature(semantic_t *s, ast_node_t *node) {
    symbol_t *sym = node->symbol;
    if (!sym || !(sym->flags & SYM_LATE) || (sym->prototype && sym->node != node)) {
        return; /* a DECLARE's definition, still to come, compares them */
    }
    sym->flags &= ~SYM_LATE;
    if (sym->prototype) {
        if (!semantic_same_parameters(s, sym->prototype->a, node->a)) {
            semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line);
        }
        return;
    }
    if (node->kind != AST_DECLARE && (sym->owner || node->d)) {
        late_definition(s, sym, node);
        return;
    }
    if (sym->owner) {
        collect_late_method(s, node);
        return;
    }
    late_overload(s, sym, node);
}

/**
 * Runs the pass.
 *
 * @param s        the analysis
 * @param program  the program's statements
 */
void collect_procedures(semantic_t *s, ast_node_t *program) {
    collect_list(s, program);
}
