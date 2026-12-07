/*
 * FreeBASIC's own macros (pp.h), defined from the start, with the values
 * fbc 1.10.1 gives them (symb-define.bas): its version, the options it
 * was run with as SIXTYFOUR BASIC runs a program (__FB_ERR__ as with
 * -exx, as run-time errors are checked), the file, the line, the date
 * and the time. It is a 64-bit x86 fbc, but on no system fbc knows:
 * __FB_WIN32__, __FB_LINUX__ and the like are not defined.
 *
 * __FUNCTION__ is defined, but stays as it is: the parser, which knows
 * the procedure it is in, replaces it (rules/primary.c). The macros with
 * parameters come after these (function.c).
 */
#include "basic/preprocessor/pp.h"

/* What a macro stands for. */
typedef enum {
    VALUE_TEXT,     /* its value, as it is */
    VALUE_STRING,   /* its value, in quotes */
    VALUE_EMPTY,    /* nothing */
    VALUE_LINE,     /* the line's number */
    VALUE_FILE,     /* the file's name, in quotes */
    VALUE_FILE_NQ,  /* the file's name */
    VALUE_DATE,     /* mm-dd-yyyy, in quotes */
    VALUE_DATE_ISO, /* yyyy-mm-dd, in quotes */
    VALUE_TIME,     /* hh:mm:ss, in quotes */
    VALUE_PATH,     /* the current directory, in quotes */
    VALUE_PARSER,   /* left as it is, for the parser */
} value_kind_t;

static const struct {
    const char  *name;
    value_kind_t kind;
    const char  *value;
} intrinsics[] = {
    { "__FB_VERSION__",         VALUE_STRING,   "1.10.1"                                   },
    { "__FB_BUILD_DATE__",      VALUE_STRING,   "12-24-2023"                               },
    { "__FB_BUILD_DATE_ISO__",  VALUE_STRING,   "2023-12-24"                               },
    { "__FB_VER_MAJOR__",       VALUE_TEXT,     "1"                                        },
    { "__FB_VER_MINOR__",       VALUE_TEXT,     "10"                                       },
    { "__FB_VER_PATCH__",       VALUE_TEXT,     "1"                                        },
    { "__FB_SIGNATURE__",       VALUE_STRING,   "FreeBASIC 1.10.1"                         },
    { "__FB_BUILD_SHA1__",      VALUE_STRING,   "14dbf158b85bfe24ed4a56f2d16d499423e38594" },
    { "__FB_MT__",              VALUE_TEXT,     "0"                                        },
    { "__FILE__",               VALUE_FILE,     ""                                         },
    { "__FILE_NQ__",            VALUE_FILE_NQ,  ""                                         },
    { "__FUNCTION__",           VALUE_PARSER,   ""                                         },
    { "__FUNCTION_NQ__",        VALUE_PARSER,   ""                                         },
    { "__LINE__",               VALUE_LINE,     ""                                         },
    { "__DATE__",               VALUE_DATE,     ""                                         },
    { "__DATE_ISO__",           VALUE_DATE_ISO, ""                                         },
    { "__TIME__",               VALUE_TIME,     ""                                         },
    { "__PATH__",               VALUE_PATH,     ""                                         },
    { "__FB_OPTION_BYVAL__",    VALUE_TEXT,     "0"                                        },
    { "__FB_OPTION_DYNAMIC__",  VALUE_TEXT,     "0"                                        },
    { "__FB_OPTION_ESCAPE__",   VALUE_TEXT,     "0"                                        },
    { "__FB_OPTION_EXPLICIT__", VALUE_TEXT,     "-1"                                       },
    { "__FB_OPTION_PRIVATE__",  VALUE_TEXT,     "0"                                        },
    { "__FB_OPTION_GOSUB__",    VALUE_TEXT,     "0"                                        },
    { "__FB_OUT_EXE__",         VALUE_TEXT,     "-1"                                       },
    { "__FB_OUT_LIB__",         VALUE_TEXT,     "0"                                        },
    { "__FB_OUT_DLL__",         VALUE_TEXT,     "0"                                        },
    { "__FB_OUT_OBJ__",         VALUE_TEXT,     "0"                                        },
    { "__FB_DEBUG__",           VALUE_TEXT,     "0"                                        },
    { "__FB_ERR__",             VALUE_TEXT,     "799"                                      },
    { "__FB_LANG__",            VALUE_STRING,   "fb"                                       },
    { "__FB_BACKEND__",         VALUE_STRING,   "gcc"                                      },
    { "__FB_FPU__",             VALUE_STRING,   "x87"                                      },
    { "__FB_FPMODE__",          VALUE_STRING,   "precise"                                  },
    { "__FB_GCC__",             VALUE_TEXT,     "-1"                                       },
    { "__FB_GUI__",             VALUE_TEXT,     "0"                                        },
    { "__FB_OPTIMIZE__",        VALUE_TEXT,     "0"                                        },
    { "__FB_VECTORIZE__",       VALUE_TEXT,     "0"                                        },
    { "__FB_64BIT__",           VALUE_EMPTY,    ""                                         },
    { "__FB_X86__",             VALUE_EMPTY,    ""                                         },
    { "__FB_MAIN__",            VALUE_EMPTY,    ""                                         },
    { "__FB_ASM__",             VALUE_STRING,   "intel"                                    },
};

