#include "basic/token.h"
#include <stddef.h>

#define BASIC_KEYWORD_ENTRY(name, text) { text, TOK_##name },

typedef struct {
    const char  *text;
    token_type_t type;
} keyword_t;

/* The keywords in ASCII order, for a binary search. */
static const keyword_t keywords[] = { BASIC_KEYWORDS(BASIC_KEYWORD_ENTRY) };

#define KEYWORD_COUNT (sizeof keywords / sizeof keywords[0])

_Static_assert(KEYWORD_COUNT == TOK_KEYWORD_END - TOK_KEYWORD_FIRST, "a table entry per keyword");

/* The names of the tokens that are not keywords, for messages and tests. */
static const char *const symbol_names[] = {
    [TOK_NONE]           = "NONE",
    [TOK_SOURCE_END]     = "END OF FILE",
    [TOK_BAD]            = "ERROR",
    [TOK_STRAY]          = "CHARACTER",
    [TOK_NEWLINE]        = "NEWLINE",
    [TOK_COLON]          = ":",
    [TOK_COMMA]          = ",",
    [TOK_SEMICOLON]      = ";",
    [TOK_PAREN_OPEN]     = "(",
    [TOK_PAREN_CLOSE]    = ")",
    [TOK_BRACE_OPEN]     = "{",
    [TOK_BRACE_CLOSE]    = "}",
    [TOK_BRACKET_OPEN]   = "[",
    [TOK_BRACKET_CLOSE]  = "]",
    [TOK_HASH]           = "#",
    [TOK_DOT]            = ".",
    [TOK_PLUS]           = "+",
    [TOK_MINUS]          = "-",
    [TOK_STAR]           = "*",
    [TOK_SLASH]          = "/",
    [TOK_BACKSLASH]      = "\\",
    [TOK_CARET]          = "^",
    [TOK_AMPERSAND]      = "&",
    [TOK_EQUAL]          = "=",
    [TOK_UNEQUAL]        = "<>",
    [TOK_LESS]           = "<",
    [TOK_GREATER]        = ">",
    [TOK_LESS_EQUAL]     = "<=",
    [TOK_GREATER_EQUAL]  = ">=",
    [TOK_AT]             = "@",
    [TOK_ARROW]          = "->",
    [TOK_NUMBER]         = "NUMBER",
    [TOK_STRING_LITERAL] = "STRING LITERAL",
    [TOK_IDENTIFIER]     = "NAME",
};

#define SYMBOL_COUNT (sizeof symbol_names / sizeof symbol_names[0])

/**
 * Compares a word with a keyword's spelling, ignoring case.
 *
 * @param text     the word
 * @param length   its length
 * @param keyword  the keyword's spelling, in capitals, NUL-terminated
 * @return         below 0, 0 or above 0 as the word sorts before, equal to
 *                 or after the keyword
 */
static int compare_word(const char *text, uint32_t length, const char *keyword) {
    for (uint32_t i = 0; i < length; i++) {
        char c = text[i] >= 'a' && text[i] <= 'z' ? (char)(text[i] - 'a' + 'A') : text[i];
        if (keyword[i] == '\0' || c != keyword[i]) {
            return keyword[i] == '\0' ? 1 : c - keyword[i];
        }
    }
    return keyword[length] == '\0' ? 0 : -1;
}

/**
 * Looks a word up among the keywords, ignoring case.
 *
 * @param text    the word (not NUL-terminated)
 * @param length  its length
 * @return        the keyword's token, or TOK_IDENTIFIER if the word is not
 *                a keyword
 */
token_type_t token_keyword(const char *text, uint32_t length) {
    uint32_t low = 0, high = KEYWORD_COUNT;

    /* Halve the range until the word is found or the range is empty. */
    while (low < high) {
        uint32_t mid = (low + high) / 2;
        int      cmp = compare_word(text, length, keywords[mid].text);
        if (cmp == 0) {
            return keywords[mid].type;
        }
        if (cmp < 0) {
            high = mid;
        } else {
            low = mid + 1;
        }
    }
    return TOK_IDENTIFIER;
}

