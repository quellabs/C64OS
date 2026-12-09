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
 * A TYPE that extends another (EXTENDS) gets its base, written above it
 * (the parser sees to that): the base's fields come first in its
 * records, and it inherits the base's knowing its TYPE (SYM_RTTI). A
 * member procedure with the name and parameters of a VIRTUAL one of the
 * nearest base that has one of the name overrides it, as in fbc
 * (symb-proc.bas, symbAddProcInternal): OVERRIDE HAS DIFFERENT RETURN
 * TYPE THAN OVERRIDDEN METHOD if its result differs, NOT OVERRIDING ANY
 * VIRTUAL METHOD for one written OVERRIDE that overrides none. At END
 * TYPE, fbc's checks of the constructor and destructor it would make
 * (symb-comp.bas): a base with constructors but none without arguments
 * cannot be made by them (MISSING DEFAULT CONSTRUCTOR IMPLEMENTATION ...
 * for a TYPE without constructors, MISSING UDT.CONSTRUCTOR(BYREF AS
 * CONST UDT) ... for one with), and the TYPE must be able to use the
 * base's default constructor and destructor (ACCESSING BASE UDT'S PRIVATE
 * ...). A field of a TYPE with ABSTRACT procedures nothing overrides is
 * UDT HAS UNIMPLEMENTED ABSTRACT METHODS.
 *
 * An ENUM is entered as a TYPE is, its name to the TYPEs' (symbols.h),
 * and a type that names it becomes INTEGER, which keeps the ENUM's NAME
 * (semantic_enum), as an alias would.
 *
 * A TYPE in a block or a procedure is seen only there, as in FreeBASIC:
 * resolve_symbols enters a block's TYPEs as it opens the block
 * (collect_block_types), each with the checks above. Such a TYPE cannot
 * have member procedures, nor a constructor or destructor of fbc's making
 * (OBJECTS WITH DEFAULT [CON|DE]STRUCTORS OR METHODS ARE ONLY ALLOWED IN
 * THE MODULE LEVEL: a STRING field gives it both), nor STATIC fields
 * (STATIC MEMBER VARIABLE IN NESTED UDT), as fbc checks at its END TYPE
 * (hDisallowNestedClasses). A TYPE named as one seen where it stands is
 * DUPLICATED DEFINITION. The bounds of array fields are resolved later,
 * where the TYPE stands (resolve_symbols), as they may name CONSTs.
 */
#include "basic/numeric.h"
#include "basic/visitors/visitors.h"

#define USING_SCOPES 16 /* the scopes whose USINGs the alias walk applies, at most */

typedef struct {
    ast_visitor_t base;
    semantic_t   *s;
    uint32_t      count;                  /* how many TYPEs: no chain of aliases is longer */
    uint32_t      inner;                  /* how many blocks the walk is in, not NAMESPACEs' */
    uint32_t      used;                   /* how many scopes a USING gave imports */
    scope_t      *scopes[USING_SCOPES];   /* those scopes */
    import_t     *imported[USING_SCOPES]; /* what each imported before */
} aliases_t;

/**
 * Enters a TYPE or an ENUM in a list. An ENUM is a TYPE that its NAME (c)
 * names, without records; one without a name is entered so that no name
 * finds it. Its elements are entered where it stands (resolve_symbols).
 *
 * @param s     the analysis
 * @param list  the list
 * @param node  the TYPE or ENUM
 */
static void enter_type(semantic_t *s, symbol_t **list, ast_node_t *node) {
    symbol_t *sym = symbols_add(s->symbols->arena, list, node, SYM_TYPE);
    sym->node     = node;
    sym->home     = s->scope && s->scope->space ? (scope_t *)s->scope : NULL;
    node->symbol  = sym;
    if (node->kind == AST_ENUM) {
        sym->flags      = SYM_ENUM;
        sym->declared   = TOK_INTEGER;
        node->c->symbol = sym;
    } else {
        sym->record = sym; /* what a record made on the spot is a record of */
    }
}

/**
 * Enters a TYPE or an ENUM in the scope it stands in; one named as a TYPE
 * seen there is DUPLICATED DEFINITION. In a namespace only its own TYPEs
 * count: one there may hide one outside. One named as a namespace seen
 * there is EXPECTED PERIOD ('.'), as fbc says (semantic_expect_free_name).
 *
 * @param s      the analysis
 * @param scope  the scope
 * @param node   the TYPE or ENUM
 */