#define INTRINSIC_COUNT (sizeof intrinsics / sizeof intrinsics[0])

/**
 * Which of FreeBASIC's own macros a name is, unless #UNDEF took it away.
 *
 * @param pp      the preprocessor
 * @param name    the name
 * @param length  its length
 * @return        its place among them, or -1
 */
int pp_intrinsic(const preprocessor_t *pp, const char *name, uint32_t length) {
    if (length < 4 || name[0] != '_' || name[1] != '_') {
        return -1;
    }
    for (uint32_t i = 0; i < INTRINSIC_COUNT; i++) {
        if (pp_word(name, length, intrinsics[i].name) && !(pp->undefined & (1ull << i))) {
            return (int)i;
        }
    }
    int function = pp_function(name, length);
    if (function < 0 || (pp->undefined & (1ull << (INTRINSIC_COUNT + (uint32_t)function)))) {
        return -1;
    }
    return (int)INTRINSIC_COUNT + function;
}

/**
 * Which macro with parameters one of FreeBASIC's own macros is.
 *
 * @param which  its place among them (pp_intrinsic)
 * @return       its place among those with parameters (pp_function), or -1
 */
int pp_intrinsic_function(int which) {
    return which >= (int)INTRINSIC_COUNT ? which - (int)INTRINSIC_COUNT : -1;
}

/**
 * Writes a number of at least two digits, with zeros in front.
 *
 * @param pp      the preprocessor
 * @param n       the number
 * @param digits  how many digits at least
 */
static void put_digits(preprocessor_t *pp, uint32_t n, uint32_t digits) {
    char     text[10];
    uint32_t count = 0;
    do {
        text[count++] = (char)('0' + n % 10);
        n /= 10;
    } while (n > 0 || count < digits);
    while (count > 0) {
        pp_put_char(pp, text[--count]);
    }
}

/**
 * Writes the date or the time, from the clock, as fbc does: "mm-dd-yyyy",
 * "yyyy-mm-dd" or "hh:mm:ss", in quotes.
 *
 * @param pp    the preprocessor
 * @param kind  which
 */
static void put_clock(preprocessor_t *pp, value_kind_t kind) {
    kernal_clock_t now = { .year = 1980, .month = 1, .day = 1 };
    if (pp->io) {
        pp->io->clock(pp->io, &now);
    }
    pp_put_char(pp, '"');
    if (kind == VALUE_DATE) {
        put_digits(pp, now.month, 2);
        pp_put_char(pp, '-');
        put_digits(pp, now.day, 2);
        pp_put_char(pp, '-');
        put_digits(pp, now.year, 4);
    } else if (kind == VALUE_DATE_ISO) {
        put_digits(pp, now.year, 4);
        pp_put_char(pp, '-');
        put_digits(pp, now.month, 2);
        pp_put_char(pp, '-');
        put_digits(pp, now.day, 2);
    } else {
        put_digits(pp, now.hour, 2);
        pp_put_char(pp, ':');
        put_digits(pp, now.minute, 2);
        pp_put_char(pp, ':');
        put_digits(pp, now.second, 2);
    }
    pp_put_char(pp, '"');
}

/**
 * Writes the current directory, in quotes.
 *
 * @param pp  the preprocessor
 */
static void put_path(preprocessor_t *pp) {
    char path[KERNAL_NAME_MAX + 1];
    path[0] = '\0';
    if (pp->io && pp->io->getcwd(pp->io, path, sizeof path) < 0) {
        path[0] = '\0';
    }
    uint32_t length = 0;
    while (path[length]) {
        length++;
    }
    pp_put_char(pp, '"');
    pp_put(pp, path, length);
    pp_put_char(pp, '"');
}

/**
 * Writes the file's name, as the program names it: in quotes or not.
 *
 * @param pp      the preprocessor
 * @param quoted  true for in quotes
 */
static void put_file(preprocessor_t *pp, bool quoted) {
    uint32_t length = 0;
    while (pp->source->name[length]) {
        length++;
    }
    if (quoted) {
        pp_put_char(pp, '"');
    }
    pp_put(pp, pp->source->name, length);
    if (quoted) {
        pp_put_char(pp, '"');
    }
}

/**
 * Writes what one of FreeBASIC's own macros stands for.
 *
 * @param pp     the preprocessor
 * @param which  its place among them (pp_intrinsic)
 * @return       false if it stays as it is, for the parser
 */
