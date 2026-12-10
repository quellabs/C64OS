/*
 * BASIC's symbol table (symbols.h).
 */
#include "basic/symbols.h"

/**
 * Adds TRUE or FALSE to the main program's scope: a CONST, the BOOLEAN of
 * a value, as CONST name AS BOOLEAN = value would declare it.
 *
 * @param table  the table
 * @param name   "TRUE" or "FALSE"
 * @param value  -1 or 0
 */
static void predefine_boolean(symbols_t *table, const char *name, int64_t value) {
    ast_node_t *number = ast_new(table->arena, AST_NUMBER, 0);
    number->numeric    = TOK_BOOLEAN;
    number->whole      = value;
    number->number     = (double)value;
    number->type       = TYPE_DOUBLE;

    ast_node_t *decl = ast_new(table->arena, AST_DECL, 0);
    decl->text       = name;
    decl->length     = value ? 4 : 5;
    decl->op         = TOK_BOOLEAN;
    decl->b          = number;

    symbol_t *sym = symbols_add(table->arena, &table->main.symbols, decl, SYM_CONST);
    sym->type     = TYPE_DOUBLE;
    sym->declared = TOK_BOOLEAN;
    sym->flags    = SYM_LITERAL | SYM_FOLDED;
    sym->value    = (double)value;
    sym->node     = decl;
    decl->symbol  = sym;
}

/**
 * Gives a TYPE with RTTI the variable that holds its table of virtual
 * procedures, as fbc's UDT.vtable: a global of no name, of 8 bytes for
 * each slot and the two before them (0, and what names the TYPE), whose
 * owner is the TYPE. The interpreter fills it as the program starts.
 *
 * @param table  the table of the main program's symbols
 * @param type   the TYPE, its slots counted
 */
void symbols_give_table(symbols_t *table, symbol_t *type) {
    symbol_t *sym = ast_alloc(table->arena, sizeof(symbol_t), type->line);
    *sym          = (symbol_t){ .kind = SYM_VARIABLE, .line = type->line };
    sym->type     = TYPE_STRING;
    sym->declared = TOK_STRING;
    sym->width    = 8 * (type->vslot + 2);
    sym->flags    = SYM_ZSTRING; /* bytes, as a ZSTRING * n's */
    sym->owner    = type;
    type->table   = sym;
    symbols_give_slot(table, NULL, sym);
}

/**
 * Sets up an empty table for a main program.
 *
 * @param table  the table
 * @param arena  where the main program's symbols are taken from
 */
void symbols_init(symbols_t *table, ast_arena_t *arena) {
    table->arena     = arena;
    table->main      = (scope_t){ .outer = NULL };
    table->globals   = 0;
    table->slotted   = NULL;
    table->addressed = NULL;

    /* OBJECT, the TYPE others extend for their records to know their TYPE:
     * a TYPE without fields, as written TYPE OBJECT ... END TYPE. */
    ast_node_t *node = ast_new(arena, AST_TYPE, 0);
    node->text       = "OBJECT";
    node->length     = 6;
    symbol_t *object = symbols_add(arena, &table->main.symbols, node, SYM_TYPE);
    object->node     = node;
    object->record   = object;
    object->flags    = SYM_RTTI;
    node->symbol     = object;

    /* TRUE and FALSE, FreeBASIC's own CONSTs. */
    predefine_boolean(table, "TRUE", -1);
    predefine_boolean(table, "FALSE", 0);
}

/**
 * Notes where the main program's symbols stand.
 *
 * @param table  the table
 * @return       the mark, for symbols_rollback
 */
symbols_mark_t symbols_mark(const symbols_t *table) {
    return (symbols_mark_t){ table->arena->used, table->main.symbols, table->main.imports,
                             table->globals,     table->slotted,      table->addressed };
}

/**
 * Forgets every symbol of the main program added after a mark, and the
 * tables of virtual procedures made after it.
 *
 * @param table  the table
 * @param mark   what symbols_mark gave
 */
void symbols_rollback(symbols_t *table, symbols_mark_t mark) {
    table->arena->used  = mark.used;
    table->main.symbols = mark.first;
    table->main.imports = mark.imports;
    table->globals      = mark.globals;
    table->slotted      = mark.slotted;
    table->addressed    = mark.addressed;

    /* A TYPE kept (OBJECT) whose table of virtual procedures was made after
     * the mark gets one again when next needed (vtable_make). */
    const uint8_t *forgotten = table->arena->base + mark.used;
    for (symbol_t *t = table->main.symbols; t; t = t->next) {
        if (t->kind == SYM_TYPE && t->table && (const uint8_t *)t->table >= forgotten) {
            t->table = NULL;
        }
    }
}

