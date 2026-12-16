/*
 * BASIC's tokens: the words, numbers, strings and symbols the lexer cuts a
 * program into (objectquel's Token).
 *
 * Keywords are tokens of their own, from TOK_KEYWORD_FIRST on; everything
 * the language reserves is one, built-in functions included ("Keywords
 * cannot be names", docs/basic.md). The names of FreeBASIC's run-time
 * procedures (token_runtime) are keywords too, but the parser takes them
 * as names wherever a name may stand. Any name may be written with "$" after
 * it (LEFT$ is LEFT, a$ is a), as fbc allows.
 */
#ifndef SIXTYFOUR_BASIC_TOKEN_H
#define SIXTYFOUR_BASIC_TOKEN_H

#include <stdbool.h>
#include <stdint.h>

/* The keywords, in ASCII order (token_keyword relies on it): the token's
 * name and its spelling. */
#define BASIC_KEYWORDS(X)           \
    X(ABS, "ABS")                   \
    X(ABSTRACT, "ABSTRACT")         \
    X(ACCESS, "ACCESS")             \
    X(ACOS, "ACOS")                 \
    X(ALIAS, "ALIAS")               \
    X(ALLOCATE, "ALLOCATE")         \
    X(AND, "AND")                   \
    X(ANDALSO, "ANDALSO")           \
    X(ANY, "ANY")                   \
    X(APPEND, "APPEND")             \
    X(AS, "AS")                     \
    X(ASC, "ASC")                   \
    X(ASIN, "ASIN")                 \
    X(ATN, "ATN")                   \
    X(BASE, "BASE")                 \
    X(BEEP, "BEEP")                 \
    X(BIN, "BIN")                   \
    X(BINARY, "BINARY")             \
    X(BOOLEAN, "BOOLEAN")           \
    X(BORDER, "BORDER")             \
    X(BYREF, "BYREF")               \
    X(BYTE, "BYTE")                 \
    X(BYVAL, "BYVAL")               \
    X(CALLOCATE, "CALLOCATE")       \
    X(CASE, "CASE")                 \
    X(CAST, "CAST")                 \
    X(CBOOL, "CBOOL")               \
    X(CBYTE, "CBYTE")               \
    X(CDBL, "CDBL")                 \
    X(CDECL, "CDECL")               \
    X(CHDIR, "CHDIR")               \
    X(CHR, "CHR")                   \
    X(CINT, "CINT")                 \
    X(CIRCLE, "CIRCLE")             \
    X(CLEAR, "CLEAR")               \
    X(CLNG, "CLNG")                 \
    X(CLNGINT, "CLNGINT")           \
    X(CLOSE, "CLOSE")               \
    X(CLR, "CLR")                   \
    X(CLS, "CLS")                   \
    X(COLOR, "COLOR")               \
    X(COMMAND, "COMMAND")           \
    X(CONST, "CONST")               \
    X(CONSTRUCTOR, "CONSTRUCTOR")   \
    X(CONTINUE, "CONTINUE")         \
    X(COS, "COS")                   \
    X(CPTR, "CPTR")                 \
    X(CSHORT, "CSHORT")             \
    X(CSIGN, "CSIGN")               \
    X(CSNG, "CSNG")                 \
    X(CSRLIN, "CSRLIN")             \
    X(CUBYTE, "CUBYTE")             \
    X(CUINT, "CUINT")               \
    X(CULNG, "CULNG")               \
    X(CULNGINT, "CULNGINT")         \
    X(CUNSG, "CUNSG")               \
    X(CURDIR, "CURDIR")             \
    X(CUSHORT, "CUSHORT")           \
    X(DATA, "DATA")                 \
    X(DATE, "DATE")                 \
    X(DATEADD, "DATEADD")           \
    X(DATEDIFF, "DATEDIFF")         \
    X(DATEPART, "DATEPART")         \
    X(DATESERIAL, "DATESERIAL")     \
    X(DATEVALUE, "DATEVALUE")       \
    X(DAY, "DAY")                   \
    X(DEALLOCATE, "DEALLOCATE")     \
    X(DECLARE, "DECLARE")           \
    X(DEFINED, "DEFINED")           \
    X(DELETE, "DELETE")             \
    X(DESTRUCTOR, "DESTRUCTOR")     \
    X(DEVICE, "DEVICE")             \
    X(DIM, "DIM")                   \
    X(DIR, "DIR")                   \
    X(DO, "DO")                     \
    X(DOUBLE, "DOUBLE")             \
    X(DRAW, "DRAW")                 \
    X(ELSE, "ELSE")                 \
    X(ELSEIF, "ELSEIF")             \
    X(END, "END")                   \
    X(ENUM, "ENUM")                 \
    X(EOF, "EOF")                   \
    X(EQV, "EQV")                   \
    X(ERASE, "ERASE")               \
    X(ERFN, "ERFN")                 \
    X(ERL, "ERL")                   \
    X(ERMN, "ERMN")                 \
    X(ERR, "ERR")                   \
    X(ERROR, "ERROR")               \
    X(EXIT, "EXIT")                 \
    X(EXP, "EXP")                   \
    X(EXPORT, "EXPORT")             \
    X(EXTENDS, "EXTENDS")           \
    X(EXTERN, "EXTERN")             \
    X(FIELD, "FIELD")               \
    X(FILEATTR, "FILEATTR")         \
    X(FILECOPY, "FILECOPY")         \
    X(FILEDATETIME, "FILEDATETIME") \
    X(FILEEXISTS, "FILEEXISTS")     \
    X(FILEFLUSH, "FILEFLUSH")       \
    X(FILELEN, "FILELEN")           \
    X(FILESETEOF, "FILESETEOF")     \
    X(FIX, "FIX")                   \
    X(FLIP, "FLIP")                 \
    X(FOR, "FOR")                   \
    X(FORMAT, "FORMAT")             \
    X(FRAC, "FRAC")                 \
    X(FRE, "FRE")                   \
    X(FREEFILE, "FREEFILE")         \
    X(FUNCTION, "FUNCTION")         \
    X(GET, "GET")                   \
    X(GETMOUSE, "GETMOUSE")         \
    X(GOSUB, "GOSUB")               \
    X(GOTO, "GOTO")                 \
    X(HELP, "HELP")                 \
    X(HEX, "HEX")                   \
    X(HOUR, "HOUR")                 \
    X(IF, "IF")                     \
    X(IIF, "IIF")                   \
    X(IMAGECREATE, "IMAGECREATE")   \
    X(IMAGEDESTROY, "IMAGEDESTROY") \
    X(IMAGEINFO, "IMAGEINFO")       \
    X(IMP, "IMP")                   \
    X(IMPLEMENTS, "IMPLEMENTS")     \
    X(INKEY, "INKEY")               \
    X(INP, "INP")                   \
    X(INPUT, "INPUT")               \
    X(INSTR, "INSTR")               \
    X(INSTRREV, "INSTRREV")         \
    X(INSTRUMENT, "INSTRUMENT")     \
    X(INT, "INT")                   \
    X(INTEGER, "INTEGER")           \
    X(IS, "IS")                     \
    X(ISDATE, "ISDATE")             \
    X(KILL, "KILL")                 \
    X(LBOUND, "LBOUND")             \
    X(LCASE, "LCASE")               \
    X(LEFT, "LEFT")                 \
    X(LEN, "LEN")                   \
    X(LET, "LET")                   \
    X(LIB, "LIB")                   \
    X(LINE, "LINE")                 \
    X(LOAD, "LOAD")                 \
    X(LOC, "LOC")                   \
    X(LOCAL, "LOCAL")               \
    X(LOCATE, "LOCATE")             \
    X(LOF, "LOF")                   \
    X(LOG, "LOG")                   \
    X(LONG, "LONG")                 \
    X(LONGINT, "LONGINT")           \
    X(LOOP, "LOOP")                 \
    X(LPRINT, "LPRINT")             \
    X(LSET, "LSET")                 \
    X(LTRIM, "LTRIM")               \
    X(MID, "MID")                   \
    X(MINUTE, "MINUTE")             \
    X(MKDIR, "MKDIR")               \
    X(MOD, "MOD")                   \
    X(MONTH, "MONTH")               \
    X(MONTHNAME, "MONTHNAME")       \
    X(MULTIKEY, "MULTIKEY")         \
    X(NAME, "NAME")                 \
    X(NAMESPACE, "NAMESPACE")       \
    X(NEW, "NEW")                   \
    X(NEXT, "NEXT")                 \
    X(NOT, "NOT")                   \
    X(NOW, "NOW")                   \
    X(OCT, "OCT")                   \
    X(ON, "ON")                     \
    X(OPEN, "OPEN")                 \
    X(OPERATOR, "OPERATOR")         \
    X(OR, "OR")                     \
    X(ORELSE, "ORELSE")             \
    X(OUT, "OUT")                   \
    X(OUTPUT, "OUTPUT")             \
    X(OVERLOAD, "OVERLOAD")         \
    X(PAINT, "PAINT")               \
    X(PALETTE, "PALETTE")           \
    X(PASCAL, "PASCAL")             \
    X(PCOPY, "PCOPY")               \
    X(PEEK, "PEEK")                 \
    X(PEEK32, "PEEK32")             \
    X(PLAY, "PLAY")                 \
    X(PLAYFILE, "PLAYFILE")         \
    X(PLAYING, "PLAYING")           \
    X(PMAP, "PMAP")                 \
    X(POINT, "POINT")               \
    X(POINTER, "POINTER")           \
    X(POKE, "POKE")                 \
    X(POKE32, "POKE32")             \
    X(POS, "POS")                   \
    X(PRESERVE, "PRESERVE")         \
    X(PRESET, "PRESET")             \
    X(PRINT, "PRINT")               \
    X(PRIVATE, "PRIVATE")           \
    X(PROCPTR, "PROCPTR")           \
    X(PROPERTY, "PROPERTY")         \
    X(PROTECTED, "PROTECTED")       \
    X(PSET, "PSET")                 \
    X(PTR, "PTR")                   \
    X(PUBLIC, "PUBLIC")             \
    X(PUT, "PUT")                   \
    X(RANDOM, "RANDOM")             \
    X(RANDOMIZE, "RANDOMIZE")       \
    X(READ, "READ")                 \
    X(REALLOCATE, "REALLOCATE")     \
    X(REDIM, "REDIM")               \
    X(REM, "REM")                   \
    X(RESTORE, "RESTORE")           \
    X(RESUME, "RESUME")             \
    X(RETURN, "RETURN")             \
    X(RGB, "RGB")                   \
    X(RGBA, "RGBA")                 \
    X(RIGHT, "RIGHT")               \
    X(RMDIR, "RMDIR")               \
    X(RND, "RND")                   \
    X(RSET, "RSET")                 \
    X(RTRIM, "RTRIM")               \
    X(RUN, "RUN")                   \
    X(SADD, "SADD")                 \
    X(SCOPE, "SCOPE")               \
    X(SCREEN, "SCREEN")             \
    X(SCREENCOPY, "SCREENCOPY")     \
    X(SCREENINFO, "SCREENINFO")     \
    X(SCREENLIST, "SCREENLIST")     \
    X(SCREENLOCK, "SCREENLOCK")     \
    X(SCREENPTR, "SCREENPTR")       \
    X(SCREENRES, "SCREENRES")       \
    X(SCREENSET, "SCREENSET")       \
    X(SCREENSYNC, "SCREENSYNC")     \
    X(SCREENUNLOCK, "SCREENUNLOCK") \
    X(SECOND, "SECOND")             \
    X(SEEK, "SEEK")                 \
    X(SELECT, "SELECT")             \
    X(SETMOUSE, "SETMOUSE")         \
    X(SGN, "SGN")                   \
    X(SHARED, "SHARED")             \
    X(SHL, "SHL")                   \
    X(SHORT, "SHORT")               \
    X(SHOW, "SHOW")                 \
    X(SHR, "SHR")                   \
    X(SILENCE, "SILENCE")           \
    X(SIN, "SIN")                   \
    X(SINGLE, "SINGLE")             \
    X(SIZEOF, "SIZEOF")             \
    X(SLEEP, "SLEEP")               \
    X(SOUND, "SOUND")               \
    X(SPACE, "SPACE")               \
    X(SPC, "SPC")                   \
    X(SQR, "SQR")                   \
    X(STATIC, "STATIC")             \
    X(STDCALL, "STDCALL")           \
    X(STEP, "STEP")                 \
    X(STOP, "STOP")                 \
    X(STR, "STR")                   \
    X(STRING, "STRING")             \
    X(STRPTR, "STRPTR")             \
    X(SUB, "SUB")                   \
    X(SWAP, "SWAP")                 \
    X(SYSTEM, "SYSTEM")             \
    X(TAB, "TAB")                   \
    X(TAN, "TAN")                   \
    X(THEN, "THEN")                 \
    X(THIS, "THIS")                 \
    X(TIME, "TIME")                 \
    X(TIMER, "TIMER")               \
    X(TIMESERIAL, "TIMESERIAL")     \
    X(TIMEVALUE, "TIMEVALUE")       \
    X(TO, "TO")                     \
    X(TRIM, "TRIM")                 \
    X(TYPE, "TYPE")                 \
    X(TYPEOF, "TYPEOF")             \
    X(UBOUND, "UBOUND")             \
    X(UBYTE, "UBYTE")               \
    X(UCASE, "UCASE")               \
    X(UINTEGER, "UINTEGER")         \
    X(ULONG, "ULONG")               \
    X(ULONGINT, "ULONGINT")         \
    X(UNION, "UNION")               \
    X(UNSIGNED, "UNSIGNED")         \
    X(UNTIL, "UNTIL")               \
    X(USHORT, "USHORT")             \
    X(USING, "USING")               \
    X(VAL, "VAL")                   \
    X(VALINT, "VALINT")             \
    X(VALLNG, "VALLNG")             \
    X(VALUINT, "VALUINT")           \
    X(VALULNG, "VALULNG")           \
    X(VAR, "VAR")                   \
    X(VARPTR, "VARPTR")             \
    X(VIEW, "VIEW")                 \
    X(VIRTUAL, "VIRTUAL")           \
    X(WAIT, "WAIT")                 \
    X(WEEKDAY, "WEEKDAY")           \
    X(WEEKDAYNAME, "WEEKDAYNAME")   \
    X(WEND, "WEND")                 \
    X(WHILE, "WHILE")               \
    X(WIDTH, "WIDTH")               \
    X(WINDOW, "WINDOW")             \
    X(WITH, "WITH")                 \
    X(WRITE, "WRITE")               \
    X(XOR, "XOR")                   \
    X(YEAR, "YEAR")                 \
    X(ZSTRING, "ZSTRING")

