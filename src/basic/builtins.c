/*
 * The built-ins' signatures (builtins.h).
 */
#include "basic/builtins.h"

#define D TYPE_DOUBLE
#define S TYPE_STRING
#define N TYPE_NONE

static const builtin_t builtins[] = {
    /* Functions on numbers. */
    { TOK_ABS,          D, 1, 1,  "D",                                0                      },
    { TOK_ACOS,         D, 1, 1,  "D",                                0                      },
    { TOK_ASIN,         D, 1, 1,  "D",                                0                      },
    { TOK_ATN,          D, 1, 1,  "D",                                0                      },
    { TOK_COS,          D, 1, 1,  "D",                                0                      },
    { TOK_EXP,          D, 1, 1,  "D",                                0                      },
    { TOK_FIX,          D, 1, 1,  "D",                                0                      },
    { TOK_FRAC,         D, 1, 1,  "D",                                0                      },
    { TOK_INT,          D, 1, 1,  "D",                                0                      },
    { TOK_LOG,          D, 1, 1,  "D",                                0                      },
    { TOK_RND,          D, 0, 1,  "D",                                0                      },
    { TOK_SGN,          D, 1, 1,  "D",                                0                      },
    { TOK_SIN,          D, 1, 1,  "D",                                0                      },
    { TOK_SQR,          D, 1, 1,  "D",                                0                      },
    { TOK_TAN,          D, 1, 1,  "D",                                0                      },

    /* Functions on strings, and conversions. */
    { TOK_ASC,          D, 1, 2,  "SD",                               0                      },
    { TOK_BIN,          S, 1, 2,  "DD",                               0                      },
    { TOK_CHR,          S, 1, 32, "DDDDDDDDDDDDDDDDDDDDDDDDDDDDDDDD", 0                      },
    { TOK_HEX,          S, 1, 2,  "DD",                               0                      },
    { TOK_INSTR,        D, 2, 3,  "DSS",                              BUILTIN_OPTIONAL_FIRST },
    { TOK_INSTRREV,     D, 2, 3,  "SSD",                              0                      },
    { TOK_LCASE,        S, 1, 1,  "S",                                0                      },
    { TOK_LEFT,         S, 2, 2,  "SD",                               0                      },
    { TOK_LEN,          D, 1, 1,  "S",                                0                      },
    { TOK_LTRIM,        S, 1, 1,  "S",                                0                      },
    { TOK_MID,          S, 2, 3,  "SDD",                              0                      },
    { TOK_OCT,          S, 1, 2,  "DD",                               0                      },
    { TOK_RIGHT,        S, 2, 2,  "SD",                               0                      },
    { TOK_RTRIM,        S, 1, 1,  "S",                                0                      },
    { TOK_SPACE,        S, 1, 1,  "D",                                0                      },
    { TOK_STR,          S, 1, 1,  "X",                                0                      },
    { TOK_STRING,       S, 2, 2,  "DX",                               0                      },
    { TOK_TRIM,         S, 1, 1,  "S",                                0                      },
    { TOK_UCASE,        S, 1, 1,  "S",                                0                      },
    { TOK_VAL,          D, 1, 1,  "S",                                0                      },
    { TOK_VALINT,       D, 1, 1,  "S",                                0                      },
    { TOK_VALLNG,       D, 1, 1,  "S",                                0                      },
    { TOK_VALUINT,      D, 1, 1,  "S",                                0                      },
    { TOK_VALULNG,      D, 1, 1,  "S",                                0                      },

    /* Arrays, the screen, memory, the keyboard, time. */
    { TOK_LBOUND,       D, 1, 2,  "AD",                               0                      },
    { TOK_UBOUND,       D, 1, 2,  "AD",                               0                      },
    { TOK_CSRLIN,       D, 0, 0,  "",                                 0                      },
    { TOK_POS,          D, 0, 1,  "D",                                0                      },
    { TOK_POINT,        D, 1, 3,  "DDI",                              0                      },
    { TOK_SCREEN,       D, 0, 3,  "DDD",                              0                      },
    { TOK_PMAP,         D, 2, 2,  "DD",                               0                      },
    { TOK_PEEK,         D, 1, 1,  "D",                                0                      },
    { TOK_PEEK32,       D, 1, 1,  "D",                                0                      },
    { TOK_FRE,          D, 0, 1,  "D",                                0                      },
    { TOK_ALLOCATE,     D, 1, 1,  "D",                                0                      },
    { TOK_CALLOCATE,    D, 1, 2,  "DD",                               0                      },
    { TOK_REALLOCATE,   D, 2, 2,  "DD",                               0                      },
    { TOK_CLEAR,        D, 3, 3,  "RdD",                              BUILTIN_OMIT           },
    { TOK_INKEY,        S, 0, 0,  "",                                 0                      },
    { TOK_TIME,         S, 0, 0,  "",                                 0                      },
    { TOK_DATE,         S, 0, 0,  "",                                 0                      },
    { TOK_LOCATE,       D, 0, 5,  "DDDDD",                            BUILTIN_OMIT           },
    { TOK_TIMER,        D, 0, 0,  "",                                 0                      },
    { TOK_ERR,          D, 0, 0,  "",                                 0                      },
    { TOK_ERL,          D, 0, 0,  "",                                 0                      },
    { TOK_LOC,          D, 1, 1,  "D",                                0                      },
    { TOK_SEEK,         D, 1, 1,  "D",                                0                      },
    { TOK_ERFN,         D, 0, 0,  "",                                 0                      },
    { TOK_ERMN,         D, 0, 0,  "",                                 0                      },
    { TOK_SCREENPTR,    D, 0, 0,  "",                                 0                      },
    { TOK_SCREENLIST,   D, 0, 1,  "D",                                0                      },
    { TOK_SCREENSET,    D, 0, 2,  "dd",                               BUILTIN_OMIT           },
    { TOK_SCREENCOPY,   D, 0, 2,  "dd",                               BUILTIN_OMIT           },
    { TOK_FLIP,         D, 0, 2,  "dd",                               BUILTIN_OMIT           },
    { TOK_PCOPY,        D, 0, 2,  "dd",                               BUILTIN_OMIT           },
    { TOK_SCREENSYNC,   D, 0, 0,  "",                                 0                      },
    { TOK_INP,          D, 1, 1,  "D",                                0                      },
    { TOK_MULTIKEY,     D, 1, 1,  "D",                                0                      },
    { TOK_GETMOUSE,     D, 2, 5,  "VVvvv",                            BUILTIN_OMIT           },
    { TOK_SETMOUSE,     D, 0, 4,  "dddd",                             BUILTIN_OMIT           },
    { TOK_OUT,          D, 2, 2,  "DD",                               0                      },
    { TOK_WAIT,         D, 2, 3,  "DDd",                              BUILTIN_OMIT           },
    { TOK_IMAGECREATE,  D, 2, 4,  "DDdd",                             BUILTIN_OMIT           },
    { TOK_IMAGEINFO,    D, 1, 7,  "DVVVVVV",                          BUILTIN_OMIT           },

    /* Files and drives. */
    { TOK_CURDIR,       S, 0, 0,  "",                                 0                      },
    { TOK_COMMAND,      S, 0, 1,  "D",                                0                      },
    { TOK_DEVICE,       D, 0, 0,  "",                                 0                      },
    { TOK_PLAYING,      D, 0, 1,  "D",                                0                      },
    { TOK_PLAYFILE,     D, 1, 1,  "S",                                0                      },
    { TOK_DIR,          S, 0, 3,  "SdO",                              BUILTIN_OMIT           },
    { TOK_EOF,          D, 1, 1,  "D",                                0                      },
    { TOK_FILEEXISTS,   D, 1, 1,  "Z",                                0                      },
    { TOK_FILEATTR,     D, 1, 2,  "DD",                               BUILTIN_OMIT           },
    { TOK_FILEDATETIME, D, 1, 1,  "Z",                                0                      },
    { TOK_FILEFLUSH,    D, 0, 2,  "DD",                               BUILTIN_OMIT           },
    { TOK_FILELEN,      D, 1, 1,  "Z",                                0                      },
    { TOK_FILESETEOF,   D, 1, 1,  "D",                                0                      },
    { TOK_FREEFILE,     D, 0, 0,  "",                                 0                      },
    { TOK_LOF,          D, 1, 1,  "D",                                0                      },
    { TOK_KILL,         D, 1, 1,  "S",                                0                      },
    { TOK_NAME,         D, 2, 2,  "SS",                               0                      },
    { TOK_MKDIR,        D, 1, 1,  "S",                                0                      },
    { TOK_RMDIR,        D, 1, 1,  "S",                                0                      },
    { TOK_FILECOPY,     D, 2, 2,  "ZZ",                               0                      },

    /* datetime.bi's, once declared. */
    { TOK_DATESERIAL,   D, 3, 3,  "DDD",                              0                      },
    { TOK_DATEVALUE,    D, 1, 1,  "S",                                0                      },
    { TOK_ISDATE,       D, 1, 1,  "S",                                0                      },
    { TOK_YEAR,         D, 1, 1,  "D",                                0                      },
    { TOK_MONTH,        D, 1, 1,  "D",                                0                      },
    { TOK_DAY,          D, 1, 1,  "D",                                0                      },
    { TOK_WEEKDAY,      D, 1, 2,  "Dd",                               BUILTIN_OMIT           },
    { TOK_TIMESERIAL,   D, 3, 3,  "DDD",                              0                      },
    { TOK_TIMEVALUE,    D, 1, 1,  "S",                                0                      },
    { TOK_HOUR,         D, 1, 1,  "D",                                0                      },
    { TOK_MINUTE,       D, 1, 1,  "D",                                0                      },
    { TOK_SECOND,       D, 1, 1,  "D",                                0                      },
    { TOK_NOW,          D, 0, 0,  "",                                 0                      },
    { TOK_DATEADD,      D, 3, 3,  "SDD",                              0                      },
    { TOK_DATEPART,     D, 2, 4,  "SDdd",                             BUILTIN_OMIT           },
    { TOK_DATEDIFF,     D, 3, 5,  "SDDdd",                            BUILTIN_OMIT           },
    { TOK_MONTHNAME,    S, 1, 2,  "Dd",                               BUILTIN_OMIT           },
    { TOK_WEEKDAYNAME,  S, 1, 3,  "Ddd",                              BUILTIN_OMIT           },
    { TOK_FORMAT,       S, 1, 2,  "Ds",                               BUILTIN_OMIT           },
};

