/*
 * BASIC's symbol table: what every name in a program stands for, and where
 * it is seen (objectquel's EntityStore, for BASIC's names).
 *
 * Names live in scopes. The main program has one, kept in symbols_t; at
 * READY. it holds the prompt's variables and lives from line to line. A
 * SUB or FUNCTION has its own scope, and so does every block (a FOR loop,
 * an IF's THEN part), as in FreeBASIC: a name declared in a block is seen
 * only in it, and may hide one outside.
 *
 * Inside a SUB or FUNCTION, the main program's names are seen only if
 * they are SUBs, FUNCTIONs, CONSTs or declared DIM SHARED.
 *
 * Every variable gets a slot for its value: a global one, numbered across
 * the whole program, or, for a SUB's or FUNCTION's own variables, one in
 * its frame, new on every call. STATIC variables keep a global slot. Once
 * the program is checked, the layout pass (visitors/layout.c) gives every
 * value its size in bytes, as fbc lays it out, every field its offset in
 * its record and every local variable its offset in its frame: what a
 * slot holds in memory (symbols_storage) is the value itself, or the
 * address of what a BYREF parameter or reference stands for, or an
 * array's descriptor.
 *
 * A TYPE ... END TYPE is a symbol of the main program too, seen
 * everywhere. Its fields are symbols of their own, in a list of the
 * TYPE's; a field's slot is its place in a record. Its STATIC fields,
 * variables of the TYPE rather than of its records, have global slots,
 * and are in another list with its CONSTs (SYM_STATIC_MEMBER). Every symbol whose
 * value is a record (TYPE_RECORD) points to its TYPE. Its member
 * procedures are in another list, several of one name if overloaded;
 * each has its TYPE as owner, and its first parameter, THIS, refers to
 * the record it was called for. Its constructors are in a list of their
 * own (SUBs with SYM_CONSTRUCTOR, whose record is the TYPE), its
 * destructor apart. A PROPERTY is a member procedure with SYM_PROPERTY: a
 * FUNCTION for a getter, a SUB for a setter.
 *
 * An OPERATOR has SYM_OPERATOR and is named after its operator ("+",
 * "+=", "CAST"): a member one among its TYPE's member procedures, any
 * other a FUNCTION of the main program's scope, where several of one
 * name may stand if each takes other parameters.
 *
 * A TYPE that extends another (TYPE Dog EXTENDS Animal) points to that
 * base, whose fields come first in its records: the base's fields keep
 * their places, the TYPE's own follow. Its lists hold only its own
 * members; a name not among them is looked for in the base, and so on.
 * OBJECT is a TYPE of the main program from the start, without fields:
 * the records of a TYPE that extends it, directly or not, know their TYPE
 * when the program runs (SYM_RTTI), which VIRTUAL member procedures and
 * IS need. A member procedure with the name and parameters of a VIRTUAL
 * one of a base overrides it (overrides).
 *
 * TRUE and FALSE are CONSTs of the main program from the start too, the
 * BOOLEANs -1 and 0, as in FreeBASIC (symb-keyword.bas,
 * symbKeywordConstsInit): a CONST may take either name over, as old
 * programs do (CONST TRUE = -1), but no other name may be declared so,
 * but for a TYPE's.
 *
 * An ENUM is a TYPE too, a name for INTEGER that overloads tell apart
 * from it (semantic_enum): its elements are CONSTs, in its list of
 * STATIC members, and seen as ENUM.name. As in FreeBASIC, an ENUM not
 * written EXPLICIT also lets its elements be named alone, where no symbol
 * of the name is seen (resolve_symbols, imported). An ENUM inside a TYPE
 * is the TYPE's (Type.Enum, or Enum in the TYPE and its member
 * procedures), and so are its elements, if not EXPLICIT: Type.name,
 * record.name, or name in the TYPE and its member procedures, after the
 * TYPE's own members.
 *
 * TYPEs have names of their own, as in FreeBASIC: a variable, CONST,
 * procedure or label may share a TYPE's name (DIM r AS R), and a TYPE
 * may be named as one (TYPE true). A TYPE with member procedures, STATIC
 * members or a base keeps its name to itself from where it is written on
 * (symbols_unique). A lookup for a TYPE passes over the other symbols of
 * its name, and one for anything else over the TYPEs (symbols_find_kind).
 */
