/*
 * Pointer types (FreeBASIC's PTR): what a pointer points to, as the
 * semantic analysis sees it.
 *
 * A type written with PTR is TOK_PTR, its POINTEE the type pointed to
 * (rule_type). A variable, field, parameter or FUNCTION of a pointer type
 * holds an address, which BASIC keeps as a UINTEGER: its declared type
 * is TOK_UINTEGER, and its target the type pointed to, a symbol of its
 * own that describes a value of it, as a variable's symbol does (type,
 * declared, record, width, target again for a pointer to a pointer). A
 * DEREF has that symbol, so that it is a place of that type.
 */
#include "basic/visitors/visitors.h"
#include "lib/analyzer.h"
#include "lib/lib.h"

/**
 * The type keyword a symbol of a type has as declared: a pointer's is
 * UINTEGER, the address it holds.
 *
 * @param op  the type's keyword, as a DECL has it
 * @return    the keyword its symbol is declared with
 */
token_type_t pointer_declared(token_type_t op) {
    return op == TOK_PTR ? TOK_UINTEGER : op;
}

/**
 * Makes the symbols of a procedure type's parameters, as a procedure's
 * are (resolve_symbols), but in no scope: their names are not seen.
 *
 * @param s          the analysis
 * @param signature  the SIGNATURE
 */
static void signature_parameters(semantic_t *s, ast_node_t *signature) {
    for (ast_node_t *param = signature->a; param; param = param->next) {
        bool      array = param->flags & AST_ARRAY;
        symbol_t *sym   = ast_alloc(s->symbols->arena, sizeof(symbol_t), param->line);
        *sym            = (symbol_t){ .kind = array ? SYM_ARRAY : SYM_VARIABLE };
        sym->line       = param->line;
        sym->node       = param;
        sym->type       = semantic_keyword_type(param->op);
        sym->flags      = SYM_PARAMETER | (array ? SYM_DYNAMIC : 0);
        sym->flags |= semantic_byref(param) ? SYM_BYREF : 0;
        sym->flags |= (param->flags & AST_READONLY) ? SYM_READONLY : 0;
        sym->flags |= (param->flags & AST_ZSTRING) ? SYM_ZSTRING : 0;
        pointer_give_type(s, sym, param);
        param->symbol = sym;
    }
}

/**
 * Makes the symbol of a procedure type, SUB(parameters) or
 * FUNCTION(parameters) AS type: what a procedure pointer points to,
 * described as a SUB or FUNCTION is (its node the SIGNATURE, which has
 * its parameters and result type), so that a call through the pointer is
 * checked as one of a procedure (symbols_same_procedure).
 *
 * @param s        the analysis
 * @param pointee  the POINTEE, of op TOK_SUB or TOK_FUNCTION
 * @return         the symbol
 */
static symbol_t *procedure_type(semantic_t *s, const ast_node_t *pointee) {
    ast_node_t *signature = pointee->body;
    symbol_t   *sym       = ast_alloc(s->symbols->arena, sizeof(symbol_t), pointee->line);
    bool        function  = pointee->op == TOK_FUNCTION;
    *sym                  = (symbol_t){ .kind = function ? SYM_FUNCTION : SYM_SUB };
    sym->line             = pointee->line;
    sym->node             = signature;
    sym->parameters       = ast_list_count(signature->a);
    sym->type             = function ? semantic_keyword_type(signature->op) : TYPE_NONE;
    sym->size             = 1; /* nothing to point to: no arithmetic of its own */
    sym->align            = 1;
    pointer_give_type(s, sym, signature);
    signature_parameters(s, signature);
    return sym;
}

/**
 * Makes the symbol of the type a POINTEE names.
 *
 * @param s        the analysis
 * @param pointee  the POINTEE
 * @return         the symbol, in the arena of the main program's symbols
 */
