/*
 * The built-in functions (docs/basic.md, "Built-in functions" and the
 * tables of the screen, memory, keyboard and files). Their arguments were
 * counted and typed by the semantic analysis (builtins.c).
 */
#include "basic/interpreter/number.h"
#include "basic/interpreter/runtime.h"
#include "shared/keys.h"

/**
 * A built-in's argument.
 *
 * @param node  the BUILTIN
 * @param i     which one, from 0
 * @return      the argument, or NULL if there are fewer
 */
static const ast_node_t *arg(const ast_node_t *node, uint32_t i) {
    const ast_node_t *a = node->a;
    while (a && i--) {
        a = a->next;
    }
    return a;
}

/**
 * An argument that must be there (the semantic analysis made sure).
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @param i     which one, from 0
 * @return      the argument; raises SYNTAX if it is missing
 */
static const ast_node_t *need(interp_t *in, const ast_node_t *node, uint32_t i) {
    const ast_node_t *a = arg(node, i);
    if (!a) {
        interp_raise(in, BASIC_ERR_SYNTAX, node->line);
    }
    return a;
}

/**
 * Works out a function of one number.
 *
 * @param in    the interpreter
 * @param op    the function's keyword
 * @param x     its argument
 * @param line  the program line, for errors
 * @return      the result; raises ILLEGAL FUNCTION CALL for SQR or LOG
 *              of a number they cannot take, OVERFLOW if too big
 */
static double maths(interp_t *in, token_type_t op, double x, uint32_t line) {
    double r;
    switch (op) {
    case TOK_ABS:
        r = x < 0 ? -x : x;
        break;
    case TOK_ATN:
        r = number_atn(x);
        break;
    case TOK_COS:
        r = number_cos(x);
        break;
    case TOK_EXP:
        r = number_exp(x);
        break;
    case TOK_FIX:
        r = number_fix(x);
        break;
    case TOK_INT:
        r = number_floor(x);
        break;
    case TOK_LOG:
        r = number_log(x);
        break;
    case TOK_SGN:
        r = x > 0 ? 1 : x < 0 ? -1 : 0;
        break;
    case TOK_SIN:
        r = number_sin(x);
        break;
    case TOK_SQR:
        r = number_sqrt(x);
        break;
    default:
        r = number_tan(x);
        break;
    }
    return checked(in, r, line);
}

/**
 * Restarts RND's sequence from a seed (RANDOMIZE, RND of a negative
 * number): the same seed gives the same numbers.
 *
 * @param in    the interpreter
 * @param seed  the seed
 */
void random_seed(interp_t *in, double seed) {
    union {
        double   d;
        uint64_t u;
    } bits = { .d = seed };

    /* splitmix64 spreads the seed's bits; xorshift needs a state not 0. */
    uint64_t z = bits.u + 0x9E3779B97F4A7C15ULL;
    z          = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z          = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    z ^= z >> 31;
    in->random = z ? z : 1;
}

/**
 * RND: the next random number from 0 up to 1 (xorshift64*). RND(0) gives
 * the last one again; RND of a negative number restarts from it.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the number
 */
static double rnd(interp_t *in, const ast_node_t *node) {
    double n = node->a ? eval_number(in, node->a) : 1;
    if (n == 0) {
        return in->last_random;
    }
    if (n < 0) {
        random_seed(in, n);
    }

    in->random ^= in->random >> 12;
    in->random ^= in->random << 25;
    in->random ^= in->random >> 27;
    uint64_t r      = in->random * 0x2545F4914F6CDD1DULL;
    in->last_random = (double)(r >> 11) / 9007199254740992.0; /* 53 bits, / 2^53 */
    return in->last_random;
}

/**
 * LEFT, RIGHT and MID: part of a string. Counts outside the string are
 * cut to fit, as in FreeBASIC.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the part, a new string
 */