/**
 * Whether two names are the same; case does not matter.
 *
 * @param a       one name
 * @param b       the other
 * @param length  their length
 * @return        true if they are
 */
static bool same_name(const char *a, const char *b, uint32_t length) {
    for (uint32_t i = 0; i < length; i++) {
        char x = (a[i] >= 'a' && a[i] <= 'z') ? (char)(a[i] - 32) : a[i];
        char y = (b[i] >= 'a' && b[i] <= 'z') ? (char)(b[i] - 32) : b[i];
        if (x != y) {
            return false;
        }
    }
    return true;
}

/**
 * Finds a name in one list of symbols.
 *
 * @param list    the list
 * @param name    the name
 * @param length  its length
 * @return        the symbol, or NULL if the list does not have it
 */
symbol_t *symbols_find(symbol_t *list, const char *name, uint32_t length) {
    for (symbol_t *s = list; s; s = s->next) {
        if (s->length == length && same_name(s->name, name, length)) {
            return s;
        }
    }
    return NULL;
}

/**
 * Finds a name in one list of symbols, among its TYPEs only or among its
 * other symbols only: a variable, CONST or procedure may have a TYPE's
 * name, as in FreeBASIC (symbols_unique).
 *
 * @param list    the list
 * @param name    the name
 * @param length  its length
 * @param type    true for a TYPE, false for anything else
 * @return        the symbol, or NULL if the list does not have one such
 */
symbol_t *symbols_find_kind(symbol_t *list, const char *name, uint32_t length, bool type) {
    for (symbol_t *s = list; s; s = s->next) {
        if ((s->kind == SYM_TYPE) == type && s->length == length
            && same_name(s->name, name, length)) {
            return s;
        }
    }
    return NULL;
}

/**
 * Whether a TYPE's name is its own, so no other symbol written below it
 * may have it: one with member procedures, STATIC fields or CONSTs, or a
 * base or ENUMs, or an ENUM, as FreeBASIC's (symbCanDuplicate; hBeginNesting in
 * parser-decl-struct.bas makes such a TYPE "unique").
 *
 * @param type  the TYPE
 * @return      true if it is
 */
bool symbols_unique(const symbol_t *type) {
    return type->methods || type->constructors || type->destructor || type->statics || type->base
           || type->enums || (type->flags & (SYM_RTTI | SYM_ENUM));
}

/**
 * Whether a symbol has a given name; case does not matter.
 *
 * @param sym     the symbol
 * @param name    the name
 * @param length  its length
 * @return        true if it is the symbol's
 */
bool symbols_named(const symbol_t *sym, const char *name, uint32_t length) {
    return sym->length == length && same_name(sym->name, name, length);
}

/**
 * Whether two names are the same, as BASIC compares them (case ignored).
 *
 * @param a        the one name
 * @param a_length its length
 * @param b        the other
 * @param b_length its length
 * @return         true if they are
 */
bool symbols_same_name(const char *a, uint32_t a_length, const char *b, uint32_t b_length) {
    return a_length == b_length && same_name(a, b, a_length);
}

/**
 * Whether a symbol is a TYPE's member procedure.
 *
 * @param sym  the symbol
 * @return     true for a member SUB or FUNCTION
 */
bool symbols_is_method(const symbol_t *sym) {
    return sym->owner != NULL && (sym->kind == SYM_SUB || sym->kind == SYM_FUNCTION);
}

/**
 * The value a call passes for a parameter it leaves out: the one its
 * procedure's DECLARE gives, if it has one, as in fbc; else the one its
 * definition gives.
 *
 * @param proc   the SUB or FUNCTION
 * @param index  the parameter's place, from 0
 * @return       the value, or NULL if the parameter has none and must be
 *               given
 */
const ast_node_t *symbols_parameter_default(const symbol_t *proc, uint32_t index) {
    const ast_node_t *param = (proc->prototype ? proc->prototype : proc->node)->a;
    while (param && index--) {
        param = param->next;
    }
    return param ? param->b : NULL;
}