#ifndef SIXTYFOUR_BASIC_SYMBOLS_H
#define SIXTYFOUR_BASIC_SYMBOLS_H

#include <stdbool.h>
#include <stdint.h>
#include "basic/ast/ast.h"
#include "basic/lexer.h"

typedef enum {
    SYM_VARIABLE,
    SYM_ARRAY,
    SYM_CONST,
    SYM_SUB,
    SYM_FUNCTION,
    SYM_LABEL,
    SYM_TYPE,
    SYM_NAMESPACE,
} symbol_kind_t;

/* Symbol flags. */
enum {
    SYM_SHARED        = 1 << 0, /* DIM SHARED: seen inside SUBs and FUNCTIONs */
    SYM_STATIC        = 1 << 1, /* STATIC: a procedure's, in a global slot */
    SYM_LOCAL         = 1 << 2, /* its slot is in the procedure's frame */
    SYM_PARAMETER     = 1 << 3,
    SYM_BYREF         = 1 << 4,   /* a parameter that changes the caller's variable; a reference
                                    (DIM BYREF): a variable that stands for another */
    SYM_DYNAMIC       = 1 << 5,   /* an array sized by REDIM: names() */
    SYM_FOLDED        = 1 << 6,   /* a CONST whose number is known before running: value */
    SYM_CONSTRUCTOR   = 1 << 7,   /* a TYPE's constructor */
    SYM_DESTRUCTS     = 1 << 8,   /* a TYPE whose records have a destructor to run: its own,
                                 or a field's */
    SYM_RESULT_SET    = 1 << 9,   /* a FUNCTION whose result is set by FUNCTION = value */
    SYM_PROPERTY      = 1 << 10,  /* a member procedure that is a PROPERTY's getter or setter */
    SYM_OPERATOR      = 1 << 11,  /* an OPERATOR */
    SYM_PRIVATE       = 1 << 12,  /* a TYPE's member after PRIVATE: */
    SYM_PROTECTED     = 1 << 13,  /* a TYPE's member after PROTECTED: */
    SYM_STATIC_MEMBER = 1 << 14,  /* a TYPE's STATIC field or member procedure, or its CONST */
    SYM_DEFINED       = 1 << 15,  /* a STATIC field that DIM Type.name defines; an ENUM whose
                                    elements resolve_symbols has reached, a NAMESPACE whose
                                    statement it has */
    SYM_VIRTUAL       = 1 << 16,  /* a member procedure declared VIRTUAL or ABSTRACT */
    SYM_ABSTRACT      = 1 << 17,  /* a member procedure declared ABSTRACT: no body */
    SYM_RTTI          = 1 << 18,  /* a TYPE whose records know their TYPE: OBJECT, or one
                                    extending it */
    SYM_LITERAL       = 1 << 19,  /* TRUE or FALSE, FreeBASIC's own CONSTs: only a CONST may
                                    take the name; or the place of a string literal whose
                                    address is taken, its text in node */
    SYM_OVERLOADED    = 1 << 20,  /* a SUB or FUNCTION of the program that others of its name
                                    may overload: the first written OVERLOAD, and those */
    SYM_VAR_LENGTH    = 1 << 21,  /* an array DIM sizes with bounds known only as it runs: as
                                    FreeBASIC's, its bounds are not fixed */
    SYM_ZSTRING       = 1 << 22,  /* a ZSTRING * n: its width counts the NUL that ends it */
    SYM_READONLY      = 1 << 23,  /* a variable, array, parameter or field declared AS CONST
                                    type, which nothing may change; a FUNCTION whose result is */
    SYM_CONST_SELF    = 1 << 24,  /* a member procedure declared CONST: its THIS is CONST, and a
                                    CONST record may call it */
    SYM_MAIN_STATIC   = 1 << 25,  /* a STATIC variable of the main program: kept as a SHARED one
                                    is, but the main program's own */
    SYM_ENUM          = 1 << 26,  /* an ENUM: a TYPE whose CONSTs are its elements */
    SYM_EXTERN        = 1 << 27,  /* a variable EXTERN declares that nothing has defined yet */
    SYM_LATE          = 1 << 28,  /* a SUB or FUNCTION whose parameters' types wait for
                                    resolve_symbols, which compares them then (TYPEOF(n + 1)) */
    SYM_SLOTTED       = 1u << 29, /* on the list of its frame's or the globals' slots */
    SYM_HEAPED        = 1u << 30, /* a TYPE whose records hold something in the heap: a
                                     STRING or an array sized as the program runs, at any
                                     depth (layout) */
    SYM_INCOMPLETE    = 1u << 31, /* a TYPE an alias names that nothing defines (TYPE FILE AS
                                     _iobuf), as fbc's forward reference: a pointer to it may
                                     be had, nothing of it (INCOMPLETE TYPE) */
};

