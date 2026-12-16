/*
 * BASIC's semantic analysis (semantic.h): runs the passes in visitors/.
 */
#include "basic/semantic.h"
#include "basic/numeric.h"
#include "basic/interpreter/number.h"
#include "basic/visitors/visitors.h"

/**
 * Sets up the analysis of a program, or of a line typed at READY.
 *
 * @param s        the analysis
 * @param symbols  the main program's symbols (at READY., the prompt's)
 * @param arena    where scopes, labels and other symbols are taken from
 * @param prompt   true for a line typed at READY.
 * @param errors   where errors are raised to
 */
void semantic_init(semantic_t *s, symbols_t *symbols, ast_arena_t *arena, bool prompt,
                   basic_error_t *errors) {
    s->symbols   = symbols;
    s->arena     = arena;
    s->errors    = errors;
    s->prompt    = prompt;
    s->labels    = NULL;
    s->within    = NULL;
    s->procedure = NULL;
    s->scope     = NULL;
    s->deferred  = 0;
}

/**
 * Raises an error that fbc finds where it reads a name or the end of its
 * arguments (an undeclared name, a "(" after a scalar, a count of
 * arguments), so before a parse error later on its line: as
 * semantic_raise, but on a source stopped at a parse error (semantic_again)
 * it stands on the parse error's line too.
 *
 * @param s     the analysis
 * @param code  what went wrong
 * @param line  the line it is on
 */
__attribute__((noreturn)) void semantic_raise_early(semantic_t *s, basic_error_code_t code,
                                                    uint32_t line) {
    if (s->deferred && line >= s->deferred_at) {
        basic_raise(s->errors, s->deferred, s->deferred_line);
    }
    basic_raise(s->errors, code, line);
}

/**
 * Raises an error found by the analysis; or the deferred one instead, if
 * fbc would report that first, at a line before this one. On a source
 * stopped at a parse error, the parse error is reported instead of one on
 * its line: fbc stops at it before it checks the statement it is in. It
 * is reported instead of UNDEFINED REFERENCE on any line too: that is the
 * linker's, which fbc never gets to, and the definitions after the parse
 * error are not in the source checked.
 *
 * @param s     the analysis
 * @param code  what went wrong
 * @param line  the line it is on
 */
__attribute__((noreturn)) void semantic_raise(semantic_t *s, basic_error_code_t code,
                                              uint32_t line) {
    const basic_error_t *e      = s->errors;
    bool                 linker = code == BASIC_ERR_UNDEFINED_REFERENCE;
    if (e->halt && (line >= e->halt_line || linker) && !(s->deferred && line >= s->deferred_at)) {
        basic_raise(s->errors, e->halt_code, e->halt_line);
    }
    semantic_raise_early(s, code, line);
}

/**
 * Raises the error fbc gives for "(" after a name that takes none (a
 * CONST, a field, a scalar without indexes): fbc's parser ends the operand
 * before the "(", so the error is whatever the statement expected there.
 * The parser finds it: REPARSE has the program parsed again, stopping at
 * that "(" (rule_arguments).
 *
 * @param s          the analysis
 * @param node       the NAME or MEMBER the "(" follows
 * @param cut_short  the error if that leaves a list of arguments short,
 *                   0 for EXPECTED ')'
 */
__attribute__((noreturn)) void semantic_cut(semantic_t *s, const ast_node_t *node,
                                            basic_error_code_t cut_short) {
    if (s->deferred && node->line >= s->deferred_at) {
        basic_raise(s->errors, s->deferred, s->deferred_line);
    }
    const char *at = node->text + node->length;
    while (*at == ' ' || *at == '\t') {
        at++;
    }
    s->errors->cut       = at;
    s->errors->cut_short = cut_short;
    basic_raise(s->errors, BASIC_ERR_REPARSE, node->line);
}

/**
 * Checks a call's arguments against its procedure's parameters: as many,
 * or fewer if those left out have values (symbols_arguments_fit). Else
 * ARGUMENT COUNT MISMATCH, or for any to a procedure without parameters
 * EXPECTED ')', as fbc reads none before the ")".
 *
 * @param s     the analysis
 * @param proc  the SUB or FUNCTION
 * @param args  the call's arguments
 * @param line  the call's line
 */
void semantic_expect_arguments(semantic_t *s, const symbol_t *proc, const ast_node_t *args,
                               uint32_t line) {
    if (!symbols_arguments_fit(proc, args)) {
        semantic_raise_early(s,
                             proc->parameters == 0 ? BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS
                                                   : BASIC_ERR_ARGUMENT_COUNT_MISMATCH,
                             line);
    }
}