/**
 * Whether a keyword is one of FreeBASIC's keywords proper (its
 * FB_TKCLASS_KEYWORD, symb-keyword.bas), as opposed to its quirk keywords
 * (PRINT, LEN) and the words it does not reserve (CLS, SHOW). A field may
 * be named as one only in a TYPE without member procedures.
 *
 * @param type  the token type
 * @return      true for such a keyword
 */
bool token_reserved(token_type_t type) {
    switch (type) {
    case TOK_ABS:
    case TOK_ABSTRACT:
    case TOK_ALIAS:
    case TOK_ANY:
    case TOK_AS:
    case TOK_BASE:
    case TOK_BOOLEAN:
    case TOK_BYREF:
    case TOK_BYTE:
    case TOK_BYVAL:
    case TOK_CASE:
    case TOK_CDECL:
    case TOK_CONST:
    case TOK_CONSTRUCTOR:
    case TOK_CONTINUE:
    case TOK_DECLARE:
    case TOK_DELETE:
    case TOK_DESTRUCTOR:
    case TOK_DIM:
    case TOK_DO:
    case TOK_DOUBLE:
    case TOK_ELSE:
    case TOK_ELSEIF:
    case TOK_END:
    case TOK_ENUM:
    case TOK_EXIT:
    case TOK_EXPORT:
    case TOK_EXTENDS:
    case TOK_EXTERN:
    case TOK_FIELD:
    case TOK_FIX:
    case TOK_FOR:
    case TOK_FRAC:
    case TOK_FUNCTION:
    case TOK_GOTO:
    case TOK_IF:
    case TOK_IMPLEMENTS:
    case TOK_INT:
    case TOK_INTEGER:
    case TOK_IS:
    case TOK_LIB:
    case TOK_LONG:
    case TOK_LONGINT:
    case TOK_LOOP:
    case TOK_NAMESPACE:
    case TOK_NEW:
    case TOK_NEXT:
    case TOK_OVERLOAD:
    case TOK_PASCAL:
    case TOK_PEEK:
    case TOK_POINTER:
    case TOK_POKE:
    case TOK_PRIVATE:
    case TOK_PROCPTR:
    case TOK_PROPERTY:
    case TOK_PROTECTED:
    case TOK_PTR:
    case TOK_PUBLIC:
    case TOK_REM:
    case TOK_RETURN:
    case TOK_SADD:
    case TOK_SCOPE:
    case TOK_SELECT:
    case TOK_SGN:
    case TOK_SHARED:
    case TOK_SHORT:
    case TOK_SINGLE:
    case TOK_STATIC:
    case TOK_STEP:
    case TOK_STRING:
    case TOK_STRPTR:
    case TOK_SUB:
    case TOK_THEN:
    case TOK_TO:
    case TOK_TYPE:
    case TOK_TYPEOF:
    case TOK_UBYTE:
    case TOK_UINTEGER:
    case TOK_ULONG:
    case TOK_ULONGINT:
    case TOK_UNION:
    case TOK_UNSIGNED:
    case TOK_UNTIL:
    case TOK_USHORT:
    case TOK_USING:
    case TOK_VAR:
    case TOK_VARPTR:
    case TOK_VIRTUAL:
    case TOK_WEND:
    case TOK_WHILE:
    case TOK_WITH:
    case TOK_ZSTRING:
        return true;
    default:
        return false;
    }
}

/**
 * Whether a keyword is an operator (FreeBASIC's FB_TKCLASS_OPERATOR),
 * which cannot name even a field.
 *
 * @param type  the token type
 * @return      true for AND, ANDALSO, DELETE, EQV, IMP, MOD, NEW, NOT, OR, ORELSE,
 *              SHL, SHR and XOR
 */
bool token_operator(token_type_t type) {
    switch (type) {
    case TOK_AND:
    case TOK_ANDALSO:
    case TOK_DELETE:
    case TOK_EQV:
    case TOK_IMP:
    case TOK_MOD:
    case TOK_NEW:
    case TOK_NOT:
    case TOK_OR:
    case TOK_ORELSE:
    case TOK_SHL:
    case TOK_SHR:
    case TOK_XOR:
        return true;
    default:
        return false;
    }
}

/**
 * The name of an operator's self version, as an OPERATOR is named in a
 * TYPE: "+=" for +, "MOD=" for MOD (FreeBASIC's astGetOpSelfVer).
 *
 * @param type  the operator's token
 * @return      the name; NULL for an operator that has no self version
 */
