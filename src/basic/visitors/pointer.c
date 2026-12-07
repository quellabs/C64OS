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
    sym->record   = semantic_record(s, pointee);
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
 * pointer: alike down to what they point to.
 *
 * @param s  the analysis
 * @param a  the one DECL or POINTEE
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
        || (x->flags & AST_ZSTRING) != (y->flags & AST_ZSTRING)
        || fixed_length(s, x) != fixed_length(s, y)) {
        return false;
    }
    return pointer_same(s, x, y);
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
    if (!t->size) {
        t->size  = size_of_symbol(s, t);
        t->align = align_of_symbol(s, t);
    }
    return t->size;
}

/**
 * The symbol of a value's type, of a place's: what a pointer to it points
 * to.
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
 * STATIC member procedure, Type.name.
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
    bool member = node->kind == AST_MEMBER && (sym->flags & SYM_STATIC_MEMBER);
    return member ? sym : NULL;
}

/**
 * Checks @f or PROCPTR(f) of a SUB or FUNCTION: its address, a pointer to
 * it, which the program may then call through (symbols_address). Of one
 * that others of its name overload, the first, unless the pointer it is
 * given to picks another (pointer_choose).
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
    symbols_address(s->symbols, proc);
    node->target = proc;
    node->type   = TYPE_DOUBLE;
    return true;
}

/**
 * Picks among the procedures of a name the one whose address a procedure
 * pointer of a type takes, as fbc does: the one alike to the type
 * (symbols_same_procedure). Else the address stays the first's, which
 * fbc gives too (with a warning); a call through it is then ILLEGAL
 * ADDRESS.
 *
 * @param s       the analysis
 * @param value   the value given to the pointer, checked
 * @param target  what the pointer points to, or NULL for no pointer
 */
void pointer_choose(semantic_t *s, ast_node_t *value, const symbol_t *target) {
    if (!target || (target->kind != SYM_SUB && target->kind != SYM_FUNCTION)
        || value->kind != AST_ADDRESS || !value->target
        || !(value->target->flags & SYM_OVERLOADED)) {
        return;
    }
    const symbol_t *first = value->target;
    symbol_t       *m     = first->home ? first->home->symbols : s->symbols->main.symbols;
    for (; m; m = m->next) {
        if ((m->flags & SYM_OVERLOADED) && symbols_named(m, first->name, first->length)
            && symbols_same_procedure(m, target)) {
            symbols_address(s->symbols, m);
            value->target    = m;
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
    if (!symbols_is_place(node->a)) {
        semantic_raise(s, BASIC_ERR_INVALID_DATA_TYPES, node->line);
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
    if (target->declared == TOK_ANY) {
        semantic_raise(s, BASIC_ERR_INCOMPLETE_TYPE, node->line);
    }
    if (target->kind == SYM_SUB || target->kind == SYM_FUNCTION) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line); /* *f: no place, as fbc says */
    }
    pointer_size(s, target);
    node->symbol = (symbol_t *)target;
    node->target = target->target;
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
        if ((a && b) || procedure) {
            break; /* f + 1: no arithmetic of a procedure pointer, as fbc says */
        }
        node->target = pointer;
        pointer_size(s, pointer);
        return true;
    case TOK_MINUS:
        if (!a || procedure || (b && (b->declared != a->declared || b->record != a->record))) {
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
    if ((node->op != TOK_PLUS && node->op != TOK_MINUS) || node->b->target || procedure) {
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