static void add_type(semantic_t *s, scope_t *scope, ast_node_t *node) {
    bool named = node->kind != AST_ENUM || node->length > 0;
    if (named) {
        semantic_expect_no_namespace(s, node, SEMANTIC_NAME_OTHER);
    }
    const symbol_t *seen = scope->space
                               ? symbols_find_kind(scope->symbols, node->text, node->length, true)
                               : semantic_type(s, node);
    if (named && seen) {
        semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, node->line);
    }
    enter_type(s, &scope->symbols, node);
}

/**
 * Enters the ENUMs inside a TYPE in its list of them, in order; two of a
 * name are DUPLICATED DEFINITION.
 *
 * @param s     the analysis
 * @param type  the TYPE
 */
static void add_inner_enums(semantic_t *s, symbol_t *type) {
    symbol_t **tail = &type->enums;
    for (ast_node_t *node = type->node->c; node; node = node->next) {
        if (node->length > 0 && symbols_find(type->enums, node->text, node->length)) {
            semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, node->line);
        }
        enter_type(s, tail, node);
        tail = &(*tail)->next;
    }
}

/**
 * Gives a TYPE that extends another its base: its records start with the
 * base's fields, and know their TYPE if the base's do.
 *
 * @param s     the analysis
 * @param type  the TYPE's symbol
 */