const char *token_self_name(token_type_t type) {
    switch (type) {
    case TOK_PLUS:
        return "+=";
    case TOK_MINUS:
        return "-=";
    case TOK_STAR:
        return "*=";
    case TOK_SLASH:
        return "/=";
    case TOK_BACKSLASH:
        return "\\=";
    case TOK_CARET:
        return "^=";
    case TOK_AMPERSAND:
        return "&=";
    case TOK_MOD:
        return "MOD=";
    case TOK_SHL:
        return "SHL=";
    case TOK_SHR:
        return "SHR=";
    case TOK_AND:
        return "AND=";
    case TOK_OR:
        return "OR=";
    case TOK_XOR:
        return "XOR=";
    case TOK_EQV:
        return "EQV=";
    case TOK_IMP:
        return "IMP=";
    default:
        return NULL;
    }
}

/**
 * Whether a built-in function is one fbc counts as an operator, which an
 * OPERATOR may be named after, to take a record (FreeBASIC's cOperator).
 *
 * @param type  the function's keyword
 * @return      true for ABS, LEN and the others
 */
bool token_operator_function(token_type_t type) {
    switch (type) {
    case TOK_ABS:
    case TOK_SGN:
    case TOK_FIX:
    case TOK_FRAC:
    case TOK_INT:
    case TOK_EXP:
    case TOK_LOG:
    case TOK_SIN:
    case TOK_ASIN:
    case TOK_COS:
    case TOK_ACOS:
    case TOK_TAN:
    case TOK_ATN:
    case TOK_SQR:
    case TOK_LEN:
        return true;
    default:
        return false;
    }
}

/**
 * A token type's name, for messages and tests: the keyword's spelling, the
 * symbol itself, or a description such as "NUMBER".
 *
 * @param type  the token type
 * @return      its name; "?" for a value that is no token type
 */
const char *token_name(token_type_t type) {
    uint32_t i = (uint32_t)type;

    if (i < SYMBOL_COUNT) {
        return symbol_names[i] ? symbol_names[i] : "?";
    }
    if (i >= TOK_KEYWORD_FIRST && i < TOK_KEYWORD_END) {
        return keywords[i - TOK_KEYWORD_FIRST].text;
    }
    return "?";
}

/**
 * Whether a keyword is one of FreeBASIC's macros: a keyword at READY.
 * only, where there is no preprocessor; in a program an ordinary name,
 * the preprocessor's macro (preprocessor/intrinsic.c).
 *
 * @param type  the token type
 * @return      true for RGB and RGBA
 */
bool token_macro(token_type_t type) {
    return type == TOK_RGB || type == TOK_RGBA;
}

/**
 * Whether a keyword is one of SIXTYFOUR OS's own commands, which FreeBASIC
 * does not have: a keyword at READY. only; in a program an ordinary name,
 * the command being SixtyFour.name there (docs/basic.md, "The SixtyFour
 * namespace").
 *
 * @param type  the token type
 * @return      true for BORDER, CLR, HELP, INSTRUMENT, LOAD, PLAY,
 *              PLAYFILE, SHOW, SILENCE and SOUND
 */
bool token_command_only(token_type_t type) {
    switch (type) {
    case TOK_BORDER:
    case TOK_CLR:
    case TOK_HELP:
    case TOK_INSTRUMENT:
    case TOK_LOAD:
    case TOK_PLAY:
    case TOK_PLAYFILE:
    case TOK_SHOW:
    case TOK_SILENCE:
    case TOK_SOUND:
        return true;
    default:
        return false;
    }
}

/**
 * Whether a keyword is only a member of the SixtyFour namespace, with no
 * command at READY.: an ordinary name everywhere else (SixtyFour.Device;
 * at READY. @#9 selects a device; SixtyFour.Playing).
 *
 * @param type  the token type
 * @return      true for DEVICE and PLAYING
 */
bool token_member_only(token_type_t type) {
    return type == TOK_DEVICE || type == TOK_PLAYING;
}

/* file.bi's, datetime.bi's and string.bi's functions and the names
 * FreeBASIC's run-time library gives them, which their DECLAREs name in
 * their ALIAS. */