/**
 * Notes an error that fbc reports later than where the analysis finds
 * it: errors on the line at or after it give way to it, and it is raised
 * when the analysis ends without one. The one reported first is kept.
 *
 * @param s     the analysis
 * @param code  what went wrong
 * @param line  the line it is reported on, 0 for none
 * @param at    where fbc reports it: the line of the statement it comes before
 */
void semantic_defer(semantic_t *s, basic_error_code_t code, uint32_t line, uint32_t at) {
    if (s->deferred && s->deferred_at <= at) {
        return;
    }
    s->deferred      = code;
    s->deferred_line = line;
    s->deferred_at   = at;
}

/**
 * After an error while a line or program is checked, prepares to check it
 * again if that tells better what fbc reports: after REPARSE, parsed to
 * the cut (semantic_cut); after a parse error, parsed up to it and
 * analysed, as fbc reports errors before it first.
 *
 * @param e  the error
 * @return   true if it is to be checked again
 */
bool semantic_again(basic_error_t *e) {
    if (e->code == BASIC_ERR_REPARSE) {
        return true;
    }
    if (!e->position || e->cut || e->halt) {
        return false;
    }
    e->halt      = e->position;
    e->halt_code = e->code;
    e->halt_line = e->line;
    e->position  = NULL;
    return true;
}

/**
 * Ends the checks after an error. The parser failing again on the source
 * stopped at a parse error (where it cannot stand in for what is missing)
 * leaves that parse error standing; but a parse error before where the
 * preprocessor found one is reported, as fbc reads a program once.
 *
 * @param e  the error
 */
void semantic_done(basic_error_t *e) {
    bool before =
        e->preprocessed && e->halt == e->preprocessed && e->position && e->position < e->halt;
    if (e->halt && e->position && !e->cut && !before) {
        e->code = e->halt_code;
        e->line = e->halt_line;
    }
    e->position     = NULL;
    e->preprocessed = NULL;
    e->halt         = NULL;
    e->cut          = NULL;
}

/**
 * The type of value a type's keyword stands for: STRING for STRING, DOUBLE
 * for DOUBLE and the whole-number types (stored as DOUBLE for now), RECORD
 * for the name of a TYPE.
 *
 * @param keyword  the type's keyword, such as TOK_INTEGER; TOK_IDENTIFIER
 *                 for a TYPE's name
 * @return         its type
 */
basic_type_t semantic_keyword_type(token_type_t keyword) {
    if (keyword == TOK_IDENTIFIER) {
        return TYPE_RECORD;
    }
    return keyword == TOK_STRING ? TYPE_STRING : TYPE_DOUBLE;
}

/**
 * The TYPE a type a pointer points to names, if it names one: a TYPE that
 * nothing defines too (SYM_INCOMPLETE), as a pointer to it may be had.
 *
 * @param s      the analysis
 * @param typed  the POINTEE
 * @return       the TYPE's symbol, or NULL for a keyword's type; raises
 *               EXPECTED IDENTIFIER for a name that is no TYPE, as fbc
 */
const symbol_t *semantic_pointee(semantic_t *s, const ast_node_t *typed) {
    if (typed->op != TOK_IDENTIFIER) {
        return NULL;
    }
    const ast_node_t *name = typed->c;
    const symbol_t   *sym  = semantic_type(s, name);
    if (!sym) {
        semantic_raise(s, BASIC_ERR_EXPECTED_IDENTIFIER, name->line); /* as fbc */
    }
    return sym;
}

/**
 * The TYPE a declaration names as its type, if it names one. One that
 * nothing defines is INCOMPLETE TYPE: nothing of it may be had.
 *
 * @param s      the analysis
 * @param typed  the DECL or FUNCTION
 * @return       the TYPE's symbol, or NULL for a keyword's type; raises
 *               EXPECTED IDENTIFIER for a name that is no TYPE, as fbc
 */
const symbol_t *semantic_record(semantic_t *s, const ast_node_t *typed) {
    const symbol_t *sym = semantic_pointee(s, typed);
    if (sym && (sym->flags & SYM_INCOMPLETE)) {
        semantic_raise(s, BASIC_ERR_INCOMPLETE_TYPE, typed->line);
    }
    return sym;
}

/**
 * The ENUM a type as written names, directly or through an alias: it
 * stands for INTEGER then, and keeps the ENUM's NAME (collect_types).
 *
 * @param typed  the DECL, FUNCTION, DECLARE or CONVERT with the type
 * @return       the ENUM, or NULL for any other type
 */
const symbol_t *semantic_enum(const ast_node_t *typed) {
    const ast_node_t *name = typed->op == TOK_INTEGER ? typed->c : NULL;
    if (!name || name->kind != AST_NAME || !name->symbol) {
        return NULL;
    }
    return (name->symbol->flags & SYM_ENUM) && name->symbol->kind == SYM_TYPE ? name->symbol : NULL;
}