static symbol_t *new_target(semantic_t *s, const ast_node_t *pointee) {
    if (pointee->op == TOK_SUB || pointee->op == TOK_FUNCTION) {
        return procedure_type(s, pointee);
    }
    symbol_t *sym = ast_alloc(s->symbols->arena, sizeof(symbol_t), pointee->line);
    *sym          = (symbol_t){ .kind = SYM_VARIABLE, .line = pointee->line };
    if (pointee->op == TOK_ANY) {
        sym->type     = TYPE_NONE;
        sym->declared = TOK_ANY; /* ANY PTR: nothing known, a byte for arithmetic */
        sym->size     = 1;
        sym->align    = 1;
        return sym;
    }
    sym->type     = semantic_keyword_type(pointer_declared(pointee->op));
    sym->declared = pointer_declared(pointee->op);
    sym->record   = semantic_pointee(s, pointee);
    sym->target   = pointer_target(s, pointee);
    sym->width    = fixed_length(s, pointee);
    if (pointee->flags & AST_ZSTRING) {
        sym->flags |= SYM_ZSTRING; /* without a width: a ZSTRING of any length */
    }
    if (pointee->flags & AST_READONLY) {
        sym->flags |= SYM_READONLY;
    }
    return sym;
}

/**
 * The type a type written with PTR points to: the symbol of its POINTEE,
 * made once.
 *
 * @param s      the analysis
 * @param typed  the DECL, FUNCTION, DECLARE, CONVERT or POINTEE with the
 *               type
 * @return       the type pointed to, or NULL for a type that is no
 *               pointer
 */
const symbol_t *pointer_target(semantic_t *s, const ast_node_t *typed) {
    if (typed->op != TOK_PTR || !typed->c) {
        return NULL;
    }
    ast_node_t *pointee = typed->c;
    if (!pointee->symbol) {
        pointee->symbol = new_target(s, pointee);
    }
    return pointee->symbol;
}

/**
 * Gives a symbol the type a node has: its type, the keyword it is
 * declared with, its TYPE for a record, and what it points to for a
 * pointer.
 *
 * @param s      the analysis
 * @param sym    the symbol
 * @param typed  the DECL, FUNCTION or DECLARE with the type
 */
void pointer_give_type(semantic_t *s, symbol_t *sym, const ast_node_t *typed) {
    sym->declared = pointer_declared(typed->op);
    sym->record   = semantic_record(s, typed);
    sym->target   = pointer_target(s, typed);
}

/**
 * Whether two types as written are the same pointer type, or both no
 * pointer: alike down to what they point to, CONST or not included.
 *
 * @param s  the analysis
 * @param a  the one DECL, POINTEE, or procedure's result (SUB, FUNCTION
 *           or DECLARE)
 * @param b  the other
 * @return   true if they are
 */
bool pointer_same(semantic_t *s, const ast_node_t *a, const ast_node_t *b) {
    if (a->op != TOK_PTR || b->op != TOK_PTR) {
        return a->op == b->op;
    }
    const ast_node_t *x = a->c, *y = b->c;
    if (x->op == TOK_SUB || x->op == TOK_FUNCTION) {
        return x->op == y->op && symbols_same_procedure(pointer_target(s, a), pointer_target(s, b));
    }
    if (x->op != y->op || semantic_record(s, x) != semantic_record(s, y)
        || (x->flags & (AST_ZSTRING | AST_READONLY)) != (y->flags & (AST_ZSTRING | AST_READONLY))
        || fixed_length(s, x) != fixed_length(s, y)) {
        return false;
    }
    return pointer_same(s, x, y);
}

/**
 * Whether a pointer points to a TYPE that nothing defines (SYM_INCOMPLETE),
 * which it may not reach nor move over.
 *
 * @param target  the type pointed to
 * @return        true if it does
 */
bool pointer_incomplete(const symbol_t *target) {
    return target->record && (target->record->flags & SYM_INCOMPLETE);
}

/**
 * The size of what a pointer points to, for its arithmetic and to check
 * the memory it reaches: laid out once it is asked for.
 *
 * @param s       the analysis
 * @param target  the type pointed to
 * @return        its size in bytes
 */