static const struct {
    token_type_t type;
    const char  *alias;
} runtime[] = {
    { TOK_FILEATTR,     "fb_FileAttr"     },
    { TOK_FILECOPY,     "fb_FileCopy"     },
    { TOK_FILEDATETIME, "fb_FileDateTime" },
    { TOK_FILEEXISTS,   "fb_FileExists"   },
    { TOK_FILEFLUSH,    "fb_FileFlush"    },
    { TOK_FILELEN,      "fb_FileLen"      },
    { TOK_FILESETEOF,   "fb_FileSetEof"   },
    { TOK_DATEADD,      "fb_DateAdd"      },
    { TOK_DATEDIFF,     "fb_DateDiff"     },
    { TOK_DATEPART,     "fb_DatePart"     },
    { TOK_DATESERIAL,   "fb_DateSerial"   },
    { TOK_DATEVALUE,    "fb_DateValue"    },
    { TOK_DAY,          "fb_Day"          },
    { TOK_HOUR,         "fb_Hour"         },
    { TOK_ISDATE,       "fb_IsDate"       },
    { TOK_MINUTE,       "fb_Minute"       },
    { TOK_MONTH,        "fb_Month"        },
    { TOK_MONTHNAME,    "fb_MonthName"    },
    { TOK_NOW,          "fb_Now"          },
    { TOK_SECOND,       "fb_Second"       },
    { TOK_TIMESERIAL,   "fb_TimeSerial"   },
    { TOK_TIMEVALUE,    "fb_TimeValue"    },
    { TOK_WEEKDAY,      "fb_Weekday"      },
    { TOK_WEEKDAYNAME,  "fb_WeekdayName"  },
    { TOK_YEAR,         "fb_Year"         },
    { TOK_FORMAT,       "fb_StrFormat"    },
};

/**
 * One of file.bi's or datetime.bi's functions as a bit of a set
 * (lexer_t.declared).
 *
 * @param type  the token type
 * @return      its bit; 0 for any other token
 */
uint32_t token_runtime_bit(token_type_t type) {
    for (uint32_t i = 0; i < sizeof runtime / sizeof runtime[0]; i++) {
        if (runtime[i].type == type) {
            return 1u << i;
        }
    }
    return 0;
}

/**
 * The name FreeBASIC's run-time library gives one of file.bi's or
 * datetime.bi's functions, as a DECLARE of it names it in its ALIAS:
 * "fb_FileCopy" for FILECOPY, "fb_DateSerial" for DATESERIAL.
 *
 * @param type  the token type
 * @return      the name; NULL for any other token
 */
const char *token_runtime_alias(token_type_t type) {
    for (uint32_t i = 0; i < sizeof runtime / sizeof runtime[0]; i++) {
        if (runtime[i].type == type) {
            return runtime[i].alias;
        }
    }
    return NULL;
}

/**
 * Whether a keyword is one of the functions FreeBASIC's file.bi declares:
 * a keyword at READY. (FILECOPY, FILEEXISTS, FILELEN ...) and in a program
 * after #INCLUDE "file.bi", else an ordinary name.
 *
 * @param type  the token type
 * @return      true for FILEATTR, FILECOPY, FILEDATETIME, FILEEXISTS,
 *              FILEFLUSH, FILELEN and FILESETEOF
 */
bool token_file_bi(token_type_t type) {
    switch (type) {
    case TOK_FILEATTR:
    case TOK_FILECOPY:
    case TOK_FILEDATETIME:
    case TOK_FILEEXISTS:
    case TOK_FILEFLUSH:
    case TOK_FILELEN:
    case TOK_FILESETEOF:
        return true;
    default:
        return false;
    }
}

/**
 * Whether a keyword is one of the functions FreeBASIC's datetime.bi or
 * string.bi declares: a keyword only after its DECLARE (#INCLUDE
 * "datetime.bi"), at READY. too, else an ordinary name, as DAY, MONTH,
 * FORMAT and the others often are.
 *
 * @param type  the token type
 * @return      true for DATESERIAL, YEAR, NOW, FORMAT and the others
 */
bool token_declared_only(token_type_t type) {
    return type != TOK_NONE && token_runtime_bit(type) && !token_file_bi(type);
}