/**
 * The ENUM of a name inside a TYPE, or inside a base it extends, and so
 * on.
 *
 * @param type  the TYPE
 * @param name  the node with the name
 * @return      the ENUM, or NULL if none has the name
 */
symbol_t *semantic_inner_enum(const symbol_t *type, const ast_node_t *name) {
    for (const symbol_t *t = type; t; t = t->base) {
        for (symbol_t *e = t->enums; e; e = e->next) {
            if (symbols_named(e, name->text, name->length)) {
                return e;
            }
        }
    }
    return NULL;
}

/**
 * The scope the analysis is in: the block, procedure or namespace being
 * resolved (s->scope), else the main program's.
 *
 * @param s  the analysis
 * @return   the scope
 */
scope_t *semantic_scope(const semantic_t *s) {
    return s->scope ? (scope_t *)s->scope : &s->symbols->main;
}

/**
 * The namespace a name stands for where it is used: Outer.Inner's inside
 * its outer namespace, else one seen in the scope the analysis is in
 * (semantic_scope) or among the namespaces USING names there.
 *
 * @param s     the analysis
 * @param name  the NAME, with the NAME of the namespace it is inside in b
 * @return      the namespace, or NULL if the name is none
 */
symbol_t *semantic_namespace(semantic_t *s, const ast_node_t *name) {
    symbol_t *sym;
    if (name->kind != AST_NAME) {
        return NULL;
    }
    if (name->b) {
        const symbol_t *outer = semantic_namespace(s, name->b);
        sym = outer ? symbols_find_kind(outer->members->symbols, name->text, name->length, false)
                    : NULL;
    } else {
        sym = symbols_lookup(semantic_scope(s), name->text, name->length);
    }
    return sym && sym->kind == SYM_NAMESPACE ? sym : NULL;
}

/**
 * Finds the TYPE a name stands for (semantic_type).
 *
 * @param s     the analysis
 * @param name  the NAME
 * @return      the TYPE, or NULL if there is none of that name
 */
static symbol_t *find_type(semantic_t *s, const ast_node_t *name) {
    bool ambiguous;
    if (name->kind == AST_NAME && name->b) {
        const symbol_t *space = semantic_namespace(s, name->b);
        if (space) {
            return symbols_find_kind(space->members->symbols, name->text, name->length, true);
        }
        const symbol_t *outer = semantic_type(s, name->b);
        return outer ? semantic_inner_enum(outer, name) : NULL;
    }
    symbol_t *inner = s->within ? semantic_inner_enum(s->within, name) : NULL;
    if (inner) {
        return inner;
    }
    for (const scope_t *scope = semantic_scope(s); scope; scope = scope->outer) {
        symbol_t *sym = symbols_find_kind(scope->symbols, name->text, name->length, true);
        if (sym) {
            return sym;
        }
    }
    return symbols_imported(semantic_scope(s), name->text, name->length, true, &ambiguous);
}

/**
 * The TYPE a name stands for where it is used, past any variable, CONST
 * or procedure that shares its name (symbols_find_kind): Type.Enum's
 * ENUM inside its TYPE, Space.Type's in its namespace; inside a TYPE or
 * its member procedure (s->within), one of its ENUMs; else one of the
 * block, procedure or namespace being resolved or one around it
 * (semantic_scope), else one of a namespace USING names there. A NAME
 * keeps the TYPE it was found to stand for, where it is written: a later
 * pass, wherever it looks from (a call of a namespace's procedure), finds
 * the same.
 *
 * @param s     the analysis
 * @param name  the NAME
 * @return      the TYPE, or NULL if there is none of that name
 */
symbol_t *semantic_type(semantic_t *s, const ast_node_t *name) {
    if (name->kind == AST_NAME && name->symbol && name->symbol->kind == SYM_TYPE) {
        return name->symbol;
    }
    symbol_t *sym = find_type(s, name);
    if (sym && name->kind == AST_NAME) {
        ((ast_node_t *)name)->symbol = sym;
    }
    return sym;
}

/**
 * Raises INCOMPLETE TYPE for TYPE(...) written without its TYPE where
 * nothing gives it one (WITH, SWAP, a field after it), as fbc does.
 *
 * @param s     the analysis
 * @param node  the value
 */
void semantic_expect_typed(semantic_t *s, const ast_node_t *node) {
    if (node->kind == AST_RECORD && !node->symbol && node->op != TOK_IDENTIFIER
        && !(node->flags & AST_INITIALIZER)) {
        semantic_raise(s, BASIC_ERR_INCOMPLETE_TYPE, node->line);
    }
}

/**
 * Checks a name declared in a TYPE's member procedure, as fbc does: one
 * of the TYPE's own member procedures or CONSTs is DUPLICATED DEFINITION
 * (its fields and its base's members may be named so).
 *
 * @param s      the analysis
 * @param named  the node that declares the name
 */
