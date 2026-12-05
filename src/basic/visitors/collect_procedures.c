/*
 * The collect_procedures pass: enters every SUB and FUNCTION in the main
 * program's scope before anything else is resolved, since a program may
 * call them before (above) where they are written (docs/basic.md, "SUBs
 * and FUNCTIONs": "there is no DECLARE"). A name used twice is a
 * DUPLICATED DEFINITION.
 *
 * A member procedure's definition, SUB Type.name, is not entered: it is
 * found among the TYPE's (collect_types), by its name and parameters, and
 * becomes that one's body. DECLARATION OUTSIDE THE ORIGINAL NAMESPACE OR
 * CLASS if the TYPE declares none like it, DUPLICATED DEFINITION if it is
 * defined twice or a PROPERTY defines another kind of member procedure
 * (or the other way round), RETURN TYPE HERE DOES NOT MATCH DECLARE
 * PROTOTYPE for one whose result type differs. A TYPE that declares no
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
 * SUBs, FUNCTIONs and DECLAREs stand only in the program itself (the
 * parser and validate_placement see to that), so this pass needs no walk:
 * the top-level list is all there is.
 */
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
    symbol_t *type = name ? symbols_find(s->symbols->main.symbols, name->text, name->length) : NULL;
    if (type
        && (type->kind != SYM_TYPE || !(type->methods || type->constructors || type->destructor))) {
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
 * Whether a TYPE's member procedure is the one a definition is the body
 * of: of its name and parameters, and for a PROPERTY of its kind, getter
 * or setter (a constructor or destructor: of its parameters). A PROPERTY
 * defined as another kind of member procedure, or the other way round, is
 * DUPLICATED DEFINITION, as is a second definition; one with another
 * result type, or a FUNCTION for a SUB, RETURN TYPE HERE DOES NOT MATCH
 * DECLARE PROTOTYPE.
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
    if (m->kind != kind || m->declared != node->op
        || (!special && m->record != semantic_record(s, node))) {
        semantic_raise(s, BASIC_ERR_RETURN_TYPE_MISMATCH, node->line);
    }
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
 * Finds the member procedure a definition (SUB Type.name) is the body of.
 * One written STATIC must be declared STATIC (STATIC USED HERE, BUT NOT
 * ... IN THE DECLARE STATEMENT); one declared STATIC need not say so.
 *
 * @param s     the analysis
 * @param node  the SUB or FUNCTION, its TYPE's name in d
 */
static void add_member(semantic_t *s, ast_node_t *node) {
    const symbol_t *type = find_class(s, node);

    /* The one of that name, kind and parameters; for a constructor or
     * destructor, the one with those parameters. */
    bool      special = node->flags & (AST_CONSTRUCTOR | AST_DESTRUCTOR);
    symbol_t *list    = (node->flags & AST_CONSTRUCTOR)  ? type->constructors
                        : (node->flags & AST_DESTRUCTOR) ? type->destructor
                                                         : type->methods;
    for (symbol_t *m = list; m; m = m->next) {
        if (!defines(s, m, node, special)) {
            continue;
        }
        if ((node->flags & AST_STATIC) && !(m->flags & SYM_STATIC_MEMBER)) {
            semantic_raise(s, BASIC_ERR_STATIC_NOT_IN_DECLARE, node->line);
        }
        expect_virtual_as_declared(s, m, node);
        m->node      = node;
        node->symbol = m;
        expect_base_destructor(s, type, node);
        return;
    }
    semantic_raise(s, BASIC_ERR_DECLARATION_OUTSIDE_CLASS, node->line);
}

/**
 * Checks a definition against the DECLARE of its SUB or FUNCTION, in
 * fbc's order: the kind and result type, the parameters' count, each
 * parameter.
 *
 * @param s     the analysis
 * @param sym   the SUB or FUNCTION, as declared
 * @param node  the definition
 */
static void match_declare(semantic_t *s, const symbol_t *sym, const ast_node_t *node) {
    symbol_kind_t kind = node->kind == AST_SUB ? SYM_SUB : SYM_FUNCTION;
    if (sym->kind != kind || sym->declared != node->op || sym->record != semantic_record(s, node)) {
        semantic_raise(s, BASIC_ERR_RETURN_TYPE_MISMATCH, node->line);
    }
    if (sym->parameters != ast_list_count(node->a)) {
        semantic_raise(s, BASIC_ERR_ARGUMENT_COUNT_MISMATCH, node->line);
    }
    if (!semantic_same_parameters(s, sym->node->a, node->a)) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line);
    }
}

