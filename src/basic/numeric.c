/*
 * FreeBASIC's numeric types (numeric.h), as 64-bit fbc has them
 * (symb-data.bas, ast-node-bop.bas, ast-node-uop.bas).
 */
#include "basic/numeric.h"
#include "basic/interpreter/number.h"

/**
 * A numeric type's rank, as fbc orders them for an operator's result
 * (symb-data.bas, typeGetIntRank): the unsigned type above the signed one
 * of a size, LONGINT below INTEGER; SINGLE and DOUBLE above them all.
 *
 * @param type  the type's keyword; TOK_NONE is DOUBLE
 * @return      its rank, 0 for BOOLEAN, 1 for BYTE up to 12 for DOUBLE
 */
static int rank(token_type_t type) {
    switch (type) {
    case TOK_BOOLEAN:
        return 0;
    case TOK_BYTE:
        return 1;
    case TOK_UBYTE:
        return 2;
    case TOK_SHORT:
        return 3;
    case TOK_USHORT:
        return 4;
    case TOK_LONG:
        return 5;
    case TOK_ULONG:
        return 6;
    case TOK_LONGINT:
        return 7;
    case TOK_INTEGER:
        return 8;
    case TOK_ULONGINT:
        return 9;
    case TOK_UINTEGER:
        return 10;
    case TOK_SINGLE:
        return 11;
    default:
        return 12; /* DOUBLE */
    }
}

/**
 * Whether a type is a whole-number type: INTEGER and the others, and
 * BOOLEAN, which holds -1 for true and 0 for false, as FreeBASIC converts
 * it to a number.
 *
 * @param type  the type's keyword
 * @return      true for BOOLEAN and BYTE up to UINTEGER
 */
bool numeric_whole(token_type_t type) {
    return rank(type) <= rank(TOK_UINTEGER);
}

/**
 * Whether a type is an unsigned whole-number type.
 *
 * @param type  the type's keyword
 * @return      true for UBYTE, USHORT, ULONG, ULONGINT and UINTEGER
 */
bool numeric_unsigned(token_type_t type) {
    switch (type) {
    case TOK_UBYTE:
    case TOK_USHORT:
    case TOK_ULONG:
    case TOK_ULONGINT:
    case TOK_UINTEGER:
        return true;
    default:
        return false;
    }
}

/**
 * How many bits a whole-number type holds; a BOOLEAN takes a byte, as
 * HEX and the others show it (HEX(TRUE) is FF).
 *
 * @param type  the type's keyword
 * @return      8, 16, 32 or 64
 */
uint32_t numeric_bits(token_type_t type) {
    int r = rank(type);
    return r <= 2 ? 8 : r <= 4 ? 16 : r <= 6 ? 32 : 64;
}

/**
 * The type an operand is made before an operator works on it: a whole
 * number below INTEGER becomes an INTEGER, a ULONGINT a UINTEGER, as fbc
 * does (astNewBOP).
 *
 * @param type  the operand's type
 * @return      INTEGER, UINTEGER, SINGLE or DOUBLE
 */
token_type_t numeric_promoted(token_type_t type) {
    int r = rank(type);
    if (r < rank(TOK_INTEGER)) {
        return TOK_INTEGER;
    }
    if (r == rank(TOK_ULONGINT)) {
        return TOK_UINTEGER;
    }
    return r == rank(TOK_SINGLE) ? TOK_SINGLE : r == rank(TOK_DOUBLE) ? TOK_DOUBLE : type;
}

/**
 * Of two types, the one an operator converts both operands to (symb-data.bas,
 * typeMax): the higher ranked.
 *
 * @param a  the one type, promoted
 * @param b  the other
 * @return   the higher ranked
 */
static token_type_t higher(token_type_t a, token_type_t b) {
    return rank(a) >= rank(b) ? a : b;
}

/**
 * Whether an operator works on whole numbers only: AND and the other
 * bitwise operators, "\", MOD and the shifts.
 *
 * @param op  the operator's token
 * @return    true for those
 */