struct symbol {
    symbol_kind_t     kind;
    basic_type_t      type;       /* a variable's, an array's elements', a FUNCTION's result */
    token_type_t      declared;   /* the type as written (TOK_INTEGER); TOK_NONE: from the value */
    uint32_t          flags;      /* SYM_SHARED and the others */
    uint32_t          dimensions; /* an array's; 0 while a dynamic array has none yet */
    uint32_t          slot;       /* a variable's or array's value: global, or in the frame;
                                     a field's place in its record */
    uint32_t          line;       /* where it is declared */
    const ast_node_t *node;       /* a SUB's or FUNCTION's node, a LABEL, a field's DECL,
                                     the DECL that declared a variable */
    const ast_node_t *prototype;  /* a SUB's or FUNCTION's DECLARE, once it is defined */
    symbol_t         *labels;     /* a SUB's or FUNCTION's labels */
    symbol_t         *fields;     /* a TYPE's fields */
    symbol_t         *statics;    /* a TYPE's STATIC fields and CONSTs */
    symbol_t         *methods;    /* a TYPE's member procedures */
    symbol_t         *constructors; /* a TYPE's constructors */
    symbol_t         *destructor;   /* a TYPE's destructor, or NULL */
    symbol_t         *enums;        /* a TYPE's ENUMs, in order */
    const symbol_t   *owner;        /* a member procedure's or a field's TYPE */
    const symbol_t   *base;         /* the TYPE a TYPE extends, or NULL */
    const symbol_t   *overrides;    /* the VIRTUAL member procedure of a base one overrides */
    const symbol_t   *record;       /* the TYPE of a record value (TYPE_RECORD) */
    const symbol_t   *target;       /* the type a pointer points to (visitors/pointer.c): a
                                     symbol of its own; NULL for a value that is no pointer */
    uint32_t          parameters;   /* a SUB's or FUNCTION's parameter count */
    uint32_t          frame;        /* a SUB's or FUNCTION's local slots; a TYPE's fields */
    uint64_t          offset;       /* bytes from the start: a field's in its record, a local
                                     variable's in its frame (layout) */
    uint64_t          size;         /* bytes of one value: a variable's, an array's element's,
                                     a field's; a TYPE's records'; a procedure's frame's */
    uint32_t          align;        /* the natural alignment of such a value */
    uint8_t           bits;         /* a bit field's size in bits; 0 for any other field */
    uint8_t           bitpos;       /* a bit field's first bit in the bytes at its offset,
                                       size of them (layout) */
    const int64_t    *bounds;       /* a fixed array field's bounds, lower and upper for each
                                     dimension; NULL for any other */
    symbol_t         *slotted;      /* the next variable with a slot in the same frame, or among
                                     the globals */
    symbol_t         *locals;       /* a SUB's or FUNCTION's variables with slots in its frame */
    double            value;        /* a CONST's number, with SYM_FOLDED */
    uint32_t          width;        /* the n of a STRING * n or ZSTRING * n (check_types);
                                       0 for any other */
    uint32_t          length;
    symbol_t         *addressed; /* the next procedure whose address the program takes, in
                                    symbols_t's list (procedure pointers) */
    symbol_t         *paired;    /* a member procedure that is not STATIC: its type as a
                                    pointer to it has it, THIS its first parameter; and that
                                    type: the member procedure (visitors/pointer.c) */
    uint32_t          vslot;     /* a member procedure's slot in its TYPE's table of virtual
                                    procedures, from 1 (0: none); a TYPE's count of slots
                                    (visitors/vtable.c) */
    symbol_t         *table;     /* a TYPE with RTTI: the variable that holds its table of
                                    virtual procedures, of which the TYPE is the owner */
    uint8_t          *vtable;    /* that variable: where the table's procedures start as the
                                    program runs, what its TYPE's records point to (memory.c) */
    char              name[BASIC_NAME_MAX + 1];
    struct scope     *members; /* a NAMESPACE's: what is declared in it */
    struct scope     *home;    /* the NAMESPACE's scope a SUB, FUNCTION or TYPE is declared
                                  in; NULL for the main program's */
    symbol_t         *next;    /* the next symbol of its scope */
};

