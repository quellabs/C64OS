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
 * SUBs and FUNCTIONs stand only in the program itself (the parser sees to
 * that), so this pass needs no walk: the top-level list is all there is.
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
    bool special = node->flags & (AST_CONSTRUCTOR | AST_DESTRUCTOR | AST_PROPERTY);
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
 * Finds the member procedure a definition (SUB Type.name) is the body of.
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
        m->node      = node;
        node->symbol = m;
        return;
    }
    semantic_raise(s, BASIC_ERR_DECLARATION_OUTSIDE_CLASS, node->line);
}

/**
 * Runs the pass.
 *
 * @param s        the analysis
 * @param program  the program's statements
 */
void collect_procedures(semantic_t *s, ast_node_t *program) {
    for (ast_node_t *node = program; node; node = node->next) {
        if (node->kind != AST_SUB && node->kind != AST_FUNCTION) {
            continue;
        }
        if (node->d || (node->flags & AST_PROPERTY)) {
            add_member(s, node);
            continue;
        }
        if (symbols_find(s->symbols->main.symbols, node->text, node->length)) {
            semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, node->line);
        }

        /* The symbol keeps the node, for its parameters and labels. */
        symbol_kind_t kind = node->kind == AST_SUB ? SYM_SUB : SYM_FUNCTION;
        symbol_t     *sym  = symbols_add(s->symbols->arena, &s->symbols->main.symbols, node, kind);
        sym->node          = node;
        sym->parameters    = ast_list_count(node->a);
        sym->declared      = node->op;
        sym->type          = kind == SYM_FUNCTION ? semantic_keyword_type(node->op) : TYPE_NONE;
        sym->record        = semantic_record(s, node);
        node->symbol       = sym;
    }
}
