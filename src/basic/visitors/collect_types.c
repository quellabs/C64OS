/*
 * The collect_types pass: enters every TYPE ... END TYPE, with its fields,
 * in the main program's scope before anything else is resolved, so a TYPE
 * may be used above where it is written: in a SUB's parameters and a
 * FUNCTION's result as anywhere else (docs/basic.md, "Records").
 *
 * An alias, TYPE Score AS INTEGER, is another name for a type: wherever a
 * type is written with it, the tree gets what it stands for instead, so
 * the passes after this one never see it.
 *
 * A TYPE's member procedures (DECLARE SUB name) are entered with it, in a
 * list of their own, and so are its constructors and its destructor;
 * their definitions (SUB Type.name, CONSTRUCTOR Type) are found later
 * (collect_procedures). A TYPE whose records have a destructor to run, its
 * own or a field's, is marked SYM_DESTRUCTS. A field of a TYPE that has
 * constructors but none without arguments is TYPE OR CLASS HAS NO DEFAULT
 * CONSTRUCTOR.
 *
 * Errors: DUPLICATED DEFINITION for a name used twice, a field twice in
 * one TYPE, a member procedure named as a field, two of one name that
 * take the same arguments (a PROPERTY's getter and setter may), or a
 * PROPERTY named as another member procedure (two CASTs clash if they
 * give the same type); UNDEFINED TYPE for a field or alias whose type is
 * no TYPE;
 * RECURSIVE TYPE NOT ALLOWED for a TYPE that holds itself, through its
 * fields or theirs, as it would never end (FreeBASIC's rule), or an alias
 * that stands for itself. A member OPERATOR's head is checked as fbc
 * does (hCheckOpOvlParams): LET cannot take its TYPE BYVAL (CLONING
 * OPERATORS ... CAN'T TAKE A BYVAL ARG OF THE PARENT'S TYPE), CAST cannot
 * give its TYPE (PARAMETER AND RESULT CAN'T BE OF THE SAME TYPE), the
 * first parameter of FOR, STEP and NEXT is a record of the TYPE (INVALID
 * PARAMETER TYPE, IT MUST BE THE SAME AS THE PARENT TYPE/CLASS).
 *
 * TYPEs stand only in the program itself (the parser sees to that). The
 * bounds of array fields are resolved later, where the TYPE stands
 * (resolve_symbols), as they may name CONSTs.
 */
#include "basic/visitors/visitors.h"

typedef struct {
    ast_visitor_t base;
    semantic_t   *s;
    uint32_t      count; /* how many TYPEs: no chain of aliases is longer */
} aliases_t;

/**
 * Enters a TYPE in the main program's scope.
 *
 * @param s     the analysis
 * @param node  the TYPE
 */
static void add_type(semantic_t *s, ast_node_t *node) {
    if (symbols_find(s->symbols->main.symbols, node->text, node->length)) {
        semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, node->line);
    }
    symbol_t *sym = symbols_add(s->symbols->arena, &s->symbols->main.symbols, node, SYM_TYPE);
    sym->node     = node;
    sym->record   = sym; /* what a record made on the spot is a record of */
    node->symbol  = sym;
}

/**
 * The symbol flags for who may use a TYPE's member.
 *
 * @param decl  the field's DECL or the member procedure's DECLARE
 * @return      SYM_PRIVATE, SYM_PROTECTED or 0
 */
static uint32_t access_flags(const ast_node_t *decl) {
    return (decl->flags & AST_PRIVATE ? SYM_PRIVATE : 0)
           | (decl->flags & AST_PROTECTED ? SYM_PROTECTED : 0);
}

/**
 * Enters a TYPE's fields in its list, each with its place in a record;
 * its STATIC fields and CONSTs in another, each with a global slot. A
 * CONST's type is known once its value is resolved (resolve_symbols).
 *
 * @param s     the analysis
 * @param type  the TYPE's symbol
 */