/**
 * Whether a call's arguments are as many as a procedure takes: no more
 * than it has parameters, and each one left out, or past the last given,
 * has a value to pass instead.
 *
 * @param proc  the SUB or FUNCTION
 * @param args  the arguments, OMITTED for those left out
 * @return      true if they are
 */
bool symbols_arguments_fit(const symbol_t *proc, const ast_node_t *args) {
    uint32_t i = 0;
    for (; args; args = args->next, i++) {
        if (i >= proc->parameters
            || (args->kind == AST_OMITTED && !symbols_parameter_default(proc, i))) {
            return false;
        }
    }
    for (; i < proc->parameters; i++) {
        if (!symbols_parameter_default(proc, i)) {
            return false;
        }
    }
    return true;
}

/**
 * Whether two symbols describe values of the same type, as a procedure
 * pointer's parameters and result must match the procedure's: the same
 * keyword, TYPE, length and kind of string, CONST or not, and alike down
 * to what they point to (a procedure type: symbols_same_procedure).
 *
 * @param a  the one, or NULL for no pointer's target
 * @param b  the other, or NULL
 * @return   true if they are
 */
bool symbols_same_type(const symbol_t *a, const symbol_t *b) {
    if (a == b) {
        return true;
    }
    if (!a || !b) {
        return false;
    }
    bool a_procedure = a->kind == SYM_SUB || a->kind == SYM_FUNCTION;
    bool b_procedure = b->kind == SYM_SUB || b->kind == SYM_FUNCTION;
    if (a_procedure || b_procedure) {
        return a_procedure && b_procedure && symbols_same_procedure(a, b);
    }
    if (a->declared != b->declared || a->record != b->record || a->width != b->width
        || ((a->flags ^ b->flags) & (SYM_ZSTRING | SYM_READONLY))) {
        return false;
    }
    return symbols_same_type(a->target, b->target);
}

/**
 * Whether two procedures, or procedure types, are both SUBs, or both
 * FUNCTIONs of the same result, with as many parameters.
 *
 * @param a  the one SUB, FUNCTION or procedure type
 * @param b  the other
 * @return   true if they are
 */
static bool same_head(const symbol_t *a, const symbol_t *b) {
    if (a->kind != b->kind || a->parameters != b->parameters) {
        return false;
    }
    return a->kind != SYM_FUNCTION
           || (a->declared == b->declared && a->record == b->record
               && symbols_same_type(a->target, b->target));
}

/**
 * Whether two lists of parameters are alike, as their symbols say: as
 * many, each of the same type, passed the same way, an array where the
 * other is one.
 *
 * @param x  the one list's first
 * @param y  the other's
 * @return   true if they are
 */
static bool same_parameters(const ast_node_t *x, const ast_node_t *y) {
    for (; x && y; x = x->next, y = y->next) {
        const symbol_t *p = x->symbol, *q = y->symbol;
        if (!p || !q || p->kind != q->kind || ((p->flags ^ q->flags) & SYM_BYREF)
            || !symbols_same_type(p, q)) {
            return false;
        }
    }
    return !x && !y;
}

/**
 * Whether two procedures, or procedure types, take and give the same: both
 * SUBs or both FUNCTIONs of the same result, with as many parameters, each
 * of the same type, passed the same way, an array where the other is one.
 * A procedure pointer may call only a procedure alike to its type.
 *
 * @param a  the one SUB, FUNCTION or procedure type
 * @param b  the other
 * @return   true if they are
 */
bool symbols_same_procedure(const symbol_t *a, const symbol_t *b) {
    return same_head(a, b) && same_parameters(a->node->a, b->node->a);
}

/**
 * Whether a procedure pointer may call a member procedure as a slot of a
 * table of virtual procedures is called: the type alike to the member
 * procedure's (THIS first), but for THIS, whose TYPE extends the TYPE the
 * type's first parameter takes BYREF. That the record is of the member
 * procedure's TYPE is up to the call to check.
 *
 * @param pair  the member procedure's type (symbol_t.paired)
 * @param type  the procedure pointer's type
 * @return      true if it may
 */
bool symbols_same_but_this(const symbol_t *pair, const symbol_t *type) {
    const ast_node_t *x = pair->node->a, *y = type->node->a;
    if (!pair->paired || !same_head(pair, type) || !x || !y) {
        return false;
    }
    const symbol_t *first = y->symbol;
    bool            base  = first && (first->flags & SYM_BYREF) && first->type == TYPE_RECORD
                            && symbols_base_level(pair->paired->owner, first->record) > 0;
    return base && same_parameters(x->next, y->next);
}