static bool whole_operator(token_type_t op) {
    switch (op) {
    case TOK_AND:
    case TOK_OR:
    case TOK_XOR:
    case TOK_EQV:
    case TOK_IMP:
    case TOK_BACKSLASH:
    case TOK_MOD:
    case TOK_SHL:
    case TOK_SHR:
        return true;
    default:
        return false;
    }
}

/**
 * Of two types, the one IIF gives its values (ast-node-iif.bas,
 * hCheckTypes, and typeMax): the higher ranked, without promoting them.
 *
 * @param a  the one type
 * @param b  the other
 * @return   the higher ranked
 */
token_type_t numeric_higher(token_type_t a, token_type_t b) {
    return higher(a, b);
}

/**
 * The type an operator converts both its operands to: "/" and "^" work on
 * floating-point numbers (a DOUBLE for a whole number), AND and the other
 * whole-number operators on whole numbers (an INTEGER for a DOUBLE, a
 * UINTEGER next to one), the rest on the higher of the two.
 *
 * @param op  the operator's token
 * @param a   the left operand's type
 * @param b   the right operand's
 * @return    the type
 */
token_type_t numeric_operands(token_type_t op, token_type_t a, token_type_t b) {
    a = numeric_promoted(a);
    b = numeric_promoted(b);
    if (op == TOK_SLASH || op == TOK_CARET) {
        a = numeric_whole(a) ? TOK_DOUBLE : a;
        b = numeric_whole(b) ? TOK_DOUBLE : b;
    } else if (whole_operator(op)) {
        a = numeric_whole(a) ? a : b == TOK_UINTEGER ? TOK_UINTEGER : TOK_INTEGER;
        b = numeric_whole(b) ? b : a;
    }
    return higher(a, b);
}

/**
 * Whether an operator takes a BOOLEAN: the bitwise ones, "=", "<>",
 * ANDALSO and ORELSE; fbc allows no other (astNewBOP).
 *
 * @param op  the operator's token
 * @return    true for those
 */
bool numeric_boolean_operator(token_type_t op) {
    switch (op) {
    case TOK_AND:
    case TOK_OR:
    case TOK_XOR:
    case TOK_EQV:
    case TOK_IMP:
    case TOK_EQUAL:
    case TOK_UNEQUAL:
    case TOK_ANDALSO:
    case TOK_ORELSE:
        return true;
    default:
        return false;
    }
}

/**
 * The type of an operator's value: a BOOLEAN for one on two BOOLEANs; an
 * INTEGER (-1 or 0) for a comparison, ANDALSO and ORELSE; else the type
 * it works on (numeric_operands), a BOOLEAN next to a number taken as an
 * INTEGER.
 *
 * @param op  the operator's token
 * @param a   the left operand's type
 * @param b   the right operand's
 * @return    the type
 */
token_type_t numeric_binary(token_type_t op, token_type_t a, token_type_t b) {
    if (a == TOK_BOOLEAN && b == TOK_BOOLEAN && numeric_boolean_operator(op)) {
        return TOK_BOOLEAN;
    }
    switch (op) {
    case TOK_EQUAL:
    case TOK_UNEQUAL:
    case TOK_LESS:
    case TOK_GREATER:
    case TOK_LESS_EQUAL:
    case TOK_GREATER_EQUAL:
    case TOK_ANDALSO:
    case TOK_ORELSE:
        return TOK_INTEGER;
    default:
        return numeric_operands(op, a, b);
    }
}

/**
 * The type of a unary operator's value (ast-node-uop.bas, astNewUOP): its
 * operand's, promoted; NOT of a floating-point number is an INTEGER, NOT
 * of a BOOLEAN a BOOLEAN, and minus makes an unsigned number signed. A
 * plus changes nothing.
 *
 * @param op    TOK_MINUS, TOK_NOT or TOK_PLUS
 * @param type  the operand's type
 * @return      the type
 */