static void add_fields(semantic_t *s, symbol_t *type) {
    for (ast_node_t *decl = type->node->a; decl; decl = decl->next) {
        if (symbols_find(type->fields, decl->text, decl->length)
            || symbols_find(type->statics, decl->text, decl->length)) {
            semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, decl->line);
        }

        /* A STATIC field or CONST is the TYPE's, in a global slot; any
         * other field is in every record, at its place. */
        bool          array = decl->flags & AST_ARRAY;
        bool          own   = decl->flags & (AST_STATIC | AST_CONSTANT);
        symbol_kind_t kind  = (decl->flags & AST_CONSTANT) ? SYM_CONST
                              : array                      ? SYM_ARRAY
                                                           : SYM_VARIABLE;
        symbol_t     *field =
            symbols_add(s->symbols->arena, own ? &type->statics : &type->fields, decl, kind);
        field->type       = semantic_keyword_type(decl->op);
        field->declared   = decl->op;
        field->record     = semantic_record(s, decl);
        field->dimensions = ast_list_count(decl->a);
        bool dynamic      = array && (!decl->a || !decl->a->b || (decl->flags & AST_REDIM_FIELD));
        field->flags      = dynamic ? SYM_DYNAMIC : 0;
        field->flags |= access_flags(decl) | (own ? SYM_STATIC_MEMBER : 0);
        field->owner = type;
        field->slot  = own ? s->symbols->globals++ : type->frame++;
        field->node  = decl;
        decl->symbol = field;
    }
}

/**
 * Whether a member procedure cannot have the name of another one of its
 * TYPE: a PROPERTY shares it with no other kind of member procedure, and
 * two that take the same parameters clash, unless one is a PROPERTY's
 * getter and the other its setter.
 *
 * @param s     the analysis
 * @param m     the one entered before, of the same name
 * @param decl  the new one's DECLARE
 * @return      true if they clash
 */
static bool clashes(semantic_t *s, const symbol_t *m, const ast_node_t *decl) {
    bool property = decl->flags & AST_PROPERTY;
    if (((m->flags & SYM_PROPERTY) != 0) != property) {
        return true;
    }
    if (decl->oper == TOK_CAST) {
        return m->declared == decl->op && m->record == semantic_record(s, decl);
    }
    bool getter = decl->op != TOK_NONE;
    return semantic_same_parameters(s, m->node->a, decl->a)
           && (!property || (m->kind == SYM_FUNCTION) == getter);
}

/**
 * Checks a member OPERATOR's head against its TYPE.
 *
 * @param s     the analysis
 * @param type  the TYPE's symbol
 * @param decl  its DECLARE
 */
static void check_member_operator(semantic_t *s, const symbol_t *type, const ast_node_t *decl) {
    const ast_node_t *first = decl->a;
    bool parent = first && first->op == TOK_IDENTIFIER && semantic_record(s, first) == type;
    switch (decl->oper) {
    case TOK_LET:
        if (parent && (first->flags & AST_BYVAL)) {
            semantic_raise(s, BASIC_ERR_CLONING_BYVAL, decl->line);
        }
        break;
    case TOK_CAST:
        if (semantic_record(s, decl) == type) {
            semantic_raise(s, BASIC_ERR_SAME_PARAMETER_AND_RESULT, decl->line);
        }
        break;
    case TOK_FOR:
    case TOK_STEP:
    case TOK_NEXT:
        if (first && !parent) {
            semantic_raise(s, BASIC_ERR_PARAMETER_NOT_PARENT, decl->line);
        }
        break;
    default:
        break;
    }
}

/**
 * Enters one member procedure, constructor or destructor in a list of its
 * TYPE's. Several in one list may have one name if each takes other
 * arguments (overloading); a TYPE has one destructor.
 *
 * @param s     the analysis
 * @param type  the TYPE's symbol
 * @param list  the list
 * @param decl  its DECLARE
 */