/**
 * Checks that an OPERATOR that is no member takes a record: as its one
 * operand, or as either of two.
 *
 * @param s     the analysis
 * @param node  the OPERATOR
 */
static void expect_record_parameter(semantic_t *s, const ast_node_t *node) {
    const ast_node_t *first  = node->a;
    const ast_node_t *second = first ? first->next : NULL;
    if ((first && semantic_record(s, first)) || (second && semantic_record(s, second))) {
        return;
    }
    semantic_raise(s, BASIC_ERR_NEED_UDT_PARAMETER, node->line);
}

/**
 * Enters an OPERATOR that is no member, or its DECLARE. A definition of
 * one declared with the same parameters becomes its body.
 *
 * @param s     the analysis
 * @param node  the SUB, FUNCTION or DECLARE
 */
static void add_operator(semantic_t *s, ast_node_t *node) {
    expect_record_parameter(s, node);
    for (symbol_t *sym = s->symbols->main.symbols; sym; sym = sym->next) {
        if (!(sym->flags & SYM_OPERATOR) || !symbols_named(sym, node->text, node->length)
            || !semantic_same_parameters(s, sym->node->a, node->a)) {
            continue;
        }
        if (node->kind == AST_DECLARE || sym->node->kind != AST_DECLARE) {
            semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, node->line);
        }
        match_declare(s, sym, node);
        sym->node    = node;
        node->symbol = sym;
        return;
    }

    bool      sub   = node->op == TOK_NONE;
    symbol_t *sym   = symbols_add(s->symbols->arena, &s->symbols->main.symbols, node,
                                  sub ? SYM_SUB : SYM_FUNCTION);
    sym->node       = node;
    sym->parameters = ast_list_count(node->a);
    sym->declared   = node->op;
    sym->type       = sub ? TYPE_NONE : semantic_keyword_type(node->op);
    sym->record     = semantic_record(s, node);
    sym->flags      = SYM_OPERATOR;
    node->symbol    = sym;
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
    token_type_t runtime = token_keyword(node->text, node->length, NULL);
    if (token_runtime(runtime) && !token_overloaded(runtime)) {
        semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, node->line);
    }
    symbol_t *sym = symbols_find(s->symbols->main.symbols, node->text, node->length);
    if (sym && node->kind != AST_DECLARE && (sym->kind == SYM_SUB || sym->kind == SYM_FUNCTION)
        && sym->node->kind == AST_DECLARE) {
        match_declare(s, sym, node);
        sym->node    = node;
        node->symbol = sym;
        return;
    }
    if (sym) {
        semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, node->line);
    }

    /* The symbol keeps the node, for its parameters and labels. */
    bool sub = node->kind == AST_SUB || (node->kind == AST_DECLARE && node->op == TOK_NONE);
    symbol_kind_t kind = sub ? SYM_SUB : SYM_FUNCTION;
    sym                = symbols_add(s->symbols->arena, &s->symbols->main.symbols, node, kind);
    sym->node          = node;
    sym->parameters    = ast_list_count(node->a);
    sym->declared      = node->op;
    sym->type          = kind == SYM_FUNCTION ? semantic_keyword_type(node->op) : TYPE_NONE;
    sym->record        = semantic_record(s, node);
    node->symbol       = sym;
}

/**
 * Runs the pass.
 *
 * @param s        the analysis
 * @param program  the program's statements
 */
void collect_procedures(semantic_t *s, ast_node_t *program) {
    for (ast_node_t *node = program; node; node = node->next) {
        if (node->kind != AST_SUB && node->kind != AST_FUNCTION && node->kind != AST_DECLARE) {
            continue;
        }
        if (!(node->flags & (AST_CONSTRUCTOR | AST_DESTRUCTOR))) {
            expect_concrete_records(s, node);
        }
        if (node->d || (node->flags & AST_PROPERTY)) {
            add_member(s, node);
        } else if (node->flags & AST_OPERATOR) {
            add_operator(s, node);
        } else {
            add_procedure(s, node);
        }
    }
}