uint64_t pointer_size(semantic_t *s, const symbol_t *target) {
    symbol_t *t = (symbol_t *)target; /* the targets are the analysis's own */
    if (pointer_incomplete(t)) {
        return 0; /* of a TYPE nothing defines: not known */
    }
    if (!t->size) {
        t->size  = size_of_symbol(s, t);
        t->align = align_of_symbol(s, t);
    }
    return t->size;
}

/**
 * The symbol of a value's type, of a place's: what a pointer to it points
 * to. Of a ZSTRING * n it is a ZSTRING of any length, as fbc's @ gives a
 * ZSTRING PTR; a STRING * n keeps its length.
 *
 * @param s      the analysis
 * @param place  the place, checked: a variable, an element, a field, or
 *               what a pointer points to
 * @return       the type
 */
static const symbol_t *value_of(semantic_t *s, const ast_node_t *place) {
    const symbol_t *from = place->symbol;
    if (place->kind == AST_DEREF) {
        return from;
    }
    if (from->width && (from->flags & SYM_ZSTRING)) {
        symbol_t *z = (symbol_t *)pointer_zstring(s, place->line);
        z->flags |= from->flags & SYM_READONLY;
        return z;
    }
    symbol_t *sym = ast_alloc(s->symbols->arena, sizeof(symbol_t), place->line);
    *sym          = (symbol_t){ .kind = SYM_VARIABLE, .line = place->line };
    sym->type     = from->type;
    sym->declared = from->declared;
    sym->record   = from->record;
    sym->target   = from->target;
    sym->width    = from->width;
    sym->flags    = from->flags & (SYM_ZSTRING | SYM_READONLY);
    pointer_size(s, sym);
    return sym;
}

/**
 * The type of a ZSTRING of any length, what STRPTR's, ERFN's and ERMN's
 * pointers point to.
 *
 * @param s     the analysis
 * @param line  the line it is used on
 * @return      the type
 */
const symbol_t *pointer_zstring(semantic_t *s, uint32_t line) {
    symbol_t *sym = ast_alloc(s->symbols->arena, sizeof(symbol_t), line);
    *sym          = (symbol_t){ .kind = SYM_VARIABLE, .line = line };
    sym->type     = TYPE_STRING;
    sym->declared = TOK_STRING;
    sym->flags    = SYM_ZSTRING;
    sym->size     = 1;
    sym->align    = 1;
    return sym;
}

/**
 * Whether a name stands for a SUB or FUNCTION itself, not its call: a NAME
 * without arguments (f or f(), as fbc takes them after @), or a TYPE's
 * member procedure after the TYPE's name, Type.name (or its name alone in
 * one of the TYPE's member procedures: resolve_symbols). After a record
 * (r.name) it is no such name.
 *
 * @param node  the operand, resolved
 * @return      the procedure, or NULL if it is no such name
 */
static symbol_t *procedure_named(const ast_node_t *node) {
    symbol_t *sym = node->symbol;
    if (!sym || (sym->kind != SYM_SUB && sym->kind != SYM_FUNCTION) || node->a) {
        return NULL;
    }
    if (node->kind == AST_NAME) {
        return sym;
    }
    const ast_node_t *base = node->b;
    bool              qualified =
        base && base->kind == AST_NAME && base->symbol && base->symbol->kind == SYM_TYPE;
    bool member = node->kind == AST_MEMBER && ((sym->flags & SYM_STATIC_MEMBER) || qualified);
    return member ? sym : NULL;
}

/**
 * Makes the parameter list of a member procedure's type as a pointer to it
 * has it: THIS first, then the procedure's own.
 *
 * @param s     the analysis
 * @param node  the procedure's node (or DECLARE), whose parameters follow
 * @param self  THIS's symbol
 * @return      a SIGNATURE with the list
 */