/**
 * Notes that the program takes a procedure's address, which a procedure
 * pointer may then hold (once).
 *
 * @param table      the main program's symbols
 * @param procedure  the SUB or FUNCTION
 */
void symbols_address(symbols_t *table, symbol_t *procedure) {
    for (const symbol_t *p = table->addressed; p; p = p->addressed) {
        if (p == procedure) {
            return;
        }
    }
    procedure->addressed = table->addressed;
    table->addressed     = procedure;
}

/**
 * A TYPE's constructor that may be called without arguments, the one that
 * makes its records when nothing else is said (DIM r AS T): one without
 * parameters, else one whose parameters all have values.
 *
 * @param type  the TYPE
 * @return      the constructor, or NULL if it has none such
 */
const symbol_t *symbols_default_constructor(const symbol_t *type) {
    for (const symbol_t *c = type->constructors; c; c = c->next) {
        if (c->parameters == 0) {
            return c;
        }
    }
    for (const symbol_t *c = type->constructors; c; c = c->next) {
        if (symbols_arguments_fit(c, NULL)) {
            return c;
        }
    }
    return NULL;
}

/**
 * How many steps a TYPE is from a base it extends: 1 if it extends the
 * base itself, 2 if it extends a TYPE that does, and so on (FreeBASIC's
 * symbGetUDTBaseLevel).
 *
 * @param type  the TYPE
 * @param base  the other TYPE
 * @return      the steps; 0 if the TYPE does not extend the base (or is it)
 */
uint32_t symbols_base_level(const symbol_t *type, const symbol_t *base) {
    uint32_t level = 1;
    for (const symbol_t *t = type ? type->base : NULL; t; t = t->base, level++) {
        if (t == base) {
            return level;
        }
    }
    return 0;
}

/**
 * Adds a symbol to a list, named after a node. The name is copied, so the
 * symbol outlives the source text (a line typed at READY.).
 *
 * @param arena  where the symbol is taken from
 * @param list   the list, which gets it in front
 * @param named  the node whose text is the name
 * @param kind   what the symbol is
 * @return       the symbol, everything else zero
 */
symbol_t *symbols_add(ast_arena_t *arena, symbol_t **list, const ast_node_t *named,
                      symbol_kind_t kind) {
    symbol_t *s = ast_alloc(arena, sizeof(symbol_t), named->line);
    *s          = (symbol_t){ 0 };
    s->kind     = kind;
    s->line     = named->line;

    /* The lexer keeps names to BASIC_NAME_MAX characters. */
    s->length = named->length;
    for (uint32_t i = 0; i < named->length && i < BASIC_NAME_MAX; i++) {
        s->name[i] = named->text[i];
    }
    s->next = *list;
    *list   = s;
    return s;
}

/**
 * Whether a symbol of the main program is seen inside a SUB or FUNCTION.
 *
 * @param s  the symbol
 * @return   true for SUBs, FUNCTIONs, CONSTs, namespaces and DIM SHARED
 *           variables (a namespace's are all SHARED)
 */
static bool seen_inside(const symbol_t *s) {
    return s->kind == SYM_SUB || s->kind == SYM_FUNCTION || s->kind == SYM_CONST
           || s->kind == SYM_NAMESPACE || (s->flags & SYM_SHARED);
}

/**
 * Whether a NAME or MEMBER, resolved, names a place a value can be put in:
 * a variable, an array element, or a field of one of them (BASE is THIS).
 * A field of a FUNCTION's result or of a record made on the spot is no
 * place.
 *
 * @param node  the NAME or MEMBER
 * @return      true if it is a place
 */
bool symbols_is_place(const ast_node_t *node) {
    while (node->kind == AST_MEMBER) {
        if (symbols_is_method(node->symbol)) {
            return false; /* a member FUNCTION's result */
        }
        node = node->b;
    }
    if (node->kind == AST_DEREF) {
        return true; /* what a pointer points to */
    }
    return (node->kind == AST_NAME || node->kind == AST_BASE)
           && (node->symbol->kind == SYM_VARIABLE || node->symbol->kind == SYM_ARRAY);
}