/**
 * Whether a keyword is a function a DECLARE of FreeBASIC's headers makes
 * known: file.bi's, datetime.bi's or string.bi's (token_runtime_alias).
 *
 * @param type  the token type
 * @return      true if it is
 */
bool token_declared(token_type_t type) {
    return token_runtime_bit(type) != 0;
}

/**
 * Whether a keyword is a procedure of FreeBASIC's run-time library, which
 * it declares rather than reserves (rtl-*.bas): a name, which a field, a
 * member procedure, a TYPE or a label may have, and which a SUB or
 * FUNCTION of the program may have if it is overloaded there
 * (token_overloaded), but no variable, CONST or parameter.
 *
 * @param type  the token type
 * @return      true for BIN, CLS, LEFT, LOCATE, RND, TIMER and the others
 */
bool token_runtime(token_type_t type) {
    switch (type) {
    case TOK_ALLOCATE:
    case TOK_BEEP:
    case TOK_BIN:
    case TOK_CALLOCATE:
    case TOK_CHDIR:
    case TOK_CLEAR:
    case TOK_CLS:
    case TOK_COMMAND:
    case TOK_CSRLIN:
    case TOK_CURDIR:
    case TOK_DATE:
    case TOK_DEALLOCATE:
    case TOK_DIR:
    case TOK_EOF:
    case TOK_SCREENPTR:
    case TOK_SCREENLIST:
    case TOK_SCREENSET:
    case TOK_SCREENCOPY:
    case TOK_SCREENSYNC:
    case TOK_PMAP:
    case TOK_FLIP:
    case TOK_PCOPY:
    case TOK_INP:
    case TOK_GETMOUSE:
    case TOK_SETMOUSE:
    case TOK_MULTIKEY:
    case TOK_OUT:
    case TOK_WAIT:
    case TOK_ERFN:
    case TOK_ERL:
    case TOK_ERMN:
    case TOK_FRE:
    case TOK_FREEFILE:
    case TOK_HEX:
    case TOK_IMAGEDESTROY:
    case TOK_IMAGEINFO:
    case TOK_INKEY:
    case TOK_KILL:
    case TOK_LEFT:
    case TOK_LOC:
    case TOK_LOCATE:
    case TOK_LOF:
    case TOK_MKDIR:
    case TOK_OCT:
    case TOK_POS:
    case TOK_RANDOMIZE:
    case TOK_REALLOCATE:
    case TOK_RIGHT:
    case TOK_RMDIR:
    case TOK_RND:
    case TOK_RUN:
    case TOK_SCREENINFO:
    case TOK_SCREENLOCK:
    case TOK_SCREENRES:
    case TOK_SCREENUNLOCK:
    case TOK_SLEEP:
    case TOK_SPACE:
    case TOK_STOP:
    case TOK_SYSTEM:
    case TOK_TIME:
    case TOK_TIMER:
    case TOK_VAL:
    case TOK_VALINT:
    case TOK_VALLNG:
    case TOK_VALUINT:
    case TOK_VALULNG:
        return true;
    default:
        return false;
    }
}

/**
 * Whether a run-time procedure is overloaded in FreeBASIC (FB_RTL_OPT_OVER):
 * a SUB or FUNCTION of the program of its name is one more overload, which
 * a call takes if its arguments fit it; one of any other run-time
 * procedure's name is DUPLICATED DEFINITION.
 *
 * @param type  the token type
 * @return      true for BIN, DIR, GETMOUSE, HEX, IMAGEINFO, LEFT, OCT, POS, RIGHT,
 *              SCREENINFO, SLEEP and the VAL functions
 */
bool token_overloaded(token_type_t type) {
    switch (type) {
    case TOK_BIN:
    case TOK_DIR:
    case TOK_GETMOUSE:
    case TOK_HEX:
    case TOK_IMAGEINFO:
    case TOK_LEFT:
    case TOK_OCT:
    case TOK_POS:
    case TOK_RIGHT:
    case TOK_SCREENINFO:
    case TOK_SLEEP:
    case TOK_VAL:
    case TOK_VALINT:
    case TOK_VALLNG:
    case TOK_VALUINT:
    case TOK_VALULNG:
        return true;
    default:
        return false;
    }
}