static ast_node_t *this_first(semantic_t *s, const ast_node_t *node, symbol_t *self) {
    ast_node_t *name  = ast_new(s->arena, AST_NAME, node->line);
    name->text        = self->record->name;
    name->length      = self->record->length;
    name->symbol      = (symbol_t *)self->record;
    ast_node_t *param = ast_new(s->arena, AST_DECL, node->line);
    param->op         = TOK_IDENTIFIER;
    param->c          = name;
    param->flags      = AST_BYREF | (self->flags & SYM_READONLY ? AST_READONLY : 0);
    param->symbol     = self;
    param->next       = node->a;
    ast_node_t *list  = ast_new(s->arena, AST_SIGNATURE, node->line);
    list->a           = param;
    return list;
}

/**
 * The procedure that @ of a procedure points to: the procedure itself, or
 * for a member procedure that is not STATIC its type as fbc gives it, a
 * SUB or FUNCTION whose first parameter is BYREF THIS AS the TYPE (CONST
 * for a CONST one), then the procedure's: made once, the procedure's
 * pair (symbol_t.paired).
 *
 * @param s     the analysis
 * @param proc  the SUB or FUNCTION
 * @return      what is pointed to
 */
static symbol_t *pointed_procedure(semantic_t *s, symbol_t *proc) {
    if (!symbols_is_method(proc) || (proc->flags & SYM_STATIC_MEMBER) || proc->paired) {
        return proc->paired ? proc->paired : proc;
    }
    ANALYZER_ASSUME(proc->owner); /* a method belongs to its TYPE */
    symbol_t *self = ast_alloc(s->symbols->arena, sizeof(symbol_t), proc->line);
    *self          = (symbol_t){ .kind = SYM_VARIABLE, .type = TYPE_RECORD, .line = proc->line };
    self->declared = TOK_IDENTIFIER;
    self->record   = proc->owner;
    self->flags    = SYM_BYREF | (proc->flags & SYM_CONST_SELF ? SYM_READONLY : 0);

    /* A procedure type, as AS SUB(...) makes one (procedure_type). */
    symbol_t *type   = ast_alloc(s->symbols->arena, sizeof(symbol_t), proc->line);
    *type            = (symbol_t){ .kind = proc->kind, .type = proc->type, .line = proc->line };
    type->declared   = proc->declared;
    type->record     = proc->record;
    type->target     = proc->target;
    type->width      = proc->width;
    type->flags      = proc->flags & (SYM_ZSTRING | SYM_READONLY);
    type->size       = 1;
    type->align      = 1;
    type->node       = this_first(s, proc->node, self);
    type->prototype  = proc->prototype ? this_first(s, proc->prototype, self) : NULL;
    type->parameters = proc->parameters + 1;
    memcpy(type->name, proc->name, sizeof type->name);
    type->length = proc->length;
    type->paired = proc;
    proc->paired = type;
    return type;
}

/**
 * The pointer to a member procedure, as @ gives it (pointed_procedure),
 * which the program may call through: its slot in its TYPE's table of
 * virtual procedures holds it (visitors/vtable.c).
 *
 * @param s     the analysis
 * @param proc  the member procedure
 * @return      what a pointer to it points to
 */
symbol_t *pointer_to_procedure(semantic_t *s, symbol_t *proc) {
    symbol_t *pointed = pointed_procedure(s, proc);
    symbols_address(s->symbols, pointed);
    return pointed;
}

/**
 * The first of the symbols a procedure's name may stand for, among
 * which namesake finds the others: its TYPE's member procedures, or its
 * namespace's or the main program's symbols.
 *
 * @param s      the analysis
 * @param first  the procedure the name stands for first
 * @return       the first of the list
 */
static symbol_t *namesakes(semantic_t *s, const symbol_t *first) {
    return first->owner  ? first->owner->methods
           : first->home ? first->home->symbols
                         : s->symbols->main.symbols;
}

/**
 * Whether a symbol is one of the procedures a name stands for: the one
 * it stands for first, or one of its name that overloads it (member
 * procedures of a name overload each other without OVERLOAD), a
 * PROPERTY's getter or setter only for a PROPERTY.
 *
 * @param m      the symbol
 * @param first  the procedure the name stands for first
 * @return       true if it is
 */