/**
 * Finds what a name stands for where it is used: in the innermost scope
 * that has it, going outwards (a namespace's scope among them, inside it);
 * else a member of a namespace USING names, as fbc looks in those last
 * (symb.bas, hsymbLookupNS). A TYPE is found only where no scope has
 * anything else of its name (TYPE true leaves TRUE as it was).
 *
 * @param scope   the scope it is used in
 * @param name    the name
 * @param length  its length
 * @return        the symbol, or NULL if the name is not declared there
 */
symbol_t *symbols_lookup(const scope_t *scope, const char *name, uint32_t length) {
    bool      ambiguous;
    symbol_t *sym = symbols_lookup_here(scope, name, length);
    if (!sym) {
        sym = symbols_imported(scope, name, length, false, &ambiguous);
    }
    if (!sym) {
        sym = symbols_imported(scope, name, length, true, &ambiguous);
    }
    return sym;
}

/**
 * Finds an element of one of a scope's ENUMs not written EXPLICIT, which
 * fbc imports into the scope.
 *
 * @param list    the scope's symbols
 * @param name    the name
 * @param length  its length
 * @return        the element, or NULL if none has the name
 */
static symbol_t *enum_element(const symbol_t *list, const char *name, uint32_t length) {
    for (const symbol_t *t = list; t; t = t->next) {
        if (t->kind == SYM_TYPE && (t->flags & SYM_ENUM) && !(t->node->flags & AST_EXPLICIT)) {
            symbol_t *sym = symbols_find(t->statics, name, length);
            if (sym) {
                return sym;
            }
        }
    }
    return NULL;
}

/**
 * Finds a member of a namespace, or of the program itself (..name): one
 * declared in it, past its TYPEs, else a TYPE, else an element of one of
 * its ENUMs not written EXPLICIT, which fbc imports into the namespace.
 *
 * @param scope   the namespace's scope, or the main program's
 * @param name    the name
 * @param length  its length
 * @return        the member, or NULL if it has none of the name
 */
symbol_t *symbols_member(const scope_t *scope, const char *name, uint32_t length) {
    symbol_t *list = scope->symbols;
    symbol_t *sym  = symbols_find_kind(list, name, length, false);
    if (!sym) {
        sym = symbols_find_kind(list, name, length, true);
    }
    return sym ? sym : enum_element(list, name, length);
}

/**
 * Finds a name among the members of the namespaces USING names in a scope
 * or one around it, the elements of their ENUMs not written EXPLICIT
 * among them. Two namespaces with a member of the name leave it to
 * their names, as fbc says (AMBIGUOUS SYMBOL ACCESS ...).
 *
 * @param scope      the scope it is used in
 * @param name       the name
 * @param length     its length
 * @param type       true to look for a TYPE, false for anything else
 * @param ambiguous  gets whether two namespaces have one
 * @return           the first found, or NULL if none has one
 */
symbol_t *symbols_imported(const scope_t *scope, const char *name, uint32_t length, bool type,
                           bool *ambiguous) {
    symbol_t *found = NULL;
    *ambiguous      = false;
    for (const scope_t *at = scope; at; at = at->outer) {
        for (const import_t *i = at->imports; i; i = i->next) {
            symbol_t *list = i->space->members->symbols;
            symbol_t *sym  = symbols_find_kind(list, name, length, type);
            if (!sym && !type) {
                sym = enum_element(list, name, length); /* FB's SC_ESCAPE, of its ENUM */
            }
            if (sym && found && sym != found) {
                *ambiguous = true;
            }
            found = found ? found : sym;
        }
    }
    return found;
}

/**
 * Finds what a name stands for in a scope or one around it, as
 * symbols_lookup does, but not among the namespaces USING names.
 *
 * @param scope   the scope it is used in
 * @param name    the name
 * @param length  its length
 * @return        the symbol, or NULL if the name is not declared there
 */
symbol_t *symbols_lookup_here(const scope_t *scope, const char *name, uint32_t length) {
    bool inside = false; /* past a SUB's or FUNCTION's own scope */

    for (const scope_t *at = scope; at; at = at->outer) {
        symbol_t *s = symbols_find_kind(at->symbols, name, length, false);
        if (s && (!inside || seen_inside(s))) {
            return s;
        }
        inside = inside || at->procedure;
    }

    /* A TYPE is seen in every block inside the one it stands in. */
    for (const scope_t *at = scope; at; at = at->outer) {
        symbol_t *s = symbols_find_kind(at->symbols, name, length, true);
        if (s) {
            return s;
        }
    }
    return NULL;
}