static basic_string_t *substring(interp_t *in, const ast_node_t *node) {
    basic_string_t *s   = eval_string(in, node->a);
    int64_t         len = string_length(s);
    int64_t         n   = eval_integer(in, need(in, node, 1));

    /* Where the part starts, and how long it is. */
    int64_t from, count;
    if (node->op == TOK_LEFT) {
        from  = 0;
        count = n;
    } else if (node->op == TOK_RIGHT) {
        count = n < len ? n : len;
        from  = len - count;
    } else {
        from  = n - 1;
        count = arg(node, 2) ? eval_integer(in, need(in, node, 2)) : len;
        count = count < 0 ? len : count;
    }
    if (from < 0 || from >= len || count <= 0) {
        count = 0;
    } else if (count > len - from) {
        count = len - from;
    }

    basic_string_t *part = string_new(in->heap, string_text(s) + from, (uint64_t)count, node->line);
    string_release(in->heap, s);
    return part;
}

/**
 * UCASE, LCASE, LTRIM, RTRIM and TRIM: a string changed.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the changed string, a new one
 */
static basic_string_t *transform(interp_t *in, const ast_node_t *node) {
    basic_string_t *s     = eval_string(in, node->a);
    const char     *text  = string_text(s);
    uint32_t        start = 0, end = string_length(s);

    /* The blanks to drop at either end. */
    bool left  = node->op == TOK_LTRIM || node->op == TOK_TRIM;
    bool right = node->op == TOK_RTRIM || node->op == TOK_TRIM;
    while (left && start < end && text[start] == ' ') {
        start++;
    }
    while (right && end > start && text[end - 1] == ' ') {
        end--;
    }

    /* A copy, with the letters changed for UCASE and LCASE. */
    basic_string_t *r = string_new(in->heap, text + start, end - start, node->line);
    for (uint32_t i = 0; r && i < r->length; i++) {
        char c = r->text[i];
        if (node->op == TOK_UCASE && c >= 'a' && c <= 'z') {
            r->text[i] = (char)(c - 32);
        } else if (node->op == TOK_LCASE && c >= 'A' && c <= 'Z') {
            r->text[i] = (char)(c + 32);
        }
    }
    string_release(in->heap, s);
    return r;
}

/**
 * INSTR([start,] s, find): where find first appears in s, from start on.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      its position, from 1; 0 if not found, or find is ""
 */
static double instr(interp_t *in, const ast_node_t *node) {
    bool            three = arg(node, 2) != NULL;
    int64_t         start = three ? eval_integer(in, node->a) : 1;
    basic_string_t *s     = eval_string(in, need(in, node, three ? 1 : 0));
    basic_string_t *find  = eval_string(in, need(in, node, three ? 2 : 1));
    int64_t         ls = string_length(s), lf = string_length(find);
    int64_t         found = 0;

    for (int64_t i = start - 1; start >= 1 && lf > 0 && i + lf <= ls && !found; i++) {
        int64_t j = 0;
        while (j < lf && s->text[i + j] == find->text[j]) {
            j++;
        }
        found = j == lf ? i + 1 : 0;
    }
    string_release(in->heap, s);
    string_release(in->heap, find);
    return (double)found;
}

/**
 * ASC(s [, position]): a character's code.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the code, 0-255; 0 if there is no character there
 */
static double asc(interp_t *in, const ast_node_t *node) {
    basic_string_t *s    = eval_string(in, node->a);
    int64_t         pos  = arg(node, 1) ? eval_integer(in, need(in, node, 1)) : 1;
    double          code = 0;
    if (pos >= 1 && pos <= string_length(s)) {
        code = (uint8_t)s->text[pos - 1];
    }
    string_release(in->heap, s);
    return code;
}

/**
 * A character code for CHR or STRING.
 *
 * @param in    the interpreter
 * @param node  the code's expression
 * @return      the code; raises ILLEGAL FUNCTION CALL outside 0-255
 */
static char char_code(interp_t *in, const ast_node_t *node) {
    int64_t code = eval_integer(in, node);
    if (code < 0 || code > 255) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
    return (char)code;
}