static bool namesake(const symbol_t *m, const symbol_t *first) {
    if (m == first) {
        return true;
    }
    bool overloads = m->owner || (m->flags & SYM_OVERLOADED);
    bool overload  = first->owner || (first->flags & SYM_OVERLOADED);
    return overloads && overload && symbols_named(m, first->name, first->length)
           && (m->flags & SYM_PROPERTY) == (first->flags & SYM_PROPERTY);
}

/**
 * The one of the procedures a name stands for that is declared first,
 * which @name and PROCPTR(name) give, as fbc gives the head of its
 * overloads (lists have the last declared first).
 *
 * @param s      the analysis
 * @param first  the procedure the name stands for first
 * @return       the one declared first
 */
static symbol_t *declared_first(semantic_t *s, symbol_t *first) {
    symbol_t *found = first;
    for (symbol_t *m = namesakes(s, first); m; m = m->next) {
        if (namesake(m, first)) {
            found = m;
        }
    }
    return found;
}

/**
 * Picks the procedure PROCPTR(name, type) names: of those of the name,
 * the one alike to the SUB or FUNCTION type, by its own parameters
 * (without THIS) and result, also where none overloads it. Any other type
 * is INVALID DATA TYPES, none alike NO MATCHING OVERLOADED FUNCTION, as
 * fbc says. fbc compares only the parameters' types, which gives a SUB's
 * address for a FUNCTION type, or a BYVAL one's for BYREF: a bug not
 * copied (docs/basic.md).
 *
 * @param s      the analysis
 * @param node   the ADDRESS, its type in its body
 * @param first  the procedure the name stands for first
 * @return       the one picked
 */
static symbol_t *typed_procedure(semantic_t *s, const ast_node_t *node, const symbol_t *first) {
    const symbol_t *type = node->body->op == TOK_PTR ? pointer_target(s, node->body) : NULL;
    if (!type || (type->kind != SYM_SUB && type->kind != SYM_FUNCTION)) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, node->line); /* PROCPTR(f, INTEGER) */
    }
    for (symbol_t *m = namesakes(s, first); m; m = m->next) {
        if (namesake(m, first) && symbols_same_procedure(m, type)) {
            return m;
        }
    }
    semantic_raise(s, BASIC_ERR_NO_MATCHING_OVERLOAD, node->line);
}

/**
 * Makes PROCPTR(name, VIRTUAL ...) the slot of the procedure in its TYPE's
 * table of virtual procedures, from 0 (vtable_slot), an INTEGER known
 * before the program runs; -1 for one that is not VIRTUAL or ABSTRACT, as
 * fbc gives it (also for one that overrides without being written so).
 *
 * @param node  the ADDRESS
 * @param proc  the procedure
 */
static void become_slot(ast_node_t *node, const symbol_t *proc) {
    int64_t slot = vtable_slot(proc);
    *node        = (ast_node_t){
        .kind = AST_NUMBER, .line = node->line, .numeric = TOK_INTEGER, .next = node->next
    };
    node->whole  = slot;
    node->number = (double)slot;
    node->type   = TYPE_DOUBLE;
}

/**
 * Checks @f or PROCPTR(f) of a SUB or FUNCTION: its address, a pointer to
 * it (pointed_procedure), which the program may then call through
 * (symbols_address). Of one that others of its name overload, the first
 * declared (declared_first), unless PROCPTR's type (typed_procedure) or
 * the pointer it is given to picks another (pointer_choose); PROCPTR
 * with VIRTUAL is its slot instead (become_slot). A PRIVATE member
 * procedure is ILLEGAL MEMBER ACCESS outside its TYPE's.
 *
 * @param s     the analysis
 * @param node  the ADDRESS
 * @return      true if it was one's, now checked
 */