bool pp_put_intrinsic(preprocessor_t *pp, int which) {
    value_kind_t kind   = intrinsics[which].kind;
    const char  *value  = intrinsics[which].value;
    uint32_t     length = 0;
    while (value[length]) {
        length++;
    }

    switch (kind) {
    case VALUE_PARSER:
        return false;
    case VALUE_LINE:
        pp_put_number(pp, BASIC_LINE_NUMBER(pp->line));
        break;
    case VALUE_FILE:
    case VALUE_FILE_NQ:
        put_file(pp, kind == VALUE_FILE);
        break;
    case VALUE_DATE:
    case VALUE_DATE_ISO:
    case VALUE_TIME:
        put_clock(pp, kind);
        break;
    case VALUE_PATH:
        put_path(pp);
        break;
    case VALUE_STRING:
        pp_put_char(pp, '"');
        pp_put(pp, value, length);
        pp_put_char(pp, '"');
        break;
    default:
        pp_put(pp, value, length);
        break;
    }
    return true;
}

/* FreeBASIC's macros with parameters that are ordinary macros, their
 * text as fbc 1.10.1 defines them for a 64-bit program (rtl-macro.bas):
 * ASSERT and ASSERTWARN stand for nothing, as without -g or -eassert;
 * VA_ARG and VA_NEXT may not be used (gcc). */
static const struct {
    const char *name;
    const char *params;
    const char *body;
    bool        unsupported;
} builtins[] = {
    { "RGB",                "R, G, B",
     "culng((culng(cubyte(R)) shl 16) or (culng(cubyte(G)) shl 8) or culng(cubyte(B)) or "
      "(&hFF000000ul))",                                                                                  false },
    { "RGBA",               "R, G, B, A",
     "culng((culng(cubyte(R)) shl 16) or (culng(cubyte(G)) shl 8) or culng(cubyte(B)) or "
      "(culng(cubyte(A)) shl 24))",                                                                       false },
    { "__FB_MIN_VERSION__", "MAJOR, MINOR, PATCH_LEVEL",
     "((__FB_VER_MAJOR__ > (MAJOR)) or ((__FB_VER_MAJOR__ = (MAJOR)) and ((__FB_VER_MINOR__ > "
      "(MINOR)) or (__FB_VER_MINOR__ = (MINOR) and __FB_VER_PATCH__ >= (PATCH_LEVEL)))))",                false },
    { "LOWORD",             "X",                         "(cuint(X) and &h0000FFFF)",                     false },
    { "HIWORD",             "X",                         "((cuint(X) and &hFFFF0000u) shr 16)",           false },
    { "LOBYTE",             "X",                         "(cuint(X) and &h000000FF)",                     false },
    { "HIBYTE",             "X",                         "((cuint(X) and &h0000FF00) shr 8)",             false },
    { "BIT",                "X, Y",                      "(((X) and (cast(typeof(X), 1) shl (Y))) <> 0)", false },
    { "BITSET",             "X, Y",                      "((X) or (cast(typeof(X), 1) shl (Y)))",         false },
    { "BITRESET",           "X, Y",                      "((X) and not (cast(typeof(X), 1) shl (Y)))",    false },
    { "OFFSETOF",           "T, F",                      "cint( @cast( T ptr, 0 )->F )",                  false },
    { "ASSERT",             "E",                         "",                                              false },
    { "ASSERTWARN",         "E",                         "",                                              false },
    { "VA_ARG",             "A, T",                      "peek(T,A)",                                     true  },
    { "VA_NEXT",            "A, T",
     "(cptr(T ptr, cptr(byte ptr, A) + (sizeof(T) + sizeof(any ptr)-1 and -sizeof(any ptr)) ) )",         true  },
};

/**
 * The length of a text that ends in a 0 character.
 *
 * @param text  the text
 * @return      its length
 */
static uint32_t text_length(const char *text) {
    uint32_t n = 0;
    while (text[n]) {
        n++;
    }
    return n;
}

/**
 * Defines FreeBASIC's macros with parameters that are ordinary macros
 * (RGB, LOBYTE and the others), as a program starts: they may be taken
 * away (#UNDEF), but never defined again.
 *
 * @param pp  the preprocessor
 */
void pp_define_builtins(preprocessor_t *pp) {
    for (uint32_t i = 0; i < sizeof builtins / sizeof builtins[0]; i++) {
        pp_macro_t m = {
            .name          = builtins[i].name,
            .length        = text_length(builtins[i].name),
            .params        = builtins[i].params,
            .params_length = text_length(builtins[i].params),
            .body          = builtins[i].body,
            .body_length   = text_length(builtins[i].body),
            .builtin       = true,
            .unsupported   = builtins[i].unsupported,
        };
        pp_define(pp, &m, 0);
    }
}