static void expect_free_member_name(semantic_t *s, const ast_node_t *named) {
    const symbol_t *type   = s->within;
    const symbol_t *member = symbols_find((symbol_t *)type->statics, named->text, named->length);
    if (symbols_find((symbol_t *)type->methods, named->text, named->length)
        || (member && member->kind == SYM_CONST)) {
        semantic_raise(s, BASIC_ERR_DUPLICATED_DEFINITION, named->line);
    }
}

/**
 * Checks a name declared below a namespace of the same name seen where it
 * is declared, as fbc does: it takes the name for the namespace's, the
 * start of Space.name, so EXPECTED PERIOD ('.'); for a parameter,
 * DUPLICATED DEFINITION, but only for a namespace in the scope its
 * procedure is declared in (a namespace's SUB may have a parameter named
 * as the namespace). A label may have the name.
 *
 * @param s      the analysis
 * @param named  the node that declares the name
 * @param how    what declares it (semantic_name_t)
 */
void semantic_expect_no_namespace(semantic_t *s, const ast_node_t *named, semantic_name_t how) {
    scope_t *scope = semantic_scope(s);
    scope_t *home  = scope;
    while (home->outer && !home->space) {
        home = home->outer; /* the namespace, or the program, the procedure is declared in */
    }
    const symbol_t *sym = how == SEMANTIC_NAME_PARAMETER
                              ? symbols_find_kind(home->symbols, named->text, named->length, false)
                              : symbols_lookup(scope, named->text, named->length);
    if (!sym || sym->kind != SYM_NAMESPACE || sym->line > named->line
        || how == SEMANTIC_NAME_LABEL) {
        return;
    }
    semantic_raise(s,
                   how == SEMANTIC_NAME_PARAMETER ? BASIC_ERR_DUPLICATED_DEFINITION
                                                  : BASIC_ERR_EXPECTED_PERIOD,
                   named->line);
}

/**
 * Checks a name declared below a TYPE of the same name that keeps its
 * name to itself (symbols_unique), with fbc's error: DUPLICATED
 * DEFINITION, or EXPECTED PERIOD ('.') where fbc takes the name for the
 * TYPE's, as the start of Type.name (a SUB's or FUNCTION's name, or a
 * DIM's where the TYPE has STATIC fields; any name of an ENUM's, but for
 * a parameter's or a label's, which fbc lets have it). In a member procedure the
 * TYPEs do not count, its TYPE's members do (expect_free_member_name).
 *
 * @param s     the analysis
 * @param named  the node that declares the name
 * @param how   what declares it (semantic_name_t)
 */
void semantic_expect_free_name(semantic_t *s, const ast_node_t *named, semantic_name_t how) {
    semantic_expect_no_namespace(s, named, how);
    if (s->within) {
        expect_free_member_name(s, named);
        return;
    }
    const symbol_t *type        = semantic_type(s, named);
    bool            enumeration = type && (type->flags & SYM_ENUM);
    if (!type || !symbols_unique(type) || type->line > named->line
        || (enumeration && (how == SEMANTIC_NAME_PARAMETER || how == SEMANTIC_NAME_LABEL))) {
        return;
    }
    bool prefix = how == SEMANTIC_NAME_PROCEDURE || enumeration;
    for (const symbol_t *f = type->statics; f && how == SEMANTIC_NAME_DIM; f = f->next) {
        prefix = prefix || f->kind != SYM_CONST;
    }
    semantic_raise(s, prefix ? BASIC_ERR_EXPECTED_PERIOD : BASIC_ERR_DUPLICATED_DEFINITION,
                   named->line);
}

/**
 * Whether a parameter changes the caller's variable: when written BYREF,
 * and, as FreeBASIC passes them by default, a STRING or a record unless
 * written BYVAL. Arrays are always passed by reference.
 *
 * @param param  the parameter's DECL
 * @return       true if it is passed by reference
 */
bool semantic_byref(const ast_node_t *param) {
    if (param->flags & AST_BYREF) {
        return true;
    }
    return !(param->flags & AST_BYVAL) && (param->op == TOK_STRING || param->op == TOK_IDENTIFIER);
}

/**
 * Whether a type keyword is a whole-number type, whose values are rounded.
 *
 * @param type  the keyword, or TOK_NONE
 * @return      true for INTEGER and the others
 */
bool semantic_whole_number(token_type_t type) {
    return numeric_whole(type);
}

/**
 * Whether a parameter is passed BYREF and is no array (an array is passed
 * by its descriptor, as fbc calls it).
 *
 * @param param  the parameter's DECL
 * @return       true if it is
 */
static bool byref_scalar(const ast_node_t *param) {
    return semantic_byref(param) && !(param->flags & AST_ARRAY);
}