bool pointer_procedure_address(semantic_t *s, ast_node_t *node) {
    symbol_t *proc = node->op == TOK_STRPTR ? NULL : procedure_named(node->a);
    if (!proc) {
        return false;
    }
    /* The procedure: the one the type says, else the first declared, unless
     * checked before (pointer_choose may have picked another since). */
    if (node->body) {
        proc = typed_procedure(s, node, proc);
    } else if (!node->target) {
        proc = declared_first(s, proc);
    }
    node->a->symbol = proc;
    semantic_access(s, proc, BASIC_ERR_ILLEGAL_MEMBER_ACCESS, node->line);
    if (node->flags & AST_VIRTUAL) {
        become_slot(node, proc);
        return true;
    }
    node->target = pointer_to_procedure(s, proc);
    node->type   = TYPE_DOUBLE;
    return true;
}

/**
 * Picks among the procedures of a name the one whose address a procedure
 * pointer of a type takes, as fbc does: the one alike to the type
 * (symbols_same_procedure; for a member procedure that is not STATIC,
 * THIS is its first parameter). Else the address stays the first's, which
 * fbc gives too (with a warning); a call through it is then ILLEGAL
 * ADDRESS.
 *
 * @param s       the analysis
 * @param value   the value given to the pointer, checked
 * @param target  what the pointer points to, or NULL for no pointer
 */
void pointer_choose(semantic_t *s, ast_node_t *value, const symbol_t *target) {
    /* Member procedures of a name overload each other without OVERLOAD. */
    const symbol_t *first = value->kind == AST_ADDRESS ? value->a->symbol : NULL;
    if (!target || (target->kind != SYM_SUB && target->kind != SYM_FUNCTION) || !value->target
        || !first || !(first->owner || (first->flags & SYM_OVERLOADED)) || value->body) {
        return; /* PROCPTR(f, type) has picked one already */
    }
    for (symbol_t *m = namesakes(s, first); m; m = m->next) {
        if (!namesake(m, first)) {
            continue;
        }
        symbol_t *pointed = pointed_procedure(s, m);
        if (symbols_same_procedure(pointed, target)) {
            symbols_address(s->symbols, pointed);
            value->target    = pointed;
            value->a->symbol = m;
            return;
        }
    }
}

/**
 * Checks @x, VARPTR(x), STRPTR(s) or SADD(s): an address, a pointer to x's
 * type, or to a ZSTRING for a string's text. x must be a place: a
 * variable, an element, a field, or what a pointer points to (INVALID
 * DATA TYPES, as fbc says of anything else).
 *
 * @param s     the analysis
 * @param node  the ADDRESS
 * @return      its type, a number
 */
basic_type_t pointer_address_type(semantic_t *s, ast_node_t *node) {
    if (pointer_procedure_address(s, node)) {
        return TYPE_DOUBLE;
    }
    if (node->op == TOK_PROCPTR) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, node->line); /* PROCPTR(x) */
    }
    basic_type_t type = check_expression(s, node->a);
    bool         text = node->flags & AST_TEXT; /* a string argument's: any value */
    if ((!symbols_is_place(node->a) && !text) || symbols_is_bits(node->a)) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, node->line); /* @5, @r.bits */
    }
    if (node->op == TOK_STRPTR) {
        if (type != TYPE_STRING) {
            semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line);
        }
        node->target = pointer_zstring(s, node->line);
    } else {
        node->target = value_of(s, node->a);
    }
    return TYPE_DOUBLE;
}

/**
 * Checks an expression that must be a pointer: EXPECTED POINTER, as fbc
 * says, if it is not one.
 *
 * @param s     the analysis
 * @param node  the expression
 * @param line  the line, for the error
 * @return      what it points to
 */
const symbol_t *pointer_expected(semantic_t *s, ast_node_t *node, uint32_t line) {
    check_expression(s, node);
    if (!node->target) {
        semantic_raise(s, BASIC_ERR_EXPECTED_POINTER, line);
    }
    return node->target;
}

/**
 * Checks *p, or the p of p->field: p must be a pointer (EXPECTED
 * POINTER), to a type that is known (INCOMPLETE TYPE for ANY PTR, as fbc
 * says). What it points to is a place of that type.
 *
 * @param s     the analysis
 * @param node  the DEREF
 * @return      the type pointed to
 */
