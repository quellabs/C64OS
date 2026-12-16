/*
 * BASIC's syntax tree: what the parser makes of a program (objectquel's Ast
 * classes), and the arena its nodes live in.
 *
 * Every node has the same shape: a kind, the line it starts on, a few
 * values, and up to four operands (a, b, c, d) and a body. An operand may
 * be a list: its nodes are chained through next. What each slot holds
 * depends on the kind, as listed below; a slot a kind does not use is NULL.
 * One shape for all keeps the passes over the tree (visitors/) short: they
 * can walk any node the same way.
 *
 * The semantic analysis adds three things to the nodes: the symbol a name
 * stands for (symbol), the type of every expression's value (type), and
 * the type a pointer value points to (target).
 *
 *   Expressions
 *   NUMBER    number
 *   STRING    text (its characters: a doubled quote made one, escapes read;
 *             escape_string)
 *   NAME      text; a: the arguments or indexes, flags PARENS if written
 *             with parentheses (a variable, an array element or a call:
 *             which one is for the semantic analysis to tell); as a
 *             type's name, b: the NAME of the TYPE or namespace it is
 *             inside, for Type.Enum, Space.Type; length 0 for the record
 *             of the innermost WITH (".field"), or, outside one or with
 *             op TOK_DOT (written ".."), the program itself: "..name"
 *   BUILTIN   op: the function's keyword (TOK_LEFT); a: the arguments
 *   UNARY     op: TOK_MINUS, TOK_PLUS or TOK_NOT; a: the operand
 *   BINARY    op: the operator's token; a, b: the operands
 *   MEMBER    text: a record's field; a: its indexes, flags PARENS if
 *             written with parentheses (an array field); b: the record (a
 *             NAME, MEMBER or RECORD, or a FUNCTION's NAME):
 *             room.exits(2), rooms(i).spot.x, origin().x
 *   RECORD    a record made on the spot: a: its values, flags PARENS;
 *             op: TOK_IDENTIFIER and c: the TYPE's name (a NAME) when
 *             written, TYPE<Vec>(1, 2); without, TYPE(1, 2), the TYPE
 *             comes from where the record goes. Flags INITIALIZER for
 *             (1, 2) as a starting value (rule_initializer). symbol: the
 *             TYPE, flags COPY for TYPE<Vec>(v)
 *   LIST      an array's starting values, {1, 2}: a: the values, LISTs
 *             again for the inner dimensions
 *   CONSTRUCT a record made by a constructor (check_types makes it of a
 *             RECORD, T(5), or wraps a value that is converted or
 *             copied): symbol: the constructor; a: its arguments
 *   CONVERT   a conversion, CINT(x) or CAST(type, x): op: the type's
 *             keyword (TOK_INTEGER), TOK_IDENTIFIER and c: the TYPE's
 *             name (a NAME), TOK_STRING with flags ZSTRING and c the
 *             length for CAST(ZSTRING * n, x), or TOK_CSIGN or TOK_CUNSG until check_types
 *             gives the type; a: the value; b: for CINT<n> and CUINT<n>,
 *             n, until check_types gives the type
 *   IIF       a: the condition; b: the value if it holds; c: if not
 *   INDEX     s[i], a character of a string as a UBYTE: a: the string (a
 *             NAME, MEMBER, IIF or INDEX); b: the index, from 0
 *   OMITTED   an argument left out, as in COLOR , 2 or p(, 2)
 *   BITS      the size of INTEGER<n> or UINTEGER<n> where the parser
 *             cannot work it out (a CONST's), in a type's c until
 *             resolve_symbols makes the type BYTE ... LONGINT: a: the size
 *   SIZEOF    SIZEOF(...), or LEN of a type, until check_types makes it
 *             its NUMBER: a: the expression; or, for a type, its type as
 *             a DECL has it (op TOK_ANY for ANY); or symbol: the field of
 *             Type.field
 *   IS        a: the record; c: the TYPE's name (a NAME), as written,
 *             or op its type's keyword (r IS Derived); symbol: the TYPE
 *   ADDRESS   the address of a place, a pointer: op: TOK_AT for @x,
 *             TOK_VARPTR for VARPTR(x), TOK_STRPTR for STRPTR(s) and
 *             SADD(s) (the address of a string's text); a: the place
 *   DEREF     what a pointer points to, *p (op TOK_STAR), p->field (the
 *             MEMBER's b) or p[i] (check_types makes one of an INDEX):
 *             a: the pointer; symbol: the type pointed to (check_types)
 *   POINTEE   the type a pointer type points to, in the c of a type
 *             written with PTR (op TOK_PTR): op, c and flags as a DECL
 *             has them, TOK_ANY for ANY PTR
 *   BASE      the record a member procedure was called for, seen as of
 *             its TYPE's base: number: how many BASEs were written
 *             (BASE.BASE.x is 2), the record's MEMBER above it
 *
 *   Statements (a list of them is a block, chained through next)
 *   LABEL     text
 *   PRINT     a: the items: expressions and SEPARATORs, in order; c: the
 *             file number, for PRINT #
 *   SEPARATOR op: TOK_SEMICOLON or TOK_COMMA, between PRINT's items;
 *             TOK_SPC or TOK_TAB for SPC(n) and TAB(n), a: n; TOK_USING
 *             for USING format; (its ";" is part of it), a: the format
 *   WIDTH     (a statement, or a function) op: TOK_HASH for WIDTH #n
 *             (a: the file number), TOK_LPRINT for WIDTH LPRINT, else
 *             TOK_NONE: the screen, or a device if a is a string; a: the
 *             width, file number or device, NULL for none (WIDTH on its
 *             own, or WIDTH , rows); b: the width or rows, NULL if none
 *   ASSIGN    op: TOK_EQUAL, or a compound one's operator (TOK_PLUS for
 *             +=, TOK_MOD for MOD=); a: the
 *             target (a NAME; or a conversion, an IIF, or one in
 *             parentheses, flags GROUPED: rule_converted_assignment); b:
 *             the value (NULL for the target alone); flags HALTED if
 *             something it does not read follows
 *   RESULT    a: the value (FUNCTION = value); op: TOK_FUNCTION or
 *             TOK_PROPERTY as written, TOK_NONE for "name = value"
 *   CALL      text: the SUB; a: the arguments; flags PARENS if they
 *             were in parentheses; b: for a member procedure, the MEMBER
 *             that names it (r.show), without the arguments
 *   BASE_INIT a constructor's BASE(arguments), which makes the base part
 *             of its record: a: the arguments; flags PARENS if they were
 *             in parentheses; symbol: the base's constructor, if any
 *   REMAKE    a record's constructor or destructor called by name, made
 *             of a CALL by resolve_symbols: v.Constructor(arguments),
 *             p->Destructor(), or a constructor's CONSTRUCTOR(arguments),
 *             which makes its record by another of its constructors; op:
 *             TOK_CONSTRUCTOR or TOK_DESTRUCTOR; a: the arguments; b: the
 *             record (NULL for CONSTRUCTOR(arguments)); target: its TYPE;
 *             symbol: the constructor that runs (check_types; NULL for
 *             FreeBASIC's own); flags COPY if it copies its one argument
 *   INPUT     a: the prompt, if any (a STRING; LINE INPUT's any string);
 *             op: the separator after it (LINE INPUT may have one without
 *             a prompt); b: what is filled (rule_target), a list; c: the
 *             file number, if from a file; flags LINE_INPUT for LINE
 *             INPUT, STAY for INPUT; (the cursor stays on the line)
 *   COMMAND   op: the statement's keyword (TOK_CLS); a: the arguments
 *   DIM       a: the DECLs; flags SHARED, or STATIC for STATIC; EXTERN
 *             (with SHARED) for EXTERN name AS type, which only declares
 *   REDIM     a: the DECLs; flags PRESERVE, SHARED
 *   ERASE     a: the arrays (NAMEs or MEMBERs, without indexes)
 *   LSET      LSET or RSET (op TOK_LSET or TOK_RSET): a: what is set (as
 *             rule_target reads it); b: the value
 *   MID       the MID statement, MID(a, b[, c]) = d: a: the string
 *             changed; b: where from; c: how many characters, if given;
 *             d: the characters put in
 *   VAR       a: the DECLs, each with a value and no type
 *   CONST     a: the DECLs, each with a value
 *   DECL      text: the name; op: the type's keyword (TOK_DOUBLE),
 *             TOK_IDENTIFIER for a TYPE's name, TOK_PTR for a pointer
 *             (c: the POINTEE), or TOK_NONE if it comes
 *             from the value; a: the array's dimensions (RANGEs); b: the
 *             starting value; c: the TYPE's name (a NAME), for
 *             TOK_IDENTIFIER, or for TOK_STRING the length of STRING * n
 *             (flags ZSTRING for ZSTRING * n, which also has op
 *             TOK_STRING) (for a parameter, b: the value a call that
 *             leaves it out passes); d: in a DIM, the TYPE's NAME of
 *             Type.name or Space.Type.name, which defines its STATIC
 *             field; flags ARRAY (the
 *             dimensions may be empty: names()), BYREF, BYVAL (in a
 *             DIM or VAR, BYREF for a reference: b is what it refers to;
 *             a ZSTRING one may have no length); whole: a TYPE's bit
 *             field's size in bits ("name : bits"), else 0
 *   RANGE     a: the lower bound (NULL: the default); b: the upper bound
 *   ON        ON ERROR GOTO: a NULL; b: the handler's GOTO, NULL for
 *             GOTO 0; flags LOCAL for ON LOCAL ERROR. ON n GOTO: a: n;
 *             b: the GOTOs, one per label. Their GOTOs have op TOK_ON
 *             and are never run themselves
 *   ERROR     op: TOK_ERROR for ERROR n, TOK_ERR for ERR = n; a: n
 *   IF        a: the condition; body: THEN's statements; b: ELSE's
 *             statements (an ELSEIF is an IF there, flagged ELSEIF);
 *             flags SINGLE_LINE
 *   FOR       a: the variable (a DECL if declared by FOR, else a NAME);
 *             b: from; c: to; d: the step (NULL: 1); body; number: the
 *             line of its NEXT. For a record (flags RECORD_FOR, from
 *             check_types): b: the statements that start it, up to its
 *             FOR operator's call; c: its NEXT operator's call, a MEMBER;
 *             d: its STEP operator's call, a CALL
 *   DO        op: TOK_WHILE, TOK_UNTIL or TOK_NONE; a: the condition;
 *             flags TEST_AT_END (LOOP WHILE); body
 *   WHILE     a: the condition; body
 *   SELECT    a: the value; body: the CASEs
 *   CASE      a: the tests (expressions, RANGEs for "x TO y", CASE_ISs);
 *             flags CASE_ELSE; body
 *   CASE_IS   op: the comparison's token; a: the value (CASE IS < 5)
 *   GOTO      text: the label
 *   EXIT      op: what it leaves: TOK_FOR, TOK_DO, TOK_WHILE, TOK_SUB,
 *             TOK_FUNCTION, TOK_CONSTRUCTOR, TOK_DESTRUCTOR or TOK_PROPERTY
 *   CONTINUE  op: TOK_FOR, TOK_DO or TOK_WHILE
 *   RETURN    a: the value, if any
 *   END       (END on its own: ends the program) a: the exit code, if any
 *   POINT     a, b: x and y, as in PSET (x, y)
 *   PSET      a: the POINT; c: the colour, if any
 *   LINE      a: the start POINT (NULL: where drawing ended); b: the end
 *             POINT; c: the colour, if any; flags BOX (B), FILLED (BF)
 *   OPEN      a: the file's name; op: TOK_INPUT, TOK_OUTPUT or TOK_APPEND;
 *             b: the file number
 *   CLOSE     a: the file numbers (none: all files)
 *   DATA      a: the values (NUMBERs and STRINGs)
 *   READ      a: the variables (NAMEs)
 *   RESTORE   text: the label, if any
 *   SHOW      text: what to show (DRIVES, PCI, USB, DISPLAYS or DISPLAY), or a:
 *             its expression (SixtyFour.Show); b: DISPLAY's ID, a string
 *   SUB       text: the name; a: the parameters (DECLs); body; d: for a
 *             member procedure (SUB Vec.show), the TYPE's name (a NAME),
 *             or for one of a namespace's defined outside it (SUB
 *             Space.show), the namespace's, with the NAME of the one it
 *             is inside in b (SUB Space.Vec.show);
 *             b: a STRING, its calling convention in op (TOK_CDECL,
 *             TOK_STDCALL, TOK_PASCAL; TOK_NONE if none is written) and
 *             its ALIAS in text (length 0 without one).
 *             A CONSTRUCTOR or DESTRUCTOR is a SUB with flags CONSTRUCTOR
 *             or DESTRUCTOR, named after its TYPE (text and d). A SUB
 *             written name() CONSTRUCTOR or DESTRUCTOR [priority] has
 *             flags STARTUP or SHUTDOWN, and whole the priority (0
 *             without one). A
 *             PROPERTY is a SUB (setter) or, with a result type, a
 *             FUNCTION (getter), with flags PROPERTY
 *   FUNCTION  text: the name; a: the parameters; op: the result's type,
 *             and c its name as in DECL; body; b and d as for SUB
 *             An OPERATOR is a SUB or FUNCTION with flags OPERATOR:
 *             oper: its operator's token (TOK_PLUS, TOK_NOT, TOK_LET),
 *             text: its name, the operator's spelling ("+", "+=" for a
 *             self operator, which also has flags SELF, as LET, CAST,
 *             FOR, STEP and NEXT do); d for a member one. A SUB's or
 *             FUNCTION's number: the line of its END
 *   DECLARE   a procedure declared: text: the name; a: the parameters;
 *             op and c: a FUNCTION's result type, TOK_NONE for a SUB; b
 *             as for SUB;
 *             flags CONSTRUCTOR, DESTRUCTOR, PROPERTY or OPERATOR (with
 *             oper) for those, VIRTUAL, ABSTRACT (with VIRTUAL) and
 *             OVERRIDE as written (a SUB or FUNCTION may have the first
 *             two too)
 *   TYPE      text: the name; a: the fields (DECLs), flags KEYWORD for
 *             one named as a keyword, with its STATIC fields (flags
 *             STATIC), REDIM fields (flags REDIM_FIELD) and CONSTs (flags
 *             CONSTANT); b: the member procedures
 *             (DECLAREs, flags STATIC for a STATIC one); c: its ENUMs;
 *             a field sized
 *             later has a RANGE without bounds for each ANY; d: the
 *             base's name (a NAME) of TYPE name EXTENDS base; body: n of
 *             FIELD = n, if it is written; number:
 *             the line of its END TYPE. An alias
 *             (TYPE Score AS INTEGER) has no fields, and its type as a
 *             DECL has it, in op and c (op is TOK_NONE for a TYPE)
 *   ENUM      text: the name (length 0 for none); op: TOK_INTEGER and c:
 *             a NAME of the name, whose symbol is the ENUM, as for a type
 *             that names it once aliases are replaced; a: the elements,
 *             DECLs of op and c as the ENUM's, each with its value in b
 *             (for one written without, the last value written plus
 *             how many elements on, or that count alone: rule_enum);
 *             flags EXPLICIT; number: the line of its END ENUM
 *   SCOPE     body: a block with a scope of its own (SCOPE ... END SCOPE)
 *   NAMESPACE text: the name (length 0 for one without); body: its
 *             declarations; number: the line of its END NAMESPACE.
 *             NAMESPACE A.B is a NAMESPACE A holding a NAMESPACE B, both
 *             ended by its END NAMESPACE; symbol: the namespace
 *   USING     a: the namespaces, NAMEs, each with the NAME of the one it
 *             is inside in b (USING A.B)
 *   WITH      a: the record; body; text of length 0: the name of the
 *             block's variable for the record, which ".field" uses (a
 *             NAME of length 0 before the MEMBER)
 */