/* The command statements (datetime.bi's functions as statements, their
 * value let go, at the end). DIR is both: the statement lists a directory,
 * the function gives one name at a time. KILL, NAME, MKDIR, RMDIR and
 * FILECOPY are both too: the statement stops the program if it fails, the
 * function gives the error's number. STOP and SYSTEM end the program,
 * as END does: in fbc they are run-time SUBs that take its exit code.
 * file.bi's other functions as
 * statements are called, their value let go (AST_DISCARD), as are the
 * pages' and ports' (SCREENSET, FLIP, OUT and the others); LOCATE's
 * function gives where the cursor went. */
static const builtin_t commands[] = {
    { TOK_BEEP,         N, 0, 0, "",        0            },
    { TOK_BORDER,       N, 1, 1, "D",       0            },
    { TOK_CHDIR,        N, 1, 1, "S",       0            },
    { TOK_CLR,          N, 0, 0, "",        0            },
    { TOK_CLS,          N, 0, 1, "D",       0            },
    { TOK_DEALLOCATE,   N, 1, 1, "D",       0            },
    { TOK_COLOR,        N, 1, 2, "DD",      BUILTIN_OMIT },
    { TOK_DIR,          N, 0, 1, "S",       0            },
    { TOK_DEVICE,       N, 0, 1, "D",       0            },
    { TOK_INSTRUMENT,   N, 2, 2, "DX",      0            },
    { TOK_PLAY,         N, 1, 2, "XS",      0            },
    { TOK_PLAYFILE,     N, 1, 1, "S",       0            },
    { TOK_SILENCE,      N, 0, 0, "",        0            },
    { TOK_SOUND,        N, 2, 2, "DD",      0            },
    { TOK_FILECOPY,     N, 2, 2, "ZZ",      0            },
    { TOK_DATESERIAL,   N, 3, 3, "DDD",     0            },
    { TOK_DATEVALUE,    N, 1, 1, "S",       0            },
    { TOK_ISDATE,       N, 1, 1, "S",       0            },
    { TOK_YEAR,         N, 1, 1, "D",       0            },
    { TOK_MONTH,        N, 1, 1, "D",       0            },
    { TOK_DAY,          N, 1, 1, "D",       0            },
    { TOK_WEEKDAY,      N, 1, 2, "Dd",      BUILTIN_OMIT },
    { TOK_TIMESERIAL,   N, 3, 3, "DDD",     0            },
    { TOK_TIMEVALUE,    N, 1, 1, "S",       0            },
    { TOK_HOUR,         N, 1, 1, "D",       0            },
    { TOK_MINUTE,       N, 1, 1, "D",       0            },
    { TOK_SECOND,       N, 1, 1, "D",       0            },
    { TOK_NOW,          N, 0, 0, "",        0            },
    { TOK_DATEADD,      N, 3, 3, "SDD",     0            },
    { TOK_DATEPART,     N, 2, 4, "SDdd",    BUILTIN_OMIT },
    { TOK_DATEDIFF,     N, 3, 5, "SDDdd",   BUILTIN_OMIT },
    { TOK_MONTHNAME,    N, 1, 2, "Dd",      BUILTIN_OMIT },
    { TOK_WEEKDAYNAME,  N, 1, 3, "Ddd",     BUILTIN_OMIT },
    { TOK_FORMAT,       N, 1, 2, "Ds",      BUILTIN_OMIT },
    { TOK_FILEEXISTS,   N, 1, 1, "Z",       0            },
    { TOK_FILEATTR,     N, 1, 2, "DD",      BUILTIN_OMIT },
    { TOK_FILEDATETIME, N, 1, 1, "Z",       0            },
    { TOK_FILEFLUSH,    N, 0, 2, "DD",      BUILTIN_OMIT },
    { TOK_FILELEN,      N, 1, 1, "Z",       0            },
    { TOK_FLIP,         N, 0, 2, "dd",      BUILTIN_OMIT },
    { TOK_FILESETEOF,   N, 1, 1, "D",       0            },
    { TOK_HELP,         N, 0, 0, "",        0            },
    { TOK_IMAGEDESTROY, N, 1, 1, "D",       0            },
    { TOK_IMAGEINFO,    N, 1, 7, "DVVVVVV", BUILTIN_OMIT },
    { TOK_KILL,         N, 1, 1, "S",       0            },
    { TOK_LOAD,         N, 1, 2, "Sd",      BUILTIN_OMIT },
    { TOK_LOCATE,       N, 0, 5, "DDDDD",   BUILTIN_OMIT },
    { TOK_MKDIR,        N, 1, 1, "S",       0            },
    { TOK_MULTIKEY,     N, 1, 1, "D",       0            },
    { TOK_GETMOUSE,     N, 2, 5, "VVvvv",   BUILTIN_OMIT },
    { TOK_SETMOUSE,     N, 0, 4, "dddd",    BUILTIN_OMIT },
    { TOK_NAME,         N, 2, 2, "SS",      0            },
    { TOK_NEW,          N, 0, 0, "",        0            },
    { TOK_OUT,          N, 2, 2, "DD",      0            },
    { TOK_PALETTE,      N, 0, 4, "DDDD",    0            },
    { TOK_PCOPY,        N, 0, 2, "dd",      BUILTIN_OMIT },
    { TOK_POKE,         N, 2, 2, "DD",      0            },
    { TOK_POKE32,       N, 2, 2, "DD",      0            },
    { TOK_RANDOMIZE,    N, 0, 2, "DD",      BUILTIN_OMIT },
    { TOK_RMDIR,        N, 1, 1, "S",       0            },
    { TOK_RUN,          N, 0, 0, "",        0            },
    { TOK_SCREEN,       N, 1, 5, "Ddddd",   BUILTIN_OMIT },
    { TOK_SCREENCOPY,   N, 0, 2, "dd",      BUILTIN_OMIT },
    { TOK_SCREENINFO,   N, 0, 7, "VVVVVVT", BUILTIN_OMIT },
    { TOK_SCREENLOCK,   N, 0, 0, "",        0            },
    { TOK_SCREENRES,    N, 2, 6, "DDdddd",  BUILTIN_OMIT },
    { TOK_SCREENSET,    N, 0, 2, "dd",      BUILTIN_OMIT },
    { TOK_SCREENSYNC,   N, 0, 0, "",        0            },
    { TOK_SCREENUNLOCK, N, 0, 0, "",        0            },
    { TOK_SLEEP,        N, 0, 2, "DD",      0            },
    { TOK_STOP,         N, 0, 1, "D",       0            },
    { TOK_SYSTEM,       N, 0, 1, "D",       0            },
    { TOK_WAIT,         N, 2, 3, "DDd",     BUILTIN_OMIT },
};

/**
 * Finds a keyword in a table.
 *
 * @param table    the table
 * @param count    how many entries it has
 * @param keyword  the keyword
 * @return         its entry, or NULL
 */
static const builtin_t *find(const builtin_t *table, size_t count, token_type_t keyword) {
    for (size_t i = 0; i < count; i++) {
        if (table[i].keyword == keyword) {
            return &table[i];
        }
    }
    return NULL;
}

/**
 * Finds a built-in function's signature.
 *
 * @param keyword  the function's keyword, such as TOK_LEFT
 * @return         its signature, or NULL if it is no function
 */
const builtin_t *builtin_function(token_type_t keyword) {
    return find(builtins, sizeof builtins / sizeof builtins[0], keyword);
}

/**
 * Finds a command statement's signature.
 *
 * @param keyword  the statement's keyword, such as TOK_COLOR
 * @return         its signature, or NULL if it is no command
 */
const builtin_t *builtin_command(token_type_t keyword) {
    return find(commands, sizeof commands / sizeof commands[0], keyword);
}