basic_type_t pointer_deref_type(semantic_t *s, ast_node_t *node) {
    const symbol_t *target = pointer_expected(s, node->a, node->line);
    if (target->declared == TOK_ANY || pointer_incomplete(target)) {
        semantic_raise(s, BASIC_ERR_INCOMPLETE_TYPE, node->line);
    }
    if (target->kind == SYM_SUB || target->kind == SYM_FUNCTION) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line); /* *f: no place, as fbc says */
    }
    pointer_size(s, target);
    node->symbol = (symbol_t *)target;
    node->target = target->target;
    if ((node->flags & AST_BYTE) && pointer_byte(s, node)) {
        return TYPE_DOUBLE; /* taken as a number before, checked again */
    }
    return target->type;
}

/**
 * Whether an expression is a pointer, as far as is known before it is
 * checked: a variable's, element's, field's or FUNCTION's, or another
 * expression, which is checked for it.
 *
 * @param s     the analysis
 * @param node  the expression, resolved
 * @return      true if it is one
 */
static bool is_pointer(semantic_t *s, ast_node_t *node) {
    if (node->kind == AST_NAME || node->kind == AST_MEMBER) {
        return node->symbol && node->symbol->target;
    }
    if (node->kind == AST_NUMBER || node->kind == AST_STRING || node->kind == AST_IIF) {
        return false;
    }
    check_expression(s, node);
    return node->target != NULL;
}

/**
 * Makes p[i], a pointer indexed, what it points to i further on: the
 * INDEX becomes *(p + i), a DEREF.
 *
 * @param s     the analysis
 * @param node  the INDEX, resolved
 * @return      true if it was a pointer's, now checked
 */
bool pointer_index(semantic_t *s, ast_node_t *node) {
    if (!is_pointer(s, node->a)) {
        return false;
    }
    if (pointer_incomplete(pointer_expected(s, node->a, node->line))) {
        semantic_raise(s, BASIC_ERR_INCOMPLETE_TYPE, node->line); /* not p + i's mismatch */
    }
    ast_node_t *sum = ast_new(s->arena, AST_BINARY, node->line);
    sum->op         = TOK_PLUS;
    sum->a          = node->a;
    sum->b          = node->b;
    node->kind      = AST_DEREF;
    node->op        = TOK_STAR;
    node->a         = sum;
    node->b         = NULL;
    node->type      = pointer_deref_type(s, node);
    return true;
}

/**
 * Whether an expression is what a ZSTRING PTR points to (*z, z[i]), a
 * string fbc also takes as its first character's code.
 *
 * @param node  the expression, checked
 * @return      true if it is
 */
bool pointer_reaches_zstring(const ast_node_t *node) {
    const symbol_t *target = node->kind == AST_DEREF ? node->symbol : NULL;
    return target && target->type == TYPE_STRING && (target->flags & SYM_ZSTRING) && !target->width;
}

/**
 * Whether a parameter is a ZSTRING PTR, which fbc lets take any string
 * argument: the address of its text (hStrArgToStrPtrParam).
 *
 * @param param  the parameter's DECL
 * @return       true if it is
 */
bool pointer_takes_text(const ast_node_t *param) {
    const symbol_t *target = param->op == TOK_PTR && param->symbol ? param->symbol->target : NULL;
    return target && target->type == TYPE_STRING && (target->flags & SYM_ZSTRING)
           && !(param->flags & AST_ARRAY);
}

/**
 * Makes what a ZSTRING PTR points to (*z, z[i]) its first character, a
 * UBYTE, where it meets a number: fbc takes a ZSTRING a pointer reaches as
 * a UBYTE then (ast-node-bop.bas, astNewBOP; astNewASSIGN), so z[0] = 65
 * puts in an "A" and z[1] + 0 is its code; AST_BYTE keeps it so when it
 * is checked again. Anything else is left as it is.
 *
 * @param s     the analysis
 * @param node  the expression, checked
 * @return      true if it was one, now a number
 */