static void add_method(semantic_t *s, const symbol_t *type, symbol_t **list, ast_node_t *decl) {
    for (const symbol_t *m = *list; m; m = m->next) {
        if (symbols_named(m, decl->text, decl->length) && clashes(s, m, decl)) {
            semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, decl->line);
        }
    }

    /* The symbol keeps the DECLARE until the definition is found. */
    symbol_kind_t kind = decl->op == TOK_NONE ? SYM_SUB : SYM_FUNCTION;
    symbol_t     *m    = symbols_add(s->symbols->arena, list, decl, kind);
    m->node            = decl;
    m->parameters      = ast_list_count(decl->a);
    m->declared        = decl->op;
    m->type            = kind == SYM_FUNCTION ? semantic_keyword_type(decl->op) : TYPE_NONE;
    m->record          = semantic_record(s, decl);
    m->owner           = type;
    m->flags           = access_flags(decl);
    m->flags |= (decl->flags & AST_STATIC) ? SYM_STATIC_MEMBER : 0;
    decl->symbol = m;
    if (decl->flags & AST_CONSTRUCTOR) {
        m->flags |= SYM_CONSTRUCTOR;
        m->record = type; /* what it makes */
    }
    if (decl->flags & AST_PROPERTY) {
        m->flags |= SYM_PROPERTY;
    }
    if (decl->flags & AST_OPERATOR) {
        m->flags |= SYM_OPERATOR;
        check_member_operator(s, type, decl);
    }
}

/**
 * Enters a TYPE's member procedures, constructors and destructor.
 *
 * @param s     the analysis
 * @param type  the TYPE's symbol
 */
static void add_methods(semantic_t *s, symbol_t *type) {
    for (ast_node_t *decl = type->node->b; decl; decl = decl->next) {
        if (decl->flags & AST_CONSTRUCTOR) {
            add_method(s, type, &type->constructors, decl);
        } else if (decl->flags & AST_DESTRUCTOR) {
            add_method(s, type, &type->destructor, decl);
        } else {
            bool named = !(decl->flags & AST_OPERATOR); /* CAST may be a field's name too */
            if (named
                && (symbols_find(type->fields, decl->text, decl->length)
                    || symbols_find(type->statics, decl->text, decl->length))) {
                semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, decl->line);
            }
            add_method(s, type, &type->methods, decl);
        }
    }
}

/**
 * Whether a TYPE's records have a destructor to run: its own, or one of a
 * field's, which a TYPE's own implicit destructor then runs.
 *
 * @param type  the TYPE
 * @return      true if they do
 */
static bool destructs(const symbol_t *type) {
    if (type->destructor) {
        return true;
    }
    for (const symbol_t *f = type->fields; f; f = f->next) {
        if (f->record && destructs(f->record)) {
            return true;
        }
    }
    return false;
}

/**
 * Checks that every field of a TYPE with constructors can be made without
 * arguments, as its records are, and that the TYPE may use the
 * constructor and destructor its record fields are made and destroyed by
 * (... HAS NO PUBLIC ACCESS for a PRIVATE one).
 *
 * @param s     the analysis
 * @param type  the TYPE
 */
static void expect_field_records(semantic_t *s, const symbol_t *type) {
    s->within = type;
    for (const symbol_t *f = type->fields; f; f = f->next) {
        if (!f->record) {
            continue;
        }
        const symbol_t *ctor = symbols_default_constructor(f->record);
        if (f->record->constructors && !ctor) {
            semantic_raise(s, BASIC_ERR_NO_DEFAULT_CONSTRUCTOR, f->line);
        }
        semantic_access(s, ctor, BASIC_ERR_NO_ACCESS_TO_DEFAULT_CONSTRUCTOR, f->line);
        semantic_access(s, f->record->destructor, BASIC_ERR_NO_ACCESS_TO_DESTRUCTOR, f->line);
    }
    s->within = NULL;
}