token_type_t numeric_unary(token_type_t op, token_type_t type) {
    if (op == TOK_PLUS) {
        return type == TOK_NONE ? TOK_DOUBLE : type;
    }
    if (op == TOK_NOT && type == TOK_BOOLEAN) {
        return TOK_BOOLEAN;
    }
    token_type_t t = numeric_promoted(type);
    if (op == TOK_NOT && !numeric_whole(t)) {
        return TOK_INTEGER;
    }
    return op == TOK_MINUS && t == TOK_UINTEGER ? TOK_INTEGER : t;
}

/**
 * The whole number type of INTEGER<bits> or UINTEGER<bits>, as fbc's
 * hIntegerTypeFromBitSize gives it: 8, 16, 32 or 64 bits, the size
 * rounded to a whole number first (cConstIntExpr).
 *
 * @param bits         the size in bits
 * @param is_unsigned  true for UINTEGER<bits>
 * @return             BYTE, SHORT, LONG or LONGINT, or its unsigned
 *                     type; TOK_NONE for any other size
 */
token_type_t numeric_sized(double bits, bool is_unsigned) {
    static const token_type_t types[] = { TOK_BYTE, TOK_SHORT, TOK_LONG, TOK_LONGINT };
    double                    whole   = number_round(bits);
    for (uint32_t i = 0; i < 4; i++) {
        if (whole == (double)(8u << i)) {
            return numeric_signedness(types[i], is_unsigned);
        }
    }
    return TOK_NONE;
}

/**
 * The type of a numeric built-in function's value, as fbc declares it:
 * ABS, INT, FIX and FRAC keep a whole number whole (promoted), SGN of one
 * is an INTEGER (overload.c tells when a LONG); PEEK gives a UBYTE, RGB,
 * POINT and ASC a ULONG, PMAP a SINGLE, VALINT a LONG, and the others an
 * INTEGER or a DOUBLE.
 *
 * @param function  the function's keyword
 * @param arg       its first argument's type, if a number
 * @return          the type
 */
token_type_t numeric_builtin(token_type_t function, token_type_t arg) {
    switch (function) {
    case TOK_ABS:
    case TOK_INT:
    case TOK_FIX:
    case TOK_FRAC:
        return numeric_promoted(arg);
    case TOK_SGN:
        return numeric_whole(arg) ? TOK_INTEGER : numeric_promoted(arg);
    case TOK_SIN:
    case TOK_COS:
    case TOK_TAN:
    case TOK_ATN:
    case TOK_ASIN:
    case TOK_ACOS:
    case TOK_SQR:
    case TOK_LOG:
    case TOK_EXP:
        return arg == TOK_SINGLE ? TOK_SINGLE : TOK_DOUBLE;
    case TOK_PEEK:
        return TOK_UBYTE;
    case TOK_PMAP:
        return TOK_SINGLE;
    case TOK_POINT:
    case TOK_PEEK32:
    case TOK_SCREEN:
        return TOK_ULONG;
    case TOK_FRE:
    case TOK_ALLOCATE:
    case TOK_CALLOCATE:
    case TOK_REALLOCATE:
    case TOK_CLEAR:
    case TOK_ERFN:
    case TOK_ERMN:
    case TOK_SCREENPTR:
    case TOK_IMAGECREATE:
        return TOK_UINTEGER;
    case TOK_LOF:
    case TOK_LOC:
    case TOK_SEEK:
    case TOK_VALLNG:
    case TOK_FILELEN:
    case TOK_DATEDIFF:
        return TOK_LONGINT;
    case TOK_VALULNG:
        return TOK_ULONGINT;
    case TOK_VALUINT:
    case TOK_ASC:
        return TOK_ULONG;
    case TOK_VALINT:
    case TOK_IMAGEINFO:
    case TOK_SCREENLIST:
    case TOK_SCREENSET:
    case TOK_SCREENCOPY:
    case TOK_FLIP:
    case TOK_PCOPY:
    case TOK_SCREENSYNC:
    case TOK_INP:
    case TOK_MULTIKEY:
    case TOK_GETMOUSE:
    case TOK_SETMOUSE:
    case TOK_OUT:
    case TOK_WAIT:
        return TOK_LONG;
    case TOK_FILEATTR:
    case TOK_LEN:
    case TOK_PLAYING:
    case TOK_INSTR:
    case TOK_INSTRREV:
    case TOK_LBOUND:
    case TOK_UBOUND:
        return TOK_INTEGER;
    case TOK_CSRLIN:
    case TOK_POS:
    case TOK_ERR:
    case TOK_ERL:
    case TOK_FREEFILE:
    case TOK_EOF:
    case TOK_FILEEXISTS:
    case TOK_KILL:
    case TOK_NAME:
    case TOK_MKDIR:
    case TOK_RMDIR:
    case TOK_FILECOPY:
    case TOK_PLAYFILE:
    case TOK_FILEFLUSH:
    case TOK_FILESETEOF:
    case TOK_LOCATE:
    case TOK_DATESERIAL:
    case TOK_DATEVALUE:
    case TOK_ISDATE:
    case TOK_YEAR:
    case TOK_MONTH:
    case TOK_DAY:
    case TOK_WEEKDAY:
    case TOK_HOUR:
    case TOK_MINUTE:
    case TOK_SECOND:
    case TOK_DATEPART:
        return TOK_LONG;
    default:
        return TOK_DOUBLE; /* RND, TIMER, VAL, SIN and the others */
    }
}

