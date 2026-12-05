/*
 * BASIC's tokens: the words, numbers, strings and symbols the lexer cuts a
 * program into (objectquel's Token).
 *
 * Keywords are tokens of their own, from TOK_KEYWORD_FIRST on; everything
 * the language reserves is one, built-in functions included ("Keywords
 * cannot be names", docs/basic.md). The names of FreeBASIC's run-time
 * procedures (token_runtime) are keywords too, but the parser takes them
 * as names wherever a name may stand. Built-in functions that give a string
 * may also be written with "$" (LEFT$ is LEFT), as FreeBASIC allows.
 */
#ifndef SIXTYFOUR_BASIC_TOKEN_H
#define SIXTYFOUR_BASIC_TOKEN_H

#include <stdbool.h>
#include <stdint.h>

/* The keywords, in ASCII order (token_keyword relies on it): the token's
 * name, its spelling, and whether it may be written with "$". */
#define BASIC_KEYWORDS(X)            \
    X(ABS, "ABS", 0)                 \
    X(ABSTRACT, "ABSTRACT", 0)       \
    X(ACOS, "ACOS", 0)               \
    X(AND, "AND", 0)                 \
    X(ANDALSO, "ANDALSO", 0)         \
    X(ANY, "ANY", 0)                 \
    X(APPEND, "APPEND", 0)           \
    X(AS, "AS", 0)                   \
    X(ASC, "ASC", 0)                 \
    X(ASIN, "ASIN", 0)               \
    X(ATN, "ATN", 0)                 \
    X(BASE, "BASE", 0)               \
    X(BIN, "BIN", 1)                 \
    X(BORDER, "BORDER", 0)           \
    X(BYREF, "BYREF", 0)             \
    X(BYTE, "BYTE", 0)               \
    X(BYVAL, "BYVAL", 0)             \
    X(CASE, "CASE", 0)               \
    X(CAST, "CAST", 0)               \
    X(CD, "CD", 0)                   \
    X(CHDIR, "CHDIR", 0)             \
    X(CHR, "CHR", 1)                 \
    X(CLOSE, "CLOSE", 0)             \
    X(CLR, "CLR", 0)                 \
    X(CLS, "CLS", 0)                 \
    X(COLOR, "COLOR", 0)             \
    X(CONST, "CONST", 0)             \
    X(CONSTRUCTOR, "CONSTRUCTOR", 0) \
    X(CONTINUE, "CONTINUE", 0)       \
    X(COS, "COS", 0)                 \
    X(CSRLIN, "CSRLIN", 0)           \
    X(CURDIR, "CURDIR", 1)           \
    X(DATA, "DATA", 0)               \
    X(DECLARE, "DECLARE", 0)         \
    X(DESTRUCTOR, "DESTRUCTOR", 0)   \
    X(DIM, "DIM", 0)                 \
    X(DIR, "DIR", 1)                 \
    X(DO, "DO", 0)                   \
    X(DOUBLE, "DOUBLE", 0)           \
    X(DRIVE, "DRIVE", 0)             \
    X(ELSE, "ELSE", 0)               \
    X(ELSEIF, "ELSEIF", 0)           \
    X(END, "END", 0)                 \
    X(EOF, "EOF", 0)                 \
    X(EQV, "EQV", 0)                 \
    X(ERR, "ERR", 0)                 \
    X(EXIT, "EXIT", 0)               \
    X(EXP, "EXP", 0)                 \
    X(EXTENDS, "EXTENDS", 0)         \
    X(FILECOPY, "FILECOPY", 0)       \
    X(FILEEXISTS, "FILEEXISTS", 0)   \
    X(FIX, "FIX", 0)                 \
    X(FOR, "FOR", 0)                 \
    X(FRAC, "FRAC", 0)               \
    X(FRE, "FRE", 0)                 \
    X(FREEFILE, "FREEFILE", 0)       \
    X(FUNCTION, "FUNCTION", 0)       \
    X(GOTO, "GOTO", 0)               \
    X(HELP, "HELP", 0)               \
    X(HEX, "HEX", 1)                 \
    X(IF, "IF", 0)                   \
    X(IMP, "IMP", 0)                 \
    X(IMPLEMENTS, "IMPLEMENTS", 0)   \
    X(INCLUDE, "INCLUDE", 0)         \
    X(INKEY, "INKEY", 1)             \
    X(INPUT, "INPUT", 0)             \
    X(INSTR, "INSTR", 0)             \
    X(INT, "INT", 0)                 \
    X(INTEGER, "INTEGER", 0)         \
    X(IS, "IS", 0)                   \
    X(KILL, "KILL", 0)               \
    X(LBOUND, "LBOUND", 0)           \
    X(LCASE, "LCASE", 1)             \
    X(LEFT, "LEFT", 1)               \
    X(LEN, "LEN", 0)                 \
    X(LET, "LET", 0)                 \
    X(LINE, "LINE", 0)               \
    X(LOAD, "LOAD", 0)               \
    X(LOCATE, "LOCATE", 0)           \
    X(LOF, "LOF", 0)                 \
    X(LOG, "LOG", 0)                 \
    X(LONG, "LONG", 0)               \
    X(LONGINT, "LONGINT", 0)         \
    X(LOOP, "LOOP", 0)               \
    X(LTRIM, "LTRIM", 1)             \
    X(MID, "MID", 1)                 \
    X(MKDIR, "MKDIR", 0)             \
    X(MOD, "MOD", 0)                 \
    X(NAME, "NAME", 0)               \
    X(NEW, "NEW", 0)                 \
    X(NEXT, "NEXT", 0)               \
    X(NOT, "NOT", 0)                 \
    X(OCT, "OCT", 1)                 \
    X(OPEN, "OPEN", 0)               \
    X(OPERATOR, "OPERATOR", 0)       \
    X(OR, "OR", 0)                   \
    X(ORELSE, "ORELSE", 0)           \
    X(OUTPUT, "OUTPUT", 0)           \
    X(PALETTE, "PALETTE", 0)         \
    X(PEEK, "PEEK", 0)               \
    X(PEEK32, "PEEK32", 0)           \
    X(POINT, "POINT", 0)             \
    X(POKE, "POKE", 0)               \
    X(POKE32, "POKE32", 0)           \
    X(POS, "POS", 0)                 \
    X(PRESERVE, "PRESERVE", 0)       \
    X(PRINT, "PRINT", 0)             \
    X(PRIVATE, "PRIVATE", 0)         \
    X(PROPERTY, "PROPERTY", 0)       \
    X(PROTECTED, "PROTECTED", 0)     \
    X(PSET, "PSET", 0)               \
    X(PUBLIC, "PUBLIC", 0)           \
    X(RANDOMIZE, "RANDOMIZE", 0)     \
    X(READ, "READ", 0)               \
    X(REDIM, "REDIM", 0)             \
    X(REM, "REM", 0)                 \
    X(RESTORE, "RESTORE", 0)         \
    X(RETURN, "RETURN", 0)           \
    X(RGB, "RGB", 0)                 \
    X(RIGHT, "RIGHT", 1)             \
    X(RMDIR, "RMDIR", 0)             \
    X(RND, "RND", 0)                 \
    X(RTRIM, "RTRIM", 1)             \
    X(RUN, "RUN", 0)                 \
    X(SCOPE, "SCOPE", 0)             \
    X(SCREEN, "SCREEN", 0)           \
    X(SCREENINFO, "SCREENINFO", 0)   \
    X(SCREENRES, "SCREENRES", 0)     \
    X(SELECT, "SELECT", 0)           \
    X(SGN, "SGN", 0)                 \
    X(SHARED, "SHARED", 0)           \
    X(SHL, "SHL", 0)                 \
    X(SHORT, "SHORT", 0)             \
    X(SHOW, "SHOW", 0)               \
    X(SHR, "SHR", 0)                 \
    X(SIN, "SIN", 0)                 \
    X(SLEEP, "SLEEP", 0)             \
    X(SPACE, "SPACE", 1)             \
    X(SQR, "SQR", 0)                 \
    X(STATIC, "STATIC", 0)           \
    X(STEP, "STEP", 0)               \
    X(STR, "STR", 1)                 \
    X(STRING, "STRING", 1)           \
    X(SUB, "SUB", 0)                 \
    X(TAN, "TAN", 0)                 \
    X(THEN, "THEN", 0)               \
    X(THIS, "THIS", 0)               \
    X(TIME, "TIME", 1)               \
    X(TIMER, "TIMER", 0)             \
    X(TO, "TO", 0)                   \
    X(TRIM, "TRIM", 1)               \
    X(TYPE, "TYPE", 0)               \
    X(UBOUND, "UBOUND", 0)           \
    X(UBYTE, "UBYTE", 0)             \
    X(UCASE, "UCASE", 1)             \
    X(UINTEGER, "UINTEGER", 0)       \
    X(ULONG, "ULONG", 0)             \
    X(ULONGINT, "ULONGINT", 0)       \
    X(UNTIL, "UNTIL", 0)             \
    X(USHORT, "USHORT", 0)           \
    X(VAL, "VAL", 0)                 \
    X(VAR, "VAR", 0)                 \
    X(VIRTUAL, "VIRTUAL", 0)         \
    X(WEND, "WEND", 0)               \
    X(WHILE, "WHILE", 0)             \
    X(WITH, "WITH", 0)               \
    X(WRITE, "WRITE", 0)             \
    X(XOR, "XOR", 0)