#ifndef SIXTYFOUR_BASIC_AST_H
#define SIXTYFOUR_BASIC_AST_H

#include <stddef.h>
#include <stdint.h>
#include "basic/errors.h"
#include "basic/token.h"

typedef enum {
    AST_NUMBER,
    AST_STRING,
    AST_NAME,
    AST_BUILTIN,
    AST_UNARY,
    AST_BINARY,
    AST_MEMBER,
    AST_RECORD,
    AST_LIST,
    AST_CONSTRUCT,
    AST_CONVERT,
    AST_IIF,
    AST_INDEX,
    AST_ADDRESS,
    AST_DEREF,
    AST_NEW,
    AST_INDIRECT,
    AST_OMITTED,
    AST_LABEL,
    AST_PRINT,
    AST_SEPARATOR,
    AST_WIDTH,
    AST_ASSIGN,
    AST_SWAP,
    AST_MID,
    AST_LSET,
    AST_ERASE,
    AST_RESULT,
    AST_CALL,
    AST_INPUT,
    AST_COMMAND,
    AST_DIM,
    AST_REDIM,
    AST_VAR,
    AST_CONST,
    AST_DECL,
    AST_RANGE,
    AST_IF,
    AST_FOR,
    AST_DO,
    AST_WHILE,
    AST_SELECT,
    AST_CASE,
    AST_CASE_IS,
    AST_GOTO,
    AST_ON,
    AST_ERROR,
    AST_EXIT,
    AST_CONTINUE,
    AST_RETURN,
    AST_END,
    AST_SUB,
    AST_FUNCTION,
    AST_DECLARE,
    AST_POINT,
    AST_PSET, /* PSET, LINE, CIRCLE, PAINT, DRAW: body the image drawn on, or NULL */
    AST_LINE,
    AST_CIRCLE,
    AST_PAINT,
    AST_DRAW,
    AST_VIEW,        /* VIEW [SCREEN] [a - a->next [, c [, d]]]: the corners' POINTs, the
                   fill and border colours; AST_SCREEN for SCREEN */
    AST_WINDOW,      /* WINDOW [SCREEN] [a - a->next]: the corners' POINTs; AST_SCREEN */
    AST_VIEW_PRINT,  /* VIEW PRINT [a TO b]: the text rows; as a function VIEW PRINT() */
    AST_DRAW_STRING, /* DRAW STRING [a,] b, c, d: a the image drawn on or NULL, b the POINT,
                        c the text, d a PUT_MODE (a the colour or NULL, d the font or NULL) */
    AST_IMAGE_GET,   /* GET [a,] b - b->next, c: a the image read or NULL, b the POINTs,
                        c the image to fill */
    AST_IMAGE_PUT,   /* PUT [a,] b, c, d: a the image drawn on or NULL, b the POINT, c the
                        image to put, d a PUT_MODE (a the part's POINTs or NULL) */
    AST_PUT_MODE,    /* how PUT and DRAW STRING draw: whole the put_mode_t, b ALPHA's or
                        ADD's value or CUSTOM's FUNCTION, c CUSTOM's parameter */
    AST_OPEN,
    AST_CLOSE,
    AST_GET,  /* GET #a, b, c, d: a the number, b the place or NULL, c what to fill, d the
                 count or OMITTED, d->next the variable for the bytes read; AST_PARENS:
                 GET(...), a function that gives the error's number */
    AST_PUT,  /* PUT #a, b, c, d alike: c what to write */
    AST_SEEK, /* SEEK #a, b */
    AST_DATA,
    AST_READ,
    AST_RESTORE,
    AST_SHOW,
    AST_TYPE,
    AST_ENUM,
    AST_WITH,
    AST_SCOPE,
    AST_IS,
    AST_BASE,
    AST_BASE_INIT,
    AST_REMAKE,
    AST_NAMESPACE,
    AST_USING,
    AST_SIZEOF,
    AST_BITS,
    AST_TYPEOF,
    AST_POINTEE,
    AST_DELETE,
    AST_SIGNATURE,
} ast_kind_t;