/**
 * Gives a variable or array the slot its value lives in: the next in the
 * frame of the procedure it belongs to, or the next global one, and adds
 * it to the list of that frame's or of the globals (for the layout pass),
 * once.
 *
 * @param table      the main program's symbols
 * @param procedure  the SUB or FUNCTION whose frame it is in; NULL for a
 *                   global slot
 * @param sym        the variable
 */
void symbols_give_slot(symbols_t *table, symbol_t *procedure, symbol_t *sym) {
    symbol_t **list = procedure ? &procedure->locals : &table->slotted;
    if (procedure) {
        sym->flags |= SYM_LOCAL;
        sym->slot = procedure->frame++;
    } else {
        sym->slot = table->globals++;
    }

    /* TRUE or FALSE a CONST takes over again (at READY.) is on it already. */
    if (!(sym->flags & SYM_SLOTTED)) {
        sym->flags |= SYM_SLOTTED;
        sym->slotted = *list;
        *list        = sym;
    }
}

/* fbc's array descriptor (FBARRAY): six 8-byte fields, then three for each
 * dimension; one sized only as it runs has room for the most. */
#define DESCRIPTOR_SIZE      48
#define DESCRIPTOR_DIMENSION 24
#define DIMENSIONS_MOST      8

/**
 * Whether a slot holds an address: of what a BYREF parameter, a
 * reference, THIS or an array parameter stands for, or of the record a
 * WITH block works on.
 *
 * @param sym  the variable
 * @return     true if it does
 */
bool symbols_holds_address(const symbol_t *sym) {
    /* A WITH's has no name. One with a name may be of a line at READY. before
     * this one, its node gone. */
    if (sym->length == 0 && sym->node && sym->node->kind == AST_WITH) {
        return true;
    }
    return (sym->flags & SYM_BYREF) || (sym->kind == SYM_ARRAY && (sym->flags & SYM_PARAMETER));
}

/**
 * The bytes a variable's slot takes in memory: an address (holds_address),
 * an array's descriptor, or the value itself (symbol_t.size).
 *
 * @param sym  the variable or array, laid out
 * @return     the bytes
 */
uint64_t symbols_storage(const symbol_t *sym) {
    if (symbols_holds_address(sym)) {
        return 8;
    }
    if (sym->kind == SYM_ARRAY) {
        bool     sized_later = (sym->flags & SYM_DYNAMIC) || sym->dimensions == 0;
        uint32_t dimensions  = sized_later ? DIMENSIONS_MOST : sym->dimensions;
        return DESCRIPTOR_SIZE + DESCRIPTOR_DIMENSION * (uint64_t)dimensions;
    }
    return sym->size;
}

/**
 * The alignment a variable's slot needs in memory (symbols_storage).
 *
 * @param sym  the variable or array, laid out
 * @return     the alignment
 */
uint32_t symbols_storage_align(const symbol_t *sym) {
    if (symbols_holds_address(sym) || sym->kind == SYM_ARRAY) {
        return 8;
    }
    return sym->align ? sym->align : 1;
}

/**
 * The type of what a bit field reads, as fbc's astAccessBitfield gives
 * it: its bits masked as a UINTEGER; a BOOLEAN's, in a byte of its own,
 * as an INTEGER. A BOOLEAN joined to the bytes of a wider bit field is of
 * their type for fbc, so reads as any other.
 *
 * @param field  the bit field, laid out
 * @return       TOK_UINTEGER or TOK_INTEGER
 */
token_type_t symbols_bits_type(const symbol_t *field) {
    return field->declared == TOK_BOOLEAN && field->size == 1 ? TOK_INTEGER : TOK_UINTEGER;
}

/**
 * Whether an expression is a bit field of a record: a place whose
 * address fbc cannot take, so that @, VARPTR and references refuse it,
 * and a BYREF parameter, READ and INPUT, which fbc passes it to by its
 * address, too.
 *
 * @param node  the expression, resolved
 * @return      true for a MEMBER naming a bit field
 */
bool symbols_is_bits(const ast_node_t *node) {
    return node->kind == AST_MEMBER && node->symbol && node->symbol->bits;
}