#define BASIC_KEYWORD_ENUM(name, text) TOK_##name,

typedef enum {
    TOK_NONE = 0,
    TOK_SOURCE_END, /* the end of the source */
    TOK_BAD,        /* something the lexer cannot read; token.error says what */
    TOK_STRAY,      /* a character no token is made of (~, |, a lone !): what is
                       expected where it stands is missing, as fbc reports it */
    TOK_NEWLINE,    /* the end of a line: statements end here */
    TOK_COLON,
    TOK_COMMA,
    TOK_SEMICOLON,
    TOK_PAREN_OPEN,
    TOK_PAREN_CLOSE,
    TOK_BRACE_OPEN, /* {1, 2}: an array's starting values */
    TOK_BRACE_CLOSE,
    TOK_BRACKET_OPEN, /* s[i]: a character of a string */
    TOK_BRACKET_CLOSE,
    TOK_HASH, /* #1 (a file number) */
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
    TOK_AT,    /* @x: the address of a variable */
    TOK_ARROW, /* p->field: a field of the record a pointer points to */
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
    uint32_t     line;     /* the program line it is on, from 1 */
    uint32_t     offset;   /* where its text starts in the source */
    uint32_t     length;   /* how long its text is */
    double       number;   /* TOK_NUMBER: the value */
    int64_t      whole;    /* TOK_NUMBER of a whole-number type: the value exactly */
    token_type_t kind;     /* TOK_NUMBER: its type, TOK_INTEGER and the others (numeric.h) */
    uint32_t     error;    /* TOK_BAD: a basic_error_code_t */
    bool         suffixed; /* a name written with a type suffix: %, &, !, # or $ */
    bool         quotes;   /* TOK_STRING_LITERAL: it holds doubled quotes */
    bool         escapes;  /* TOK_STRING_LITERAL: it is escaped, !"..." */
    bool         macro;    /* a name the preprocessor marked: a macro's, left as it is */
} token_t;

token_type_t token_keyword(const char *text, uint32_t length);
bool         token_reserved(token_type_t type);
bool         token_operator(token_type_t type);
bool         token_runtime(token_type_t type);
bool         token_command_only(token_type_t type);
bool         token_member_only(token_type_t type);
bool         token_macro(token_type_t type);
bool         token_file_bi(token_type_t type);
bool         token_declared_only(token_type_t type);
bool         token_declared(token_type_t type);
uint32_t     token_runtime_bit(token_type_t type);
const char  *token_runtime_alias(token_type_t type);
bool         token_overloaded(token_type_t type);
const char  *token_name(token_type_t type);
const char  *token_self_name(token_type_t type);
bool         token_operator_function(token_type_t type);

#endif