/**
 * CHR, SPACE and STRING: a character, or one repeated.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the string, a new one
 */
static basic_string_t *repeat(interp_t *in, const ast_node_t *node) {
    int64_t count = node->op == TOK_CHR ? 1 : eval_integer(in, node->a);
    char    c     = ' ';
    if (node->op == TOK_CHR) {
        c = char_code(in, node->a);
    } else if (node->op == TOK_STRING && need(in, node, 1)->type == TYPE_STRING) {
        basic_string_t *s = eval_string(in, need(in, node, 1));
        if (!s) {
            interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
        }
        c = s->text[0];
        string_release(in->heap, s);
    } else if (node->op == TOK_STRING) {
        c = char_code(in, need(in, node, 1));
    }

    basic_string_t *r = string_new(in->heap, NULL, count > 0 ? (uint64_t)count : 0, node->line);
    for (int64_t i = 0; i < count; i++) {
        r->text[i] = c;
    }
    return r;
}

/**
 * HEX, OCT and BIN: a whole number in base 16, 8 or 2; a negative one as
 * its 64 bits. With a digit count, cut or padded with zeros to it.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the digits, a new string
 */
static basic_string_t *radix_text(interp_t *in, const ast_node_t *node) {
    uint64_t n     = (uint64_t)eval_integer(in, node->a);
    int64_t  want  = arg(node, 1) ? eval_integer(in, need(in, node, 1)) : 0;
    uint32_t shift = node->op == TOK_HEX ? 4 : node->op == TOK_OCT ? 3 : 1;
    uint64_t mask  = (1u << shift) - 1;
    char     buf[64];
    uint32_t length = 0;

    /* Digits from the lowest up, as many as there are or as wanted. */
    do {
        buf[63 - length++] = "0123456789ABCDEF"[n & mask];
        n >>= shift;
    } while (n && length < 64);
    while ((int64_t)length < want && length < 64) {
        buf[63 - length++] = '0';
    }
    if (want > 0 && length > want) {
        length = (uint32_t)want;
    }
    return string_new(in->heap, buf + 64 - length, length, node->line);
}

/**
 * LBOUND and UBOUND: an array's bounds.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the bound; for an array not sized yet, 0 and -1
 */
static double bound(interp_t *in, const ast_node_t *node) {
    const basic_array_t *a = variable_cell(in, node->a->symbol)->array;
    int64_t              d = arg(node, 1) ? eval_integer(in, need(in, node, 1)) : 1;
    if (!a) {
        return node->op == TOK_LBOUND ? 0 : -1;
    }
    if (d < 1 || d > a->dimensions) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
    return (double)(node->op == TOK_LBOUND ? a->lower[d - 1] : a->upper[d - 1]);
}

/**
 * PEEK and PEEK32: a byte, or 32 bits, of the memory BASIC may reach.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the value; raises ILLEGAL FUNCTION CALL elsewhere
 */
static double peek(interp_t *in, const ast_node_t *node) {
    int64_t        address = eval_integer(in, node->a);
    uint32_t       size    = node->op == TOK_PEEK ? 1 : 4;
    const uint8_t *p       = address < 0 ? NULL : in->io->memory(in->io, (uint64_t)address, size);
    if (!p) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
    uint32_t value = 0;
    for (uint32_t i = size; i-- > 0;) {
        value = value << 8 | p[i];
    }
    return value;
}

/**
 * INKEY: the key pressed, without waiting: a character, or for the cursor
 * keys and others CHR(255) and the key's code, as in FreeBASIC.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the key as a string; "" if none was pressed
 */
static basic_string_t *inkey(interp_t *in, const ast_node_t *node) {
    static const char codes[] = { 72, 80, 75, 77, 71, 79, 83 }; /* KEY_UP to KEY_DELETE */
    int               key     = interp_key(in, false, node->line);
    char              text[2] = { (char)key, 0 };
    if (key >= KEY_UP && key <= KEY_DELETE) {
        text[0] = (char)255;
        text[1] = codes[key - KEY_UP];
        return string_new(in->heap, text, 2, node->line);
    }
    return string_new(in->heap, text, key >= 0 && key < 256 ? 1 : 0, node->line);
}