bool pointer_byte(semantic_t *s, ast_node_t *node) {
    if (!pointer_reaches_zstring(node)) {
        return false;
    }
    const symbol_t *target = node->symbol;
    symbol_t       *byte   = ast_alloc(s->symbols->arena, sizeof(symbol_t), node->line);
    *byte                  = (symbol_t){ .kind = SYM_VARIABLE, .line = node->line };
    byte->type             = TYPE_DOUBLE;
    byte->declared         = TOK_UBYTE;
    byte->flags            = target->flags & SYM_READONLY;
    byte->size             = 1;
    byte->align            = 1;
    node->symbol           = byte;
    node->type             = TYPE_DOUBLE;
    node->flags |= AST_BYTE;
    return true;
}

/**
 * Checks an operator with a pointer among its operands, as fbc allows
 * them: a pointer plus or minus a whole number is a pointer of its type
 * (its arithmetic counts what it points to); a pointer minus one of the
 * same type is how many of those lie between them, an INTEGER; pointers
 * compare with each other and with numbers. Anything else is TYPE
 * MISMATCH.
 *
 * @param s     the analysis
 * @param node  the BINARY, its operands checked numbers
 * @return      true if a pointer is among them
 */
bool pointer_binary(semantic_t *s, ast_node_t *node) {
    const symbol_t *a = node->a->target, *b = node->b->target;
    const symbol_t *pointer = a ? a : b;
    if (!pointer) {
        return false;
    }
    bool procedure = pointer->kind == SYM_SUB || pointer->kind == SYM_FUNCTION;
    switch (node->op) {
    case TOK_EQUAL:
    case TOK_UNEQUAL:
    case TOK_LESS:
    case TOK_GREATER:
    case TOK_LESS_EQUAL:
    case TOK_GREATER_EQUAL:
        return true;
    case TOK_PLUS:
        if ((a && b) || procedure || pointer_incomplete(pointer)) {
            break; /* f + 1: no arithmetic of a procedure pointer, as fbc says */
        }
        node->target = pointer;
        pointer_size(s, pointer);
        return true;
    case TOK_MINUS:
        if (!a || procedure || pointer_incomplete(a)
            || (b && (b->declared != a->declared || b->record != a->record))) {
            break;
        }
        node->target = b ? NULL : a;
        pointer_size(s, a);
        return true;
    default:
        break;
    }
    semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line);
}

/**
 * Checks a compound assignment to a pointer, as fbc allows them: p += n
 * and p -= n move it by a count of what it points to; any other is TYPE
 * MISMATCH, and so is a pointer added to one.
 *
 * @param s     the analysis
 * @param node  the ASSIGN, its target and value checked
 */
void pointer_compound(semantic_t *s, ast_node_t *node) {
    ast_node_t     *a      = node->a;
    const symbol_t *target = a->kind == AST_DEREF || !a->symbol ? a->target : a->symbol->target;
    if (!target || node->op == TOK_EQUAL) {
        return;
    }
    bool procedure = target->kind == SYM_SUB || target->kind == SYM_FUNCTION;
    if ((node->op != TOK_PLUS && node->op != TOK_MINUS) || node->b->target || procedure
        || pointer_incomplete(target)) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line);
    }
    a->target = target;
    pointer_size(s, target);
}

/**
 * The type ANY PTR points to, what ALLOCATE, CALLOCATE and REALLOCATE give
 * a pointer to: nothing known, a byte for arithmetic.
 *
 * @param s     the analysis
 * @param line  the line it is used on
 * @return      the type
 */
const symbol_t *pointer_any(semantic_t *s, uint32_t line) {
    symbol_t *sym = ast_alloc(s->symbols->arena, sizeof(symbol_t), line);
    *sym          = (symbol_t){ .kind = SYM_VARIABLE, .line = line };
    sym->type     = TYPE_NONE;
    sym->declared = TOK_ANY;
    sym->size     = 1;
    sym->align    = 1;
    return sym;
}