/**
 * Keeps the bits of a whole number that a type holds, as C's conversion
 * does: sign-extended for a signed type, zero-extended for another. A
 * BOOLEAN is true (-1) for any number but 0.
 *
 * @param x     the number's 64 bits
 * @param type  the whole-number type
 * @return      the number as the type holds it
 */
int64_t numeric_wrap(int64_t x, token_type_t type) {
    if (type == TOK_BOOLEAN) {
        return x != 0 ? -1 : 0;
    }
    uint32_t bits = numeric_bits(type);
    if (bits == 64) {
        return x;
    }
    uint64_t mask = (1ULL << bits) - 1;
    uint64_t u    = (uint64_t)x & mask;
    if (!numeric_unsigned(type) && (u >> (bits - 1))) {
        u |= ~mask;
    }
    return (int64_t)u;
}

/**
 * A whole number as a double.
 *
 * @param x     the number's 64 bits
 * @param type  its type
 * @return      its value; past 2^53 rounded
 */
double numeric_whole_double(int64_t x, token_type_t type) {
    return numeric_unsigned(type) ? (double)(uint64_t)x : (double)x;
}

/**
 * The signed or unsigned whole-number type of a type's size: BYTE for a
 * UBYTE, UINTEGER for an INTEGER; a floating-point type as it is.
 *
 * @param type         the type
 * @param is_unsigned  true for the unsigned one
 * @return             that type
 */
token_type_t numeric_signedness(token_type_t type, bool is_unsigned) {
    static const token_type_t pairs[][2] = {
        { TOK_BYTE,    TOK_UBYTE    },
        { TOK_SHORT,   TOK_USHORT   },
        { TOK_LONG,    TOK_ULONG    },
        { TOK_LONGINT, TOK_ULONGINT },
        { TOK_INTEGER, TOK_UINTEGER },
    };
    for (uint32_t i = 0; i < sizeof pairs / sizeof pairs[0]; i++) {
        if (pairs[i][0] == type || pairs[i][1] == type) {
            return pairs[i][is_unsigned];
        }
    }
    return type;
}

/**
 * Rounds a number to a SINGLE's precision (24 bits), as storing it in a
 * 32-bit float does; too big for one, it is an infinity.
 *
 * @param x  the number
 * @return   the SINGLE's value, as a double
 */
double numeric_single(double x) {
    /* cppcheck-suppress suspiciousFloatingPointCast ; losing precision is the point */
    return (double)(float)x;
}

/**
 * How many bytes a value of a numeric type takes, as LEN gives it for a
 * number (fbc's SIZEOF): 1 for a BOOLEAN or BYTE up to 8 for a DOUBLE.
 *
 * @param type  the type's keyword; TOK_NONE is DOUBLE
 * @return      the size
 */
uint32_t numeric_bytes(token_type_t type) {
    if (type == TOK_SINGLE) {
        return 4;
    }
    return numeric_whole(type) ? numeric_bits(type) / 8 : 8;
}