/**
 * Whether a TYPE holds another, in its fields or in theirs.
 *
 * @param type   the TYPE
 * @param inner  the other TYPE
 * @param depth  how many TYPEs deep to look: as many as there are, as a
 *               chain of fields that does not come back to inner is never
 *               longer
 * @return       true if it does
 */
static bool holds(const symbol_t *type, const symbol_t *inner, uint32_t depth) {
    if (depth == 0) {
        return false;
    }
    for (const symbol_t *f = type->fields; f; f = f->next) {
        if (f->record == inner || (f->record && holds(f->record, inner, depth - 1))) {
            return true;
        }
    }
    return false;
}

/**
 * What a type as written stands for: itself, unless it names an alias,
 * which is followed to a keyword or a TYPE with fields.
 *
 * @param a      the walk
 * @param typed  the DECL, FUNCTION, RECORD or alias TYPE with the type
 * @return       the node that has the type in the end
 */
static const ast_node_t *unalias(const aliases_t *a, const ast_node_t *typed) {
    for (uint32_t depth = 0; typed->op == TOK_IDENTIFIER; depth++) {
        const ast_node_t *name = typed->c;
        const symbol_t   *sym = symbols_find(a->s->symbols->main.symbols, name->text, name->length);
        if (!sym || sym->kind != SYM_TYPE || sym->node->a) {
            break; /* a TYPE with fields, or none (UNDEFINED TYPE, later) */
        }
        if (depth > a->count) {
            semantic_raise(a->s, BASIC_ERR_RECURSIVE_TYPE, sym->node->line);
        }
        typed = sym->node;
    }
    return typed;
}

/**
 * Gives a node that has a type what an alias in it stands for.
 *
 * @param v     the walk
 * @param node  the node
 * @return      true: go on into its operands
 */
static bool replace_alias(ast_visitor_t *v, ast_node_t *node) {
    if (node->kind == AST_DECL || node->kind == AST_FUNCTION || node->kind == AST_RECORD
        || node->kind == AST_DECLARE) {
        const ast_node_t *typed = unalias((aliases_t *)v, node);
        node->op                = typed->op;
        node->c                 = typed->c;
    }
    return true;
}

/**
 * Replaces the aliases everywhere a type is written, after checking that
 * each stands for a type.
 *
 * @param s        the analysis
 * @param program  the program's statements
 * @param count    how many TYPEs it has
 */
static void replace_aliases(semantic_t *s, ast_node_t *program, uint32_t count) {
    aliases_t a = {
        { replace_alias, NULL, NULL, NULL },
        s, count
    };
    for (const ast_node_t *node = program; node; node = node->next) {
        if (node->kind == AST_TYPE && !node->a) {
            semantic_record(s, unalias(&a, node));
        }
    }
    ast_walk(&a.base, program);
}

/**
 * Runs the pass: first every TYPE's name, so fields may name TYPEs written
 * below them, then the aliases, then the fields, then the check that no
 * TYPE holds itself.
 *
 * @param s        the analysis
 * @param program  the program's statements
 */
void collect_types(semantic_t *s, ast_node_t *program) {
    uint32_t count = 0;
    for (ast_node_t *node = program; node; node = node->next) {
        if (node->kind == AST_TYPE) {
            add_type(s, node);
            count++;
        }
    }
    replace_aliases(s, program, count);

    for (const ast_node_t *node = program; node; node = node->next) {
        if (node->kind == AST_TYPE) {
            add_fields(s, node->symbol);
            add_methods(s, node->symbol);
        }
    }
    for (const ast_node_t *node = program; node; node = node->next) {
        if (node->kind == AST_TYPE && holds(node->symbol, node->symbol, count)) {
            semantic_raise(s, BASIC_ERR_RECURSIVE_TYPE, node->line);
        }
    }
    for (const ast_node_t *node = program; node; node = node->next) {
        if (node->kind == AST_TYPE && node->a) {
            expect_field_records(s, node->symbol);
            node->symbol->flags |= destructs(node->symbol) ? SYM_DESTRUCTS : 0;
        }
    }
}