typedef struct scope  scope_t;
typedef struct import import_t;

/* A namespace USING lets a scope name the members of. */
struct import {
    const symbol_t *space;
    import_t       *next;
};

struct scope {
    scope_t        *outer;
    symbol_t       *symbols;
    bool            procedure; /* a SUB's or FUNCTION's own scope */
    import_t       *imports;   /* the namespaces USING names here */
    const symbol_t *space;     /* the NAMESPACE whose members these are, or NULL */
};

/* The main program's symbols. */
typedef struct {
    ast_arena_t *arena;     /* where they live; at READY., kept between lines */
    scope_t      main;      /* the main program's scope */
    uint32_t     globals;   /* global slots handed out */
    symbol_t    *slotted;   /* the variables with global slots, the last given first */
    symbol_t    *addressed; /* the procedures whose address the program takes: what a
                               procedure pointer may hold */
} symbols_t;

/* Where the main program's symbols stood, to go back to after a line at
 * READY. that has an error. */
typedef struct {
    size_t    used;
    symbol_t *first;
    import_t *imports;
    uint32_t  globals;
    symbol_t *slotted;
    symbol_t *addressed;
} symbols_mark_t;

void           symbols_init(symbols_t *table, ast_arena_t *arena);
symbols_mark_t symbols_mark(const symbols_t *table);
void           symbols_rollback(symbols_t *table, symbols_mark_t mark);
symbol_t      *symbols_find(symbol_t *list, const char *name, uint32_t length);
symbol_t      *symbols_find_kind(symbol_t *list, const char *name, uint32_t length, bool type);
bool           symbols_unique(const symbol_t *type);
symbol_t      *symbols_add(ast_arena_t *arena, symbol_t **list, const ast_node_t *named,
                           symbol_kind_t kind);
symbol_t      *symbols_lookup(const scope_t *scope, const char *name, uint32_t length);
symbol_t      *symbols_lookup_here(const scope_t *scope, const char *name, uint32_t length);
symbol_t      *symbols_imported(const scope_t *scope, const char *name, uint32_t length, bool type,
                                bool *ambiguous);
symbol_t      *symbols_member(const scope_t *scope, const char *name, uint32_t length);
bool           symbols_is_place(const ast_node_t *node);
bool           symbols_named(const symbol_t *sym, const char *name, uint32_t length);
bool symbols_same_name(const char *a, uint32_t a_length, const char *b, uint32_t b_length);
bool symbols_is_method(const symbol_t *sym);
const ast_node_t *symbols_parameter_default(const symbol_t *proc, uint32_t index);
bool              symbols_arguments_fit(const symbol_t *proc, const ast_node_t *args);
bool              symbols_same_type(const symbol_t *a, const symbol_t *b);
bool              symbols_same_procedure(const symbol_t *a, const symbol_t *b);
bool              symbols_same_but_this(const symbol_t *pair, const symbol_t *type);
void              symbols_address(symbols_t *table, symbol_t *procedure);
const symbol_t   *symbols_default_constructor(const symbol_t *type);
uint32_t          symbols_base_level(const symbol_t *type, const symbol_t *base);
void              symbols_give_slot(symbols_t *table, symbol_t *procedure, symbol_t *sym);
void              symbols_give_table(symbols_t *table, symbol_t *type);
bool              symbols_holds_address(const symbol_t *sym);
uint64_t          symbols_storage(const symbol_t *sym);
uint32_t          symbols_storage_align(const symbol_t *sym);
token_type_t      symbols_bits_type(const symbol_t *field);
bool              symbols_is_bits(const ast_node_t *node);

#endif