/* The types of values (docs/basic.md, "Types"). TYPE_DOUBLE stands for
 * every numeric type (INTEGER, SINGLE and the others): the symbol keeps the
 * type as declared, and numeric.h works out an expression's. A RECORD
 * is a value of a TYPE ... END TYPE; the symbol says which TYPE. */
typedef enum {
    TYPE_NONE,
    TYPE_DOUBLE,
    TYPE_STRING,
    TYPE_RECORD,
} basic_type_t;

/* How PUT puts an image's pixels on what is under them (AST_PUT_MODE), as
 * FreeBASIC's PUT modes do. BLEND is ALPHA with a value. */
typedef enum {
    PUT_PSET,
    PUT_PRESET,
    PUT_AND,
    PUT_OR,
    PUT_XOR,
    PUT_TRANS,
    PUT_ALPHA,
    PUT_BLEND,
    PUT_ADD,
    PUT_CUSTOM,
} put_mode_t;

/* What an OPEN's ACCESS lets a file FOR BINARY or FOR RANDOM do (its number). */
#define OPEN_READ  1
#define OPEN_WRITE 2

/* Node flags; which apply depends on the kind (see above). */
enum {
    AST_PARENS      = 1 << 0,
    AST_GROUPED     = 1 << 1, /* an ASSIGN whose target is written in parentheses: (n) = 5 */
    AST_ARRAY       = 1 << 2,
    AST_BYREF       = 1 << 3,
    AST_BYVAL       = 1 << 4,
    AST_SHARED      = 1 << 5,
    AST_STATIC      = 1 << 6, /* a STATIC DIM; a TYPE's STATIC field's DECL; a STATIC
                                 member procedure's DECLARE, SUB or FUNCTION */
    AST_PRESERVE    = 1 << 7,
    AST_OVERLOAD    = 1 << 7, /* a SUB, FUNCTION or DECLARE written name OVERLOAD */
    AST_EXPLICIT    = 1 << 7, /* an ENUM written EXPLICIT: its elements only by its name */
    AST_SINGLE_LINE = 1 << 8,
    AST_EXTERN      = 1 << 8, /* a DIM that is EXTERN name AS type: it only declares */
    AST_ELSEIF      = 1 << 9,
    AST_UNION       = 1 << 9,  /* a TYPE written UNION; a group of fields that is a UNION */
    AST_OVERLAID    = 1 << 9,  /* a field's DECL in a UNION after its first member: it has
                                  no starting value of its own in a record's values */
    AST_INTO        = 1 << 9,  /* a GOTO to a label in a block not around it (validate_jumps) */
    AST_STARTUP     = 1 << 9,  /* a SUB written name() CONSTRUCTOR: runs before the program */
    AST_SHUTDOWN    = 1 << 10, /* a SUB written name() DESTRUCTOR: runs after it */
    AST_LOCAL       = 1 << 5,  /* an ON LOCAL ERROR */
    AST_TEST_AT_END = 1 << 10,
    AST_CASE_ELSE   = 1 << 11,
    AST_CONST_SELF  = 1 << 11, /* a SUB, FUNCTION or DECLARE written CONST SUB: its THIS is
                                  CONST */
    AST_LINE_INPUT  = 1 << 12,
    AST_BOX         = 1 << 13,
    AST_STEP        = 1 << 13, /* a POINT written STEP (x, y): relative */
    AST_PRESET      = 1 << 12, /* a PSET written PRESET */
    AST_SCREEN      = 1 << 12, /* a VIEW or WINDOW written VIEW SCREEN, WINDOW SCREEN */
    AST_STAY        = 1 << 13, /* an INPUT written INPUT; or LINE INPUT; a WRITE whose
                                  values end with a comma: no line end */
    AST_FILLED      = 1 << 14,
    AST_UNMADE      = 1 << 14, /* a NEW written type[n] {ANY}: nothing made in the memory */
    AST_OUT         = 1 << 14, /* an argument a built-in fills as a variable, not through
                                  a pointer (DIR's out_attrib) */
    AST_ANY_OF      = 1 << 14, /* an INSTR or INSTRREV whose search is written ANY "abc":
                                  any of its characters */
    AST_VIRTUAL     = 1 << 12, /* a SUB, FUNCTION or DECLARE written VIRTUAL (or ABSTRACT);
                                  a PROCPTR written PROCPTR(f, VIRTUAL ...): its slot */
    AST_CPTR        = 1 << 12, /* a CONVERT written CPTR: as CAST, but what does not convert
                                  is EXPECTED POINTER */
    AST_ABSTRACT    = 1 << 13, /* a SUB, FUNCTION or DECLARE written ABSTRACT */
    AST_OVERRIDE    = 1 << 14, /* a DECLARE written ... OVERRIDE */
    AST_DONE        = 1 << 15, /* set by the interpreter: a STATIC DIM has run */
    AST_CHECKED     = 1 << 15, /* a SIGNATURE whose parameters' values are checked */
    AST_ALONE       = 1 << 15, /* an INDIRECT that is a statement: its value is not used */
    AST_DISCARD     = 1 << 15, /* a COMMAND that calls the function of its name, its value let
                                  go (DIR in a program) */
    AST_WRITE       = 1 << 16, /* a PRINT that is WRITE */
    AST_ZSTRING     = 1 << 16, /* a DECL, CONVERT, alias TYPE, FUNCTION or DECLARE whose
                                  type is ZSTRING * n (op TOK_STRING, c the length) */
    AST_COPY        = 1 << 17, /* a RECORD that copies its one value (check_types) */
    AST_TEXT        = 1 << 17, /* an ADDRESS (STRPTR) of a string argument a ZSTRING PTR
                                  parameter takes that is no place's: of a copy in its
                                  symbol, a STRING (check_types, pass_text) */
    AST_FULL        = 1 << 17, /* a NAME or MEMBER of a STRING * n read whole, its padding
                                  included, as fbc's run-time functions read it */
    AST_BYTE        = 1 << 17, /* a DEREF of a ZSTRING PTR taken as its first character, a
                                  UBYTE, where it meets a number (pointer_byte) */
    AST_INITIALIZER = 1 << 18, /* a RECORD written (values), as a starting value; a CONVERT
                                  written TYPE<type> value, which converts as a starting value */
    AST_PEEKED      = 1 << 18, /* a DEREF that PEEK(type, a) or POKE type, a, v stands for:
                                  it may reach screen memory too (pointer_place) */
    AST_KEYWORD     = 1 << 19, /* a field's DECL named as a keyword */
    AST_CONSTRUCTOR = 1 << 20, /* a SUB or DECLARE that is a CONSTRUCTOR */
    AST_DESTRUCTOR  = 1 << 21, /* a SUB or DECLARE that is a DESTRUCTOR */
    AST_PROPERTY    = 1 << 22, /* a SUB, FUNCTION or DECLARE that is a PROPERTY */
    AST_OPERATOR    = 1 << 23, /* a SUB, FUNCTION or DECLARE that is an OPERATOR */
    AST_SELF        = 1 << 24, /* an OPERATOR that changes its record: +=, LET, CAST, FOR */
    AST_RECORD_FOR  = 1 << 25, /* a FOR loop whose variable is a record (check_types) */
    AST_READONLY    = 1 << 25, /* a DECL, FUNCTION, DECLARE, alias TYPE or CONVERT whose type
                                  is written AS CONST type: what has it may not be changed */
    AST_PRIVATE     = 1 << 26, /* a field's DECL or a member's DECLARE after PRIVATE: */
    AST_PROTECTED   = 1 << 27, /* a field's DECL or a member's DECLARE after PROTECTED: */
    AST_REDIM_FIELD = 1 << 28, /* a field's DECL written with REDIM: sized later, first so */
    AST_CONSTANT    = 1 << 29, /* a TYPE's CONST, a DECL among its fields */
    AST_HALTED      = 1 << 30, /* a NUMBER standing in for an operand past the halt; a
                                  name whose arguments the halt cuts off */
};