static void link_base(semantic_t *s, symbol_t *type) {
    const ast_node_t *name = type->node->d;
    if (!name) {
        return;
    }
    const symbol_t *base = semantic_type(s, name);
    while (base && base->node->op == TOK_IDENTIFIER) {
        base = semantic_type(s, base->node->c); /* an alias of a TYPE, followed */
    }
    if (!base || base->node->op != TOK_NONE) {
        semantic_raise(s, BASIC_ERR_EXPECTED_CLASS_TYPE, type->line);
    }
    type->base = base;
    type->flags |= base->flags & SYM_RTTI;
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
 * Whether a field of a TYPE shares its memory with others: it is in a
 * UNION, or in a group of fields (a UNION or TYPE without a name, which
 * stand in a UNION) in the TYPE.
 *
 * @param type  the TYPE
 * @param decl  the field's DECL
 * @return      true if it is
 */
static bool united(const symbol_t *type, const ast_node_t *decl) {
    return decl->body || (type->node->flags & AST_UNION);
}

/**
 * A field's size in bits, for a bit field: fbc's symbCheckBitField allows
 * one of a whole-number type or BOOLEAN (not of an ENUM), of at most as many bits as the
 * type has, and calls any other INVALID BITFIELD.
 *
 * @param s     the analysis
 * @param decl  the field's DECL
 * @return      its bits; 0 for a field that is no bit field
 */
static uint8_t bit_field(semantic_t *s, const ast_node_t *decl) {
    if (decl->whole == 0) {
        return 0;
    }
    bool whole = numeric_whole(decl->op) && !decl->c; /* not an ENUM's INTEGER */
    if (!whole || decl->whole > 8 * (int64_t)numeric_bytes(decl->op)) {
        semantic_raise(s, BASIC_ERR_INVALID_BITFIELD, decl->line);
    }
    return (uint8_t)decl->whole;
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
    type->frame = type->base ? type->base->frame : 0; /* the base's fields come first */
    for (ast_node_t *decl = type->node->a; decl; decl = decl->next) {
        if (symbols_find(type->fields, decl->text, decl->length)
            || symbols_find(type->statics, decl->text, decl->length)
            || symbols_find(type->enums, decl->text, decl->length)) {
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
        field->type = semantic_keyword_type(decl->op);
        pointer_give_type(s, field, decl);
        field->dimensions = ast_list_count(decl->a);
        bool dynamic      = array && (!decl->a || !decl->a->b || (decl->flags & AST_REDIM_FIELD));
        if (dynamic && united(type, decl)) {
            semantic_raise(s, BASIC_ERR_DYNAMIC_ARRAY_IN_UNION, decl->line);
        }
        field->flags = dynamic ? SYM_DYNAMIC : 0;
        field->flags |= access_flags(decl) | (own ? SYM_STATIC_MEMBER : 0);
        field->flags |= (decl->flags & AST_READONLY) ? SYM_READONLY : 0;
        field->owner = type;
        field->node  = decl;
        field->bits  = bit_field(s, decl);
        if (own) {
            symbols_give_slot(s->symbols, NULL, field);
        } else if (decl->flags & AST_OVERLAID) {
            field->slot = UINT32_MAX; /* a record's values pass over it */
        } else {
            field->slot = type->frame++;
        }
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
    return semantic_same_signature(s, m->node->a, decl->a)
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
 * The member procedure of a base that one of a TYPE's would override:
 * the destructor of the nearest base with one; of the base, the OPERATOR
 * of the same operator and parameters; else of the nearest base with a
 * member procedure of the name, the one with the same parameters (for a
 * PROPERTY, of its kind), as fbc looks it up.
 *
 * @param s     the analysis
 * @param type  the TYPE
 * @param m     its member procedure or destructor
 * @return      the one of a base, or NULL if there is none
 */
static const symbol_t *overridden(semantic_t *s, const symbol_t *type, const symbol_t *m) {
    if (m == type->destructor) {
        const symbol_t *t = type->base;
        while (t && !t->destructor) {
            t = t->base;
        }
        return t ? t->destructor : NULL;
    }
    const symbol_t *level = type->base;
    if (!(m->flags & SYM_OPERATOR)) {
        while (level && !symbols_find((symbol_t *)level->methods, m->name, m->length)) {
            level = level->base;
        }
    }
    for (const symbol_t *b = level ? level->methods : NULL; b; b = b->next) {
        bool kind = !(m->flags & SYM_PROPERTY) || b->kind == m->kind; /* getter or setter */
        if (symbols_named(b, m->name, m->length) && kind
            && semantic_same_parameters(s, b->node->a, m->node->a)) {
            return b;
        }
    }
    return NULL;
}

/**
 * Links a TYPE's member procedure to the VIRTUAL one of a base it
 * overrides, if any, checking that it gives the same result (CONST or
 * not alike), and that both are CONST member procedures or neither, as
 * fbc does (symbCalcOverrideMatch).
 *
 * @param s     the analysis
 * @param type  the TYPE
 * @param m     its member procedure or destructor
 * @param decl  its DECLARE
 */
static void link_override(semantic_t *s, const symbol_t *type, symbol_t *m,
                          const ast_node_t *decl) {
    const symbol_t *over = overridden(s, type, m);
    if (over && (over->flags & SYM_VIRTUAL)) {
        if (over->declared != m->declared || over->record != m->record
            || (over->flags & SYM_READONLY) != (m->flags & SYM_READONLY)) {
            semantic_raise(s, BASIC_ERR_OVERRIDE_RESULT_DIFFERS, decl->line);
        }
        if ((over->flags & SYM_CONST_SELF) != (m->flags & SYM_CONST_SELF)) {
            semantic_raise(s,
                           (over->flags & SYM_CONST_SELF) ? BASIC_ERR_OVERRIDE_NOT_CONST
                                                          : BASIC_ERR_OVERRIDE_CONST,
                           decl->line);
        }
        m->overrides = over;
    }
    if ((decl->flags & AST_OVERRIDE) && !m->overrides) {
        semantic_raise(s, BASIC_ERR_OVERRIDING_NOTHING, decl->line);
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
    resolve_typeof_early(s, decl);
    for (ast_node_t *param = decl->a; param; param = param->next) {
        resolve_typeof_early(s, param); /* compared below */
    }
    bool late = collect_late(decl); /* compared then: collect_late_method */
    for (const symbol_t *m = *list; m; m = m->next) {
        if (symbols_named(m, decl->text, decl->length) && !late && !(m->flags & SYM_LATE)
            && clashes(s, m, decl)) {
            semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, decl->line);
        }
    }

    /* The symbol keeps the DECLARE until the definition is found. */
    symbol_kind_t kind = decl->op == TOK_NONE ? SYM_SUB : SYM_FUNCTION;
    symbol_t     *m    = symbols_add(s->symbols->arena, list, decl, kind);
    m->node            = decl;
    m->parameters      = ast_list_count(decl->a);
    m->type            = kind == SYM_FUNCTION ? semantic_keyword_type(decl->op) : TYPE_NONE;
    pointer_give_type(s, m, decl);
    m->owner = type;
    m->flags = access_flags(decl);
    m->flags |= (decl->flags & AST_STATIC) ? SYM_STATIC_MEMBER : 0;
    m->flags |= (decl->flags & (AST_VIRTUAL | AST_ABSTRACT)) ? SYM_VIRTUAL : 0; /* both dispatch */
    m->flags |= (decl->flags & AST_ABSTRACT) ? SYM_ABSTRACT : 0;
    m->flags |= (decl->flags & AST_CONST_SELF) ? SYM_CONST_SELF : 0;
    m->flags |= (decl->flags & AST_READONLY) ? SYM_READONLY : 0;
    m->flags |= late ? SYM_LATE : 0;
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
    if (!(decl->flags & AST_CONSTRUCTOR)) {
        link_override(s, type, m, decl);
    }
}

/**
 * Checks a member procedure's DECLARE whose parameters' types waited for
 * resolve_symbols (SYM_LATE), now resolved where the TYPE stands, against
 * the others of its name in its TYPE's list, as add_method does the rest:
 * a clash is DUPLICATED DEFINITION at the later of the two, as in fbc.
 *
 * @param s     the analysis
 * @param decl  the DECLARE
 */
void collect_late_method(semantic_t *s, const ast_node_t *decl) {
    const symbol_t *self = decl->symbol;
    const symbol_t *type = self->owner;
    const symbol_t *list = (decl->flags & AST_CONSTRUCTOR)  ? type->constructors
                           : (decl->flags & AST_DESTRUCTOR) ? type->destructor
                                                            : type->methods;
    for (const symbol_t *m = list; m; m = m->next) {
        if (m != self && !(m->flags & SYM_LATE) && symbols_named(m, decl->text, decl->length)
            && clashes(s, m, decl)) {
            semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION,
                           m->line > decl->line ? m->line : decl->line);
            return;
        }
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
 * Whether a TYPE's records have a destructor to run: its own, one of a
 * field's or its base's, which a TYPE's own implicit destructor then runs.
 *
 * @param type  the TYPE
 * @return      true if they do
 */
static bool destructs(const symbol_t *type) {
    if (type->destructor || (type->base && destructs(type->base))) {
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
 * arguments, as its records are (but none is in a UNION, whose members
 * share their memory: FIELDS WITH CONSTRUCTORS CANNOT BE PART OF UNION'S
 * ...), and that the TYPE may use the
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
        if (united(type, f->node) && semantic_constructed(f->record)) {
            semantic_raise(s, BASIC_ERR_CONSTRUCTOR_IN_UNION, f->line);
        }
        semantic_expect_concrete(s, f->record, f->line);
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
 * Checks, at a TYPE's END TYPE, that the constructors and the destructor
 * of its base can make and destroy the base part of its records, as fbc
 * does for those it makes (symb-comp.bas): a base with constructors but
 * none without arguments needs a constructor of the TYPE's own that
 * calls one, and a copy constructor with a CONST parameter, which BASIC
 * cannot write. The TYPE must be able to use the base's default
 * constructor, whatever constructors it has; where it has no destructor,
 * the base's destructor (else its destructor's definition is checked:
 * collect_procedures).
 *
 * @param s     the analysis
 * @param type  the TYPE, with a base
 */
static void expect_base_records(semantic_t *s, const symbol_t *type) {
    const symbol_t *base = type->base;
    uint32_t        end  = (uint32_t)type->node->number;
    const symbol_t *ctor = symbols_default_constructor(base);
    if (base->constructors && !ctor) {
        semantic_raise(s,
                       type->constructors ? BASIC_ERR_NEED_COPY_CONSTRUCTOR
                                          : BASIC_ERR_NEED_DEFAULT_CONSTRUCTOR,
                       end);
    }
    s->within = type;
    semantic_access(s, ctor, BASIC_ERR_NO_ACCESS_TO_BASE_DEFAULT_CONSTRUCTOR, end);
    if (!type->destructor) {
        semantic_access(s, base->destructor, BASIC_ERR_NO_ACCESS_TO_BASE_DESTRUCTOR, end);
    }
    s->within = NULL;
}

/**
 * Whether a TYPE holds another, in its fields, its base, or theirs.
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
    if (type->base && (type->base == inner || holds(type->base, inner, depth - 1))) {
        return true;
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
 * which is followed to a keyword or a TYPE with fields. An ENUM stands
 * for INTEGER, with its NAME (semantic_enum).
 *
 * @param a      the walk
 * @param typed  the DECL, FUNCTION, RECORD or alias TYPE with the type
 * @return       the node that has the type in the end
 */
static const ast_node_t *unalias(const aliases_t *a, const ast_node_t *typed) {
    for (uint32_t depth = 0; typed->op == TOK_IDENTIFIER; depth++) {
        const ast_node_t *name = typed->c;
        const symbol_t   *sym  = semantic_type(a->s, name);
        if (!sym || sym->node->op == TOK_NONE) {
            break; /* a TYPE of its own, or none (UNDEFINED TYPE, later) */
        }
        if (depth > a->count) {
            semantic_raise(a->s, BASIC_ERR_RECURSIVE_TYPE, sym->node->line);
        }
        typed = sym->node;
    }
    return typed;
}

/**
 * Whether a type as written is CONST: written so, or an alias written so,
 * or one of an alias written so, and so on (TYPE Fixed AS CONST INTEGER).
 *
 * @param a      the walk
 * @param typed  the DECL, FUNCTION or other with the type
 * @return       true if it is
 */
static bool readonly_type(const aliases_t *a, const ast_node_t *typed) {
    for (uint32_t depth = 0; depth <= a->count; depth++) {
        if (typed->flags & AST_READONLY) {
            return true;
        }
        const symbol_t *sym = typed->op == TOK_IDENTIFIER ? semantic_type(a->s, typed->c) : NULL;
        if (!sym || sym->node->op == TOK_NONE) {
            return false;
        }
        typed = sym->node;
    }
    return false;
}

static bool replace_alias(ast_visitor_t *v, ast_node_t *node);

/**
 * Applies a USING of the main program or a namespace, not one in a
 * block, as the walk reaches it, so that the aliases after it are found
 * among its namespaces' members, as fbc finds them. What the scope
 * imported before is noted, to be given back after the walk
 * (replace_aliases); errors wait for resolve_symbols.
 *
 * @param a     the walk
 * @param node  the USING
 */
static void apply_using(aliases_t *a, const ast_node_t *node) {
    scope_t *scope = semantic_scope(a->s);
    uint32_t i     = 0;
    while (i < a->used && a->scopes[i] != scope) {
        i++;
    }
    if (a->inner > 0 || (i == a->used && a->used == USING_SCOPES)) {
        return;
    }
    if (i == a->used) {
        a->scopes[i]   = scope;
        a->imported[i] = scope->imports;
        a->used++;
    }
    resolve_using(a->s, scope, node, true);
}

/**
 * Replaces the aliases of a procedure of a namespace, or of a TYPE's in
 * one, defined outside it (SUB Space.name), as seen from in the
 * namespace.
 *
 * @param v      the walk
 * @param node   the SUB or FUNCTION
 * @param scope  the namespace's scope
 */
static void in_namespace(ast_visitor_t *v, ast_node_t *node, const scope_t *scope) {
    semantic_t    *s   = ((aliases_t *)v)->s;
    const scope_t *was = s->scope;
    s->scope           = scope;
    ast_node_t *next   = node->next;
    node->next         = NULL;
    ast_walk(v, node); /* with next cut off: only this one */
    node->next = next;
    s->scope   = was;
}

/**
 * Looks from inside a NAMESPACE's scope while its statements are walked;
 * counts any other block.
 *
 * @param v      the walk
 * @param owner  the statement the block belongs to
 * @param list   its statements
 */
static void alias_enter_block(ast_visitor_t *v, const ast_node_t *owner, ast_node_t *list) {
    (void)list;
    if (owner->kind == AST_NAMESPACE) {
        ((aliases_t *)v)->s->scope = owner->symbol->members;
        owner->symbol->flags |= SYM_DEFINED; /* USING may name it from here on */
    } else {
        ((aliases_t *)v)->inner++;
    }
}

/**
 * Looks from outside a NAMESPACE again once its statements are walked;
 * counts any other block.
 *
 * @param v      the walk
 * @param owner  the statement the block belongs to
 * @param list   its statements
 */
static void alias_leave_block(ast_visitor_t *v, const ast_node_t *owner, ast_node_t *list) {
    (void)list;
    if (owner->kind == AST_NAMESPACE) {
        semantic_t    *s     = ((aliases_t *)v)->s;
        const scope_t *outer = owner->symbol->members->outer;
        s->scope             = outer == &s->symbols->main ? NULL : outer;
    } else {
        ((aliases_t *)v)->inner--;
    }
}

/**
 * Replaces the aliases of a TYPE or a member procedure, and in it, where
 * the TYPE's ENUMs are seen by their names alone (semantic_type).
 *
 * @param v      the walk
 * @param node   the TYPE, or the member SUB or FUNCTION
 * @param owner  the TYPE
 */
static void within_owner(ast_visitor_t *v, ast_node_t *node, const symbol_t *owner) {
    semantic_t     *s      = ((aliases_t *)v)->s;
    const symbol_t *within = s->within;
    s->within              = owner;
    ((aliases_t *)v)->inner++; /* its body is no block of the walk's */
    replace_alias(v, node);
    ast_walk(v, node->a);
    ast_walk(v, node->b);
    ast_walk(v, node->c);
    ast_walk(v, node->d);
    ast_walk(v, node->body);
    s->within = within;
    ((aliases_t *)v)->inner--;
}

/**
 * Walks a TYPE, or a procedure defined outside its namespace or TYPE
 * (SUB Space.name, SUB Type.name), from where it belongs, if the walk is
 * not there: its namespace's scope, then inside its TYPE (within_owner).
 *
 * @param v     the walk
 * @param node  the node
 * @return      true if it walked the node so
 */
static bool walk_from_home(ast_visitor_t *v, ast_node_t *node) {
    semantic_t     *s     = ((aliases_t *)v)->s;
    bool            proc  = (node->kind == AST_SUB || node->kind == AST_FUNCTION) && node->d;
    const symbol_t *space = proc ? semantic_namespace(s, node->d) : NULL;
    const symbol_t *owner = node->kind == AST_TYPE && node->op == TOK_NONE ? node->symbol
                            : proc && !space ? semantic_type(s, node->d)
                                             : NULL;
    if (space && space->members != s->scope) {
        in_namespace(v, node, space->members);
        return true;
    }
    if (owner && owner->home && owner->home != s->scope) {
        in_namespace(v, node, owner->home);
        return true;
    }
    if (owner && owner != s->within) {
        within_owner(v, node, owner);
        return true;
    }
    return false;
}

/**
 * Gives a node that has a type what an alias in it stands for, CONST
 * included. Inside a TYPE or a member procedure, the TYPE's ENUMs are
 * seen (walk_from_home); after a USING, the members of its namespaces
 * (apply_using).
 *
 * @param v     the walk
 * @param node  the node
 * @return      true: go on into its operands
 */
static bool replace_alias(ast_visitor_t *v, ast_node_t *node) {
    if (node->kind == AST_USING) {
        apply_using((aliases_t *)v, node);
        return false;
    }
    if (walk_from_home(v, node)) {
        return false;
    }
    if (node->kind == AST_ADDRESS && node->body) {
        ast_walk(v, node->body); /* PROCPTR(f, type): its type, kept there */
    }
    if (node->kind == AST_DECL || node->kind == AST_FUNCTION || node->kind == AST_RECORD
        || node->kind == AST_DECLARE || node->kind == AST_IS || node->kind == AST_CONVERT
        || node->kind == AST_SIZEOF || node->kind == AST_POINTEE) {
        const ast_node_t *typed = unalias((aliases_t *)v, node);
        if (node->kind != AST_RECORD && node->kind != AST_IS
            && readonly_type((aliases_t *)v, node)) {
            node->flags |= AST_READONLY;
        }
        node->op = typed->op;
        node->c  = typed->c;
        if (typed != node) {
            node->flags = (node->flags & ~AST_ZSTRING) | (typed->flags & AST_ZSTRING);
        }
    }
    return true;
}

/**
 * Replaces the aliases everywhere a type is written, each looked up where
 * it is written (in a namespace, from there).
 *
 * @param s        the analysis
 * @param program  the program's statements
 * @param count    how many TYPEs it has
 */
static void replace_aliases(semantic_t *s, ast_node_t *program, uint32_t count) {
    aliases_t a = {
        .base  = { replace_alias, NULL, alias_enter_block, alias_leave_block },
        .s     = s,
        .count = count,
    };
    ast_walk(&a.base, program);

    /* resolve_symbols applies the USINGs again, each from where it stands. */
    for (uint32_t i = 0; i < a.used; i++) {
        a.scopes[i]->imports = a.imported[i];
    }
}

/* A step of collect, on one statement of a scope's. */
typedef void (*step_t)(semantic_t *s, scope_t *scope, ast_node_t *node, uint32_t *count);

/**
 * Runs a step of collect on each statement of a list, then of every
 * NAMESPACE in it, and so on, each looked at from its own scope.
 *
 * @param s        the analysis
 * @param scope    the list's scope
 * @param program  the statements
 * @param step     the step
 * @param count    how many TYPEs there are, which the step may count
 */
static void each_space(semantic_t *s, scope_t *scope, ast_node_t *program, step_t step,
                       uint32_t *count) {
    const scope_t *was = s->scope;
    s->scope           = scope == &s->symbols->main ? NULL : scope;
    for (ast_node_t *node = program; node; node = node->next) {
        step(s, scope, node, count);
    }
    for (ast_node_t *node = program; node; node = node->next) {
        if (node->kind == AST_NAMESPACE) {
            each_space(s, node->symbol->members, node->body, step, count);
        }
    }
    s->scope = was;
}

/**
 * Enters the name of a TYPE or ENUM, counting it.
 *
 * @param s      the analysis
 * @param scope  its scope
 * @param node   the statement
 * @param count  the count, increased
 */
static void enter_types(semantic_t *s, scope_t *scope, ast_node_t *node, uint32_t *count) {
    if (node->kind == AST_TYPE || node->kind == AST_ENUM) {
        add_type(s, scope, node);
        (*count)++;
    }
}

/**
 * Gives a TYPE its ENUMs and base.
 *
 * @param s      the analysis
 * @param scope  its scope
 * @param node   the statement
 * @param count  how many TYPEs there are
 */
static void link_types(semantic_t *s, scope_t *scope, ast_node_t *node, uint32_t *count) {
    (void)scope;
    (void)count;
    if (node->kind == AST_TYPE && node->op == TOK_NONE) {
        add_inner_enums(s, node->symbol);
        link_base(s, node->symbol); /* before aliases: the base's ENUMs are seen */
    }
}

/**
 * Gives the name an alias stands for that nothing defines a TYPE of its
 * own, incomplete (SYM_INCOMPLETE), as fbc makes a forward reference of
 * it: one for each name in a scope, which all its aliases share, and
 * which no name of the program finds.
 *
 * @param s      the analysis
 * @param scope  the scope of the alias
 * @param name   the NAME
 */
static void forward_type(semantic_t *s, const scope_t *scope, ast_node_t *name) {
    /* Another alias of the scope's may have made it already. */
    for (const symbol_t *sym = scope->symbols; sym; sym = sym->next) {
        const ast_node_t *other =
            sym->kind == SYM_TYPE && sym->node->op == TOK_IDENTIFIER ? sym->node->c : NULL;
        if (other && other->symbol && (other->symbol->flags & SYM_INCOMPLETE)
            && symbols_same_name(other->symbol->name, other->symbol->length, name->text,
                                 name->length)) {
            name->symbol = other->symbol;
            return;
        }
    }

    /* A TYPE without fields, of a statement of its own. */
    symbol_t   *list = NULL;
    symbol_t   *sym  = symbols_add(s->symbols->arena, &list, name, SYM_TYPE);
    ast_node_t *type = ast_alloc(s->symbols->arena, sizeof(ast_node_t), name->line);
    *type = (ast_node_t){ .kind = AST_TYPE, .line = name->line, .op = TOK_NONE, .symbol = sym };
    type->text   = sym->name;
    type->length = sym->length;
    sym->node    = type;
    sym->record  = sym;
    sym->flags   = SYM_INCOMPLETE;
    name->symbol = sym;
}

/**
 * Checks that an alias stands for a type, worked out from where it is
 * written. A name that nothing defines becomes an incomplete TYPE
 * (forward_type).
 *
 * @param s      the analysis
 * @param scope  its scope
 * @param node   the statement
 * @param count  how many TYPEs there are: no chain of aliases is longer
 */
static void check_aliases(semantic_t *s, scope_t *scope, ast_node_t *node, uint32_t *count) {
    aliases_t a = {
        .base  = { replace_alias, NULL, NULL, NULL },
        .s     = s,
        .count = *count,
    };
    if (node->kind != AST_TYPE || node->op == TOK_NONE) {
        return;
    }
    const ast_node_t *typed = unalias(&a, node);
    if (typed->op == TOK_IDENTIFIER && typed->c->kind == AST_NAME && !typed->c->b
        && !semantic_type(s, typed->c)) {
        forward_type(s, scope, typed->c);
    }
    semantic_pointee(s, typed);
}

/**
 * Enters a TYPE's fields and member procedures.
 *
 * @param s      the analysis
 * @param scope  its scope
 * @param node   the statement
 * @param count  how many TYPEs there are
 */
static void add_members(semantic_t *s, scope_t *scope, ast_node_t *node, uint32_t *count) {
    (void)scope;
    (void)count;
    if (node->kind == AST_TYPE && node->op == TOK_NONE) {
        add_fields(s, node->symbol);
        add_methods(s, node->symbol);
    }
}

/**
 * Checks that a TYPE does not hold itself.
 *
 * @param s      the analysis
 * @param scope  its scope
 * @param node   the statement
 * @param count  how many TYPEs there are
 */
static void expect_finite(semantic_t *s, scope_t *scope, ast_node_t *node, uint32_t *count) {
    (void)scope;
    if (node->kind == AST_TYPE && holds(node->symbol, node->symbol, *count)) {
        semantic_raise(s, BASIC_ERR_RECURSIVE_TYPE, node->line);
    }
}

/**
 * Checks what a TYPE's records need, and notes whether it has a
 * destructor to run.
 *
 * @param s      the analysis
 * @param scope  its scope
 * @param node   the statement
 * @param count  how many TYPEs there are
 */
static void complete_types(semantic_t *s, scope_t *scope, ast_node_t *node, uint32_t *count) {
    (void)scope;
    (void)count;
    if (node->kind == AST_TYPE && node->op == TOK_NONE) {
        expect_field_records(s, node->symbol);
        if (node->symbol->base) {
            expect_base_records(s, node->symbol);
        }
        node->symbol->flags |= destructs(node->symbol) ? SYM_DESTRUCTS : 0;
    }
}

/**
 * Enters the TYPEs of a list of statements in the scope they stand in:
 * first every TYPE's name, so fields may name TYPEs written below them,
 * then the aliases, then each TYPE's base, fields and member procedures,
 * in order (a base is written above), then the check that no TYPE holds
 * itself, then what its records need. Each step runs on the NAMESPACEs in
 * the list too, each from its own scope (each_space).
 *
 * @param s        the analysis
 * @param scope    the scope
 * @param program  the statements
 * @return         how many TYPEs they have
 */
static uint32_t collect(semantic_t *s, scope_t *scope, ast_node_t *program) {
    uint32_t count = 0;
    each_space(s, scope, program, enter_types, &count);
    if (count == 0) {
        return 0;
    }
    each_space(s, scope, program, link_types, &count);
    each_space(s, scope, program, check_aliases, &count);
    replace_aliases(s, program, count);
    each_space(s, scope, program, add_members, &count);
    each_space(s, scope, program, expect_finite, &count);
    each_space(s, scope, program, complete_types, &count);
    return count;
}

/**
 * Enters the namespaces of a list of statements in its scope, and theirs
 * in theirs: a namespace's name the first time, with a scope for its
 * members inside the list's; again, the same namespace, whose members
 * are added to. One without a name is a new one every time, which no name
 * finds. What else is declared with a namespace's name is resolve_symbols'
 * to find.
 *
 * @param s        the analysis
 * @param scope    the list's scope
 * @param program  the statements
 */
static void enter_namespaces(semantic_t *s, scope_t *scope, ast_node_t *program) {
    for (ast_node_t *node = program; node; node = node->next) {
        if (node->kind != AST_NAMESPACE) {
            continue;
        }
        symbol_t *sym = symbols_find_kind(scope->symbols, node->text, node->length, false);
        if (!sym || sym->kind != SYM_NAMESPACE || node->length == 0) {
            sym           = symbols_add(s->symbols->arena, &scope->symbols, node, SYM_NAMESPACE);
            sym->node     = node;
            sym->members  = ast_alloc(s->symbols->arena, sizeof(scope_t), node->line);
            *sym->members = (scope_t){ .outer = scope, .space = sym };
        }
        node->symbol = sym;
        enter_namespaces(s, sym->members, node->body);
    }
}

/**
 * Runs the pass: enters the namespaces of the program, then its TYPEs, in
 * the main program's scope and the namespaces'.
 *
 * @param s        the analysis
 * @param program  the program's statements
 */
void collect_types(semantic_t *s, ast_node_t *program) {
    enter_namespaces(s, &s->symbols->main, program);
    collect(s, &s->symbols->main, program);
}

/**
 * The line of the first member of a TYPE that a TYPE in a block cannot
 * have: a member procedure (DECLARE), or a STATIC field.
 *
 * @param list    the TYPE's fields or its DECLAREs
 * @param static_only  true to look only at STATIC fields
 * @return        the line, or 0 if there is none
 */
static uint32_t first_class_member(const ast_node_t *list, bool static_only) {
    for (const ast_node_t *member = list; member; member = member->next) {
        if (!static_only || (member->flags & AST_STATIC)) {
            return member->line;
        }
    }
    return 0;
}

/**
 * Checks a TYPE in a block as fbc does at its END TYPE: the first of its
 * member procedures and STATIC fields is an error, and so is a
 * constructor or destructor of fbc's making.
 *
 * @param s     the analysis
 * @param type  the TYPE
 */
static void expect_plain_type(semantic_t *s, const symbol_t *type) {
    const ast_node_t *node   = type->node;
    uint32_t          method = first_class_member(node->b, false);
    uint32_t          shared = first_class_member(node->a, true);
    if (method && (!shared || method < shared)) {
        semantic_raise(s, BASIC_ERR_CLASS_IN_BLOCK, (uint32_t)node->number);
    }
    if (shared) {
        semantic_raise(s, BASIC_ERR_STATIC_IN_BLOCK, (uint32_t)node->number);
    }
    if (semantic_constructed(type)) {
        semantic_raise(s, BASIC_ERR_CLASS_IN_BLOCK, (uint32_t)node->number);
    }
}

/**
 * Enters the TYPEs of a block or procedure in its scope, as resolve_symbols
 * opens it (s->scope), each checked as a TYPE in a block must be.
 *
 * @param s           the analysis
 * @param scope       the block's scope
 * @param statements  its statements
 */
void collect_block_types(semantic_t *s, scope_t *scope, ast_node_t *statements) {
    if (collect(s, scope, statements) == 0) {
        return;
    }
    for (const ast_node_t *node = statements; node; node = node->next) {
        if (node->kind == AST_TYPE && node->op == TOK_NONE) {
            expect_plain_type(s, node->symbol);
        }
    }
}