/**
 * Whether two lists of parameters leave a call nothing to choose between
 * them by, as fbc judges overloads (symb-proc.bas, hAddOvlProc): as many,
 * each of the same type, an array where the other is one. How they are
 * passed does not count, nor CONST, but between two BYREF ones (BYREF a
 * AS CONST INTEGER takes what BYREF a AS INTEGER does not). Two
 * procedures of one name must differ in this.
 *
 * @param s  the analysis
 * @param a  the one list (DECLs)
 * @param b  the other
 * @return   true if they are alike
 */
bool semantic_same_signature(semantic_t *s, const ast_node_t *a, const ast_node_t *b) {
    for (; a && b; a = a->next, b = b->next) {
        if (!pointer_same(s, a, b) || semantic_record(s, a) != semantic_record(s, b)
            || semantic_enum(a) != semantic_enum(b)
            || (a->flags & AST_ARRAY) != (b->flags & AST_ARRAY)) {
            return false;
        }
        if (byref_scalar(a) && byref_scalar(b)
            && (a->flags & AST_READONLY) != (b->flags & AST_READONLY)) {
            return false;
        }
    }
    return !a && !b;
}

/**
 * Whether two lists of parameters take the same arguments: as many, each
 * of the same type, CONST or not alike, passed the same way. A definition
 * must match its DECLARE in this.
 *
 * @param s  the analysis
 * @param a  the one list (DECLs)
 * @param b  the other
 * @return   true if they are alike
 */
bool semantic_same_parameters(semantic_t *s, const ast_node_t *a, const ast_node_t *b) {
    if (!semantic_same_signature(s, a, b)) {
        return false;
    }
    for (; a && b; a = a->next, b = b->next) {
        if (semantic_byref(a) != semantic_byref(b)
            || (a->flags & AST_READONLY) != (b->flags & AST_READONLY)) {
            return false;
        }
    }
    return true;
}

/**
 * Whether an expression's value is CONST, as fbc's type says (typeIsConst):
 * a variable, array, parameter or field declared AS CONST type, THIS in a
 * CONST member procedure, any field of a record that is CONST, a WITH
 * block's record if it is, the result of a FUNCTION declared AS CONST
 * type, and CAST(CONST type, x). Such a value may be read, never changed.
 * An operation's result is not, though fbc gives one the CONST of its
 * left operand (docs/basic.md).
 *
 * @param node  the expression, resolved
 * @return      true if it is
 */
bool semantic_readonly(const ast_node_t *node) {
    const symbol_t *sym = node->symbol;
    switch (node->kind) {
    case AST_NAME:
    case AST_BASE:
        return sym && (sym->flags & SYM_READONLY);
    case AST_MEMBER:
        if (!sym || (sym->flags & SYM_READONLY)) {
            return sym != NULL;
        }
        return !symbols_is_method(sym) && node->b && semantic_readonly(node->b);
    case AST_CONVERT:
        return node->flags & AST_READONLY;
    case AST_DEREF:
        return sym && (sym->flags & SYM_READONLY);
    default:
        return false;
    }
}

/**
 * Checks that a member procedure may be called for a record: one that is
 * CONST only a CONST member procedure may be called for (CONST UDT CANNOT
 * INVOKE NON-CONST METHOD, as fbc says), as any other may change it. A
 * STATIC one has no record.
 *
 * @param s       the analysis
 * @param method  the member procedure, chosen among its overloads
 * @param record  what it is called for: the record, or the TYPE's name
 * @param line    the call's line
 */
void semantic_expect_const_self(semantic_t *s, const symbol_t *method, const ast_node_t *record,
                                uint32_t line) {
    if (record && !(method->flags & (SYM_STATIC_MEMBER | SYM_CONST_SELF))
        && semantic_readonly(record)) {
        semantic_raise(s, BASIC_ERR_NON_CONST_METHOD, line);
    }
}

/**
 * Checks that a TYPE's member may be used where the analysis is: one
 * that is PRIVATE or PROTECTED only inside the TYPE's own member
 * procedures (or its body), one that is PROTECTED also inside those of a
 * TYPE that extends it, as in FreeBASIC (symb.bas, symbCheckAccess).
 *
 * @param s       the analysis
 * @param member  the field, member procedure, constructor or destructor;
 *                NULL for none
 * @param code    the error if it may not be used
 * @param line    the line it is used on
 */
void semantic_access(semantic_t *s, const symbol_t *member, basic_error_code_t code,
                     uint32_t line) {
    if (!member || !(member->flags & (SYM_PRIVATE | SYM_PROTECTED)) || member->owner == s->within) {
        return;
    }
    if (!(member->flags & SYM_PROTECTED) || !symbols_base_level(s->within, member->owner)) {
        semantic_raise(s, code, line);
    }
}