typedef struct ast_node ast_node_t;
typedef struct symbol   symbol_t;

struct ast_node {
    ast_kind_t      kind;
    uint32_t        line;    /* the line the node starts on, from 1 */
    token_type_t    op;      /* an operator, keyword or type, by kind */
    uint32_t        flags;   /* AST_PARENS and the others */
    double          number;  /* NUMBER: the value */
    int64_t         whole;   /* NUMBER of a whole-number type: the value exactly */
    token_type_t    numeric; /* NUMBER: its type, TOK_INTEGER and the others (numeric.h) */
    const char     *text;    /* a name, label or string, in the source */
    uint32_t        length;  /* how long text is */
    token_type_t    oper;    /* an OPERATOR's operator */
    ast_node_t     *a, *b, *c, *d;
    ast_node_t     *body;
    ast_node_t     *next;   /* the next node of a list */
    symbol_t       *symbol; /* what a name stands for (semantic analysis) */
    basic_type_t    type;   /* an expression's type (semantic analysis) */
    const symbol_t *target; /* the type a pointer value points to (semantic analysis); NULL
                               for any other value */
};

/* The memory nodes are taken from, in order, all freed together. Running
 * out raises OUT OF MEMORY. */
typedef struct {
    uint8_t       *base;
    size_t         size;
    size_t         used;
    basic_error_t *errors;
} ast_arena_t;

/* A list being built: its first node and where the next one goes. */
typedef struct {
    ast_node_t  *first;
    ast_node_t **tail;
} ast_list_t;

void        ast_arena_init(ast_arena_t *arena, void *base, size_t size, basic_error_t *errors);
void       *ast_alloc(ast_arena_t *arena, size_t size, uint32_t line);
ast_node_t *ast_new(ast_arena_t *arena, ast_kind_t kind, uint32_t line);
void        ast_list_init(ast_list_t *list);
void        ast_list_add(ast_list_t *list, ast_node_t *node);
uint32_t    ast_list_count(const ast_node_t *list);

#endif