#define BASIC_KEYWORD_ENUM(name, text, dollar) TOK_##name,

typedef enum {
    TOK_NONE = 0,
    TOK_SOURCE_END, /* the end of the source */
    TOK_ERROR,      /* something the lexer cannot read; token.error says what */
    TOK_NEWLINE,    /* the end of a line: statements end here */
    TOK_COLON,
    TOK_COMMA,
    TOK_SEMICOLON,
    TOK_PAREN_OPEN,
    TOK_PAREN_CLOSE,
    TOK_BRACE_OPEN, /* {1, 2}: an array's starting values */
    TOK_BRACE_CLOSE,
    TOK_HASH, /* #1 (a file number), #INCLUDE */
    TOK_DOT,  /* a record's field: room.name */
    TOK_PLUS,
    TOK_MINUS,
    TOK_STAR,
    TOK_SLASH,
    TOK_BACKSLASH,
    TOK_CARET,
    TOK_AMPERSAND,
    TOK_EQUAL,
    TOK_UNEQUAL,
    TOK_LESS,
    TOK_GREATER,
    TOK_LESS_EQUAL,
    TOK_GREATER_EQUAL,
    TOK_NUMBER,
    TOK_STRING_LITERAL,
    TOK_IDENTIFIER,
    TOK_KEYWORD_FIRST  = 100,
    TOK_KEYWORD_BEFORE = TOK_KEYWORD_FIRST - 1, /* so the first keyword is TOK_KEYWORD_FIRST */
    BASIC_KEYWORDS(BASIC_KEYWORD_ENUM) TOK_KEYWORD_END
} token_type_t;

/* One token. Its text is source[offset .. offset + length): for a string,
 * what lies between the quotes (a quote in it is written twice: quotes is
 * set); for an identifier, the name as written. */
typedef struct {
    token_type_t type;
    uint32_t     line;   /* the program line it is on, from 1 */
    uint32_t     offset; /* where its text starts in the source */
    uint32_t     length; /* how long its text is */
    double       number; /* TOK_NUMBER: the value */
    uint32_t     error;  /* TOK_ERROR: a basic_error_code_t */
    bool         dollar; /* a keyword written with "$" */
    bool         quotes; /* TOK_STRING_LITERAL: it holds doubled quotes */
} token_t;

token_type_t token_keyword(const char *text, uint32_t length, bool *dollar_allowed);
bool         token_reserved(token_type_t type);
bool         token_operator(token_type_t type);
bool         token_runtime(token_type_t type);
bool         token_overloaded(token_type_t type);
const char  *token_name(token_type_t type);
const char  *token_self_name(token_type_t type);
bool         token_operator_function(token_type_t type);

#endif