static bool constructs(const symbol_t *type, bool destructor);

/**
 * Whether a field must be made when its record is: a STRING (not a
 * STRING * n), an array sized later, or a record of a TYPE with a
 * constructor (constructs).
 *
 * @param f           the field
 * @param destructor  whether a destructor gives a TYPE a constructor
 * @return            true if it must
 */
static bool field_made(const symbol_t *f, bool destructor) {
    bool fixed = f->node->op == TOK_STRING && f->node->c; /* STRING * n: no STRING */
    return (f->type == TYPE_STRING && !fixed) || (f->flags & SYM_DYNAMIC)
           || (f->record && constructs(f->record, destructor));
}

/**
 * Whether a TYPE has a constructor, its own or of FreeBASIC's making
 * (semantic_constructed).
 *
 * @param type        the TYPE
 * @param destructor  whether a destructor gives it one
 * @return            true if it has
 */
static bool constructs(const symbol_t *type, bool destructor) {
    if (type->constructors || (destructor && type->destructor) || (type->flags & SYM_RTTI)
        || (type->base && constructs(type->base, destructor))) {
        return true;
    }
    for (const symbol_t *f = type->fields; f; f = f->next) {
        if (field_made(f, destructor) || f->node->b) {
            return true;
        }
    }
    return false;
}

/**
 * Whether a TYPE has a constructor, its own or of FreeBASIC's making, as
 * FreeBASIC gives one to a TYPE with a STRING field (not a STRING * n
 * or ZSTRING * n, which it holds as it is), a field with a
 * starting value, an array field sized later, or a field of such a TYPE
 * (and to one with a destructor), and to a TYPE that extends one with a
 * constructor or extends OBJECT (whose records know their TYPE). Its
 * records made on the spot can then only be empty or copies.
 *
 * @param type  the TYPE
 * @return      true if it has
 */
bool semantic_constructed(const symbol_t *type) {
    return constructs(type, true);
}

/**
 * Whether making a record of a TYPE runs anything: a constructor, its own
 * or of FreeBASIC's making, as semantic_constructed, but a destructor
 * alone makes none.
 *
 * @param type  the TYPE
 * @return      true if it does
 */
bool semantic_initialized(const symbol_t *type) {
    return constructs(type, false);
}

/**
 * Whether FreeBASIC gives a TYPE a copy constructor of its making (and a
 * default one, if it has no constructors of its own), as fbc does for a
 * TYPE with a part that must be made (symb-comp.bas, HasCtorField): a
 * STRING field (not a STRING * n), an array field sized later, a field of
 * a TYPE with a constructor, a base with one, or OBJECT as its base. A
 * field with a starting value alone gives a default constructor only, a
 * destructor none.
 *
 * @param type  the TYPE
 * @return      true if it does
 */
bool semantic_copy_made(const symbol_t *type) {
    if ((type->flags & SYM_RTTI) || (type->base && semantic_initialized(type->base))) {
        return true;
    }
    for (const symbol_t *f = type->fields; f; f = f->next) {
        if (field_made(f, false)) {
            return true;
        }
    }
    return false;
}

/**
 * Whether a TYPE has a destructor, its own or of FreeBASIC's making, as
 * FreeBASIC gives one to a TYPE with a STRING field (not a STRING * n),
 * an array field sized later, or a field of such a TYPE, and to one that
 * extends a TYPE with one: v.Destructor() calls it.
 *
 * @param type  the TYPE
 * @return      true if it has
 */
bool semantic_destructed(const symbol_t *type) {
    if (type->destructor || (type->base && semantic_destructed(type->base))) {
        return true;
    }
    for (const symbol_t *f = type->fields; f; f = f->next) {
        bool fixed = f->node->op == TOK_STRING && f->node->c; /* STRING * n: no STRING */
        bool own   = !(f->flags & SYM_STATIC_MEMBER) && f->kind != SYM_CONST;
        if (own
            && ((f->type == TYPE_STRING && !fixed) || (f->flags & SYM_DYNAMIC)
                || (f->record && semantic_destructed(f->record)))) {
            return true;
        }
    }
    return false;
}

/**
 * How many ABSTRACT member procedures of a TYPE and its bases nothing
 * overrides, as fbc counts them (abstractcount): each ABSTRACT one adds
 * one, each that overrides an ABSTRACT one takes one away.
 *
 * @param type  the TYPE
 * @return      the count
 */
static uint32_t abstract_count(const symbol_t *type) {
    uint32_t count = type->base ? abstract_count(type->base) : 0;
    for (const symbol_t *m = type->methods; m; m = m->next) {
        count += (m->flags & SYM_ABSTRACT) ? 1 : 0;
        count -= (m->overrides && (m->overrides->flags & SYM_ABSTRACT)) ? 1 : 0;
    }
    return count;
}