/**
 * TIME: the hours, minutes and seconds since start-up, as "HH:MM:SS".
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the time, a new string
 */
static basic_string_t *time_text(interp_t *in, const ast_node_t *node) {
    uint64_t       seconds  = in->io->ticks(in->io) / 60;
    const uint64_t parts[3] = { seconds / 3600 % 24, seconds / 60 % 60, seconds % 60 };
    char           text[8];
    for (uint32_t i = 0; i < 3; i++) {
        text[i * 3]     = (char)('0' + parts[i] / 10);
        text[i * 3 + 1] = (char)('0' + parts[i] % 10);
        if (i < 2) {
            text[i * 3 + 2] = ':';
        }
    }
    return string_new(in->heap, text, 8, node->line);
}

/**
 * The functions that give a string.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the string, a new one
 */
static basic_string_t *string_function(interp_t *in, const ast_node_t *node) {
    switch (node->op) {
    case TOK_LEFT:
    case TOK_RIGHT:
    case TOK_MID:
        return substring(in, node);
    case TOK_CHR:
    case TOK_SPACE:
    case TOK_STRING:
        return repeat(in, node);
    case TOK_HEX:
    case TOK_OCT:
    case TOK_BIN:
        return radix_text(in, node);
    case TOK_STR:
        return number_text(in, eval_number(in, node->a), node->line);
    case TOK_INKEY:
        return inkey(in, node);
    case TOK_TIME:
        return time_text(in, node);
    case TOK_CURDIR:
    case TOK_DIR:
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    default: /* UCASE, LCASE and the TRIMs */
        return transform(in, node);
    }
}

/**
 * The functions on numbers, strings and the machine that give a number.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the number
 */
static double number_function(interp_t *in, const ast_node_t *node) {
    int col, row;
    switch (node->op) {
    case TOK_RND:
        return rnd(in, node);
    case TOK_INSTR:
        return instr(in, node);
    case TOK_ASC:
        return asc(in, node);
    case TOK_LBOUND:
    case TOK_UBOUND:
        return bound(in, node);
    case TOK_PEEK:
    case TOK_PEEK32:
        return peek(in, node);
    case TOK_FRE:
        return (double)heap_available(in->heap);
    case TOK_TIMER:
        return (double)in->io->ticks(in->io) / 60;
    case TOK_FREEFILE:
        return 1;
    case TOK_LEN: {
        basic_string_t *s = eval_string(in, node->a);
        double          n = string_length(s);
        string_release(in->heap, s);
        return n;
    }
    case TOK_VAL: {
        basic_string_t *s = eval_string(in, node->a);
        double          n = number_parse(string_text(s), string_length(s), in->errors, node->line);
        string_release(in->heap, s);
        return n;
    }
    case TOK_RGB: {
        int64_t r = eval_integer(in, node->a), g = eval_integer(in, need(in, node, 1));
        int64_t b = eval_integer(in, need(in, node, 2));
        return (double)((r & 255) << 16 | (g & 255) << 8 | (b & 255));
    }
    case TOK_CSRLIN:
    case TOK_POS:
        in->io->cursor_get(in->io, &col, &row);
        return node->op == TOK_CSRLIN ? row + 1 : col + 1;
    case TOK_EOF:
    case TOK_LOF:
        interp_raise(in, BASIC_ERR_BAD_FILE_NUMBER, node->line);
    case TOK_POINT:
    case TOK_FILEEXISTS:
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    default:
        return maths(in, node->op, eval_number(in, node->a), node->line);
    }
}

/**
 * Calls a built-in function.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      its value, which the caller owns
 */
cell_t call_builtin(interp_t *in, const ast_node_t *node) {
    if (node->type == TYPE_STRING) {
        return cell_string(string_function(in, node));
    }
    return cell_number(number_function(in, node));
}