/**
 * Checks that records of a TYPE may be made: not if it has ABSTRACT
 * member procedures that nothing overrides (UDT HAS UNIMPLEMENTED
 * ABSTRACT METHODS).
 *
 * @param s     the analysis
 * @param type  the TYPE, or NULL for no record
 * @param line  the line the record is made for
 */
void semantic_expect_concrete(semantic_t *s, const symbol_t *type, uint32_t line) {
    if (type && abstract_count(type) > 0) {
        semantic_raise(s, BASIC_ERR_ABSTRACT_UNIMPLEMENTED, line);
    }
}

/**
 * Works out a comparison of two numbers before the program runs.
 *
 * @param op     the comparison's token
 * @param a      the left number
 * @param b      the right one
 * @param value  gets -1 if it holds, else 0
 * @return       false for an operator that is no comparison
 */
static bool fold_comparison(token_type_t op, double a, double b, double *value) {
    bool holds;
    switch (op) {
    case TOK_EQUAL:
        holds = a == b;
        break;
    case TOK_UNEQUAL:
        holds = a != b;
        break;
    case TOK_LESS:
        holds = a < b;
        break;
    case TOK_GREATER:
        holds = a > b;
        break;
    case TOK_LESS_EQUAL:
        holds = a <= b;
        break;
    case TOK_GREATER_EQUAL:
        holds = a >= b;
        break;
    default:
        return false;
    }
    *value = holds ? -1 : 0;
    return true;
}

/**
 * Works out an operator on two numbers known before running, as the
 * interpreter would (expression.c, arithmetic).
 *
 * @param op     the operator's token
 * @param a      the left operand
 * @param b      the right operand
 * @param value  gets the result
 * @return       false for an operator not worked out here, or an error
 */
static bool fold_operator(token_type_t op, double a, double b, double *value) {
    double ia = number_round(a), ib = number_round(b);
    switch (op) {
    case TOK_PLUS:
        *value = a + b;
        return true;
    case TOK_MINUS:
        *value = a - b;
        return true;
    case TOK_STAR:
        *value = a * b;
        return true;
    case TOK_CARET:
        *value = number_power(a, b);
        return true;
    case TOK_SLASH:
        *value = a / b;
        return b != 0;
    case TOK_BACKSLASH:
    case TOK_MOD:
        if (ib == 0 || ia < -9e15 || ia > 9e15 || ib < -9e15 || ib > 9e15) {
            return false;
        }
        *value = (double)(op == TOK_MOD ? (int64_t)ia % (int64_t)ib : (int64_t)ia / (int64_t)ib);
        return true;
    default:
        return fold_comparison(op, a, b, value);
    }
}

/**
 * Works out a conversion of a number before the program runs: to a whole
 * number rounded, halves to even, and kept to the bits its type holds; to
 * a SINGLE with 24 bits of precision; to a BOOLEAN -1 for any number but
 * 0.
 *
 * @param type   the type's keyword
 * @param x      the number
 * @param value  gets the converted number
 * @return       false for a number no 64-bit whole number holds
 */
static bool fold_conversion(token_type_t type, double x, double *value) {
    if (type == TOK_BOOLEAN) {
        *value = x != 0 ? -1 : 0;
        return true;
    }
    if (!numeric_whole(type)) {
        *value = type == TOK_SINGLE ? numeric_single(x) : x;
        return true;
    }
    double r = number_round(x);
    if (!(r >= -9223372036854775808.0 && r < 9223372036854775808.0)) {
        return false;
    }
    *value = numeric_whole_double(numeric_wrap((int64_t)r, type), type);
    return true;
}

/**
 * Whether an array's bounds are known before the program runs: else it is
 * sized as it runs, and its bounds are not fixed (SYM_VAR_LENGTH).
 *
 * @param range  its first dimension's bounds, resolved
 * @return       true if they are
 */
bool semantic_known_bounds(const ast_node_t *range) {
    double value;
    for (; range; range = range->next) {
        if ((range->a && !semantic_fold(range->a, &value)) || !range->b
            || !semantic_fold(range->b, &value)) {
            return false;
        }
    }
    return true;
}

/**
 * Works out a number before the program runs, where it can be: numbers,
 * CONSTs known so, and the arithmetic of them. An array with starting
 * values needs its bounds known so, as in FreeBASIC.
 *
 * @param node   the expression, resolved
 * @param value  gets the number
 * @return       true if it could be worked out
 */
bool semantic_fold(const ast_node_t *node, double *value) {
    double a, b;
    switch (node->kind) {
    case AST_NUMBER:
        *value = node->number;
        return true;
    case AST_NAME:
        *value = node->symbol ? node->symbol->value : 0;
        return node->symbol && (node->symbol->flags & SYM_FOLDED);
    case AST_UNARY:
        if (node->op == TOK_NOT || !semantic_fold(node->a, &a)) {
            return false;
        }
        *value = node->op == TOK_MINUS ? -a : a;
        return true;
    case AST_BINARY:
        return semantic_fold(node->a, &a) && semantic_fold(node->b, &b)
               && fold_operator(node->op, a, b, value);
    case AST_CONVERT:
        return node->a->type == TYPE_DOUBLE && semantic_fold(node->a, &a)
               && fold_conversion(node->op, a, value);
    default:
        return false;
    }
}

/**
 * Notes a CONST's number if it is known now: it can then size an array
 * with starting values, or a TYPE's array field. check_types tries again
 * once a SIZEOF in it is a number.
 *
 * @param sym   the CONST
 * @param decl  its DECL
 */
void semantic_fold_constant(symbol_t *sym, const ast_node_t *decl) {
    double value;
    if (sym->type == TYPE_DOUBLE && semantic_fold(decl->b, &value)
        && (semantic_whole_number(decl->op) ? value == number_round(value) : true)) {
        sym->flags |= SYM_FOLDED;
        sym->value = decl->op == TOK_BOOLEAN && value != 0 ? -1 : value;
    }
}

/**
 * Whether a built-in function of constants is a constant, as fbc works it
 * out before the program runs: the functions on numbers, ASC, CHR, LEN
 * and STR; not the other string functions, nor VAL. RGB and RGBA are
 * operators on their parts (rule_colour_macro), constant as those are.
 *
 * @param op  the function's keyword
 * @return    true for those
 */
static bool constant_function(token_type_t op) {
    switch (op) {
    case TOK_ABS:
    case TOK_ACOS:
    case TOK_ASIN:
    case TOK_ATN:
    case TOK_COS:
    case TOK_EXP:
    case TOK_FIX:
    case TOK_FRAC:
    case TOK_INT:
    case TOK_LOG:
    case TOK_SGN:
    case TOK_SIN:
    case TOK_SQR:
    case TOK_TAN:
    case TOK_ASC:
    case TOK_CHR:
    case TOK_LEN:
    case TOK_STR:
        return true;
    default:
        return false;
    }
}

/**
 * Whether a built-in's arguments are all constants. A code of CHR that is
 * 0 is none, as fbc calls the run-time library for it (cStrCHR).
 *
 * @param node  the BUILTIN, resolved
 * @return      true if they are
 */
static bool constant_arguments(const ast_node_t *node) {
    for (const ast_node_t *arg = node->a; arg; arg = arg->next) {
        double value;
        if (!semantic_constant(arg)) {
            return false;
        }
        if (node->op == TOK_CHR && semantic_fold(arg, &value) && value == 0) {
            return false;
        }
    }
    return true;
}

/**
 * Whether an expression is a constant, as a CONST's value and DATA's
 * values must be (else EXPECTED CONSTANT): numbers, strings, CONSTs, and
 * operators and the functions fbc works out (constant_function) of them.
 *
 * @param node  the expression, resolved
 * @return      true if it is one
 */
bool semantic_constant(const ast_node_t *node) {
    switch (node->kind) {
    case AST_NUMBER:
    case AST_STRING:
    case AST_SIZEOF:
        return true;
    case AST_NAME:
        return node->symbol && node->symbol->kind == SYM_CONST && !node->a;
    case AST_BINARY:
        return semantic_constant(node->a) && semantic_constant(node->b);
    case AST_UNARY:
        return semantic_constant(node->a);
    case AST_CONVERT:
        return node->op != TOK_IDENTIFIER && !(node->flags & AST_INITIALIZER)
               && semantic_constant(node->a); /* TYPE<INTEGER>(3) is none, as in fbc */
    case AST_BUILTIN:
        if (!constant_function(node->op)) {
            return false;
        }
        return constant_arguments(node);
    default:
        return false;
    }
}

/**
 * Checks a program, or a line, and notes symbols and types on its tree.
 *
 * @param s        the analysis
 * @param program  the parser's statements
 */
void semantic_analyze(semantic_t *s, ast_node_t *program) {
    validate_placement(s, program);
    collect_types(s, program);
    collect_procedures(s, program);
    collect_labels(s, program);
    resolve_labels(s, program);
    resolve_symbols(s, program);
    validate_jumps(s, program);
    check_types(s, program);

    /* On a source stopped at a parse error, that error is fbc's unless
     * one it reports before is waiting. */
    const basic_error_t *e = s->errors;
    if (e->halt && !(s->deferred && e->halt_line >= s->deferred_at)) {
        basic_raise(s->errors, e->halt_code, e->halt_line);
    }
    if (s->deferred) {
        basic_raise(s->errors, s->deferred, s->deferred_line);
    }
    layout(s, program);
}
