/*
 * The built-in functions (docs/basic.md, "Built-in functions" and the
 * tables of the screen, memory, keyboard and files). Their arguments were
 * counted and typed by the semantic analysis (builtins.c).
 */
#include "basic/interpreter/number.h"
#include "basic/interpreter/runtime.h"
#include "basic/numeric.h"
#include "basic/program.h"
#include "lib/lib.h"
#include "shared/keys.h"

/**
 * Works out a function of one number. As in fbc, nothing is an error: a
 * number a function cannot take gives a NaN (SQR(-1)), one too big an
 * infinity.
 *
 * @param op  the function's keyword
 * @param x   its argument
 * @return    the result
 */
static double maths(token_type_t op, double x) {
    double r;
    switch (op) {
    case TOK_ABS:
        r = x < 0 ? -x : x;
        break;
    case TOK_ACOS:
        r = number_acos(x);
        break;
    case TOK_ASIN:
        r = number_asin(x);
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
    case TOK_FRAC:
        r = x - number_fix(x);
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
    return r;
}

/**
 * TIMER's value: seconds since the computer started.
 *
 * @param in  the interpreter
 * @return    the seconds
 */
double interp_timer(interp_t *in) {
    return (double)in->io->ticks(in->io) / 60;
}

/**
 * RND: the next random number from 0 up to 1, as FreeBASIC's generators
 * give it (random.c). Its argument is single precision there: RND(0)
 * gives the last number again, and so does a number too small for one.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the number
 */
static double rnd(interp_t *in, const ast_node_t *node) {
    float n = node->a ? (float)eval_number(in, node->a) : 1.0F;
    return random_rnd(&in->random, n, interp_timer(in));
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
    int64_t         n   = eval_integer(in, required(in, node, 1));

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
        count = argument(node, 2) ? eval_integer(in, required(in, node, 2)) : len;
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

    /* The blanks to drop at either end; at the right end NULs too, the
     * padding of a STRING * n (fbc's fb_hStrSkipCharRev). */
    bool left  = node->op == TOK_LTRIM || node->op == TOK_TRIM;
    bool right = node->op == TOK_RTRIM || node->op == TOK_TRIM;
    while (left && start < end && text[start] == ' ') {
        start++;
    }
    while (right && end > start && (text[end - 1] == ' ' || text[end - 1] == '\0')) {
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
 * Whether what INSTR or INSTRREV looks for is at a place in a string:
 * the whole text, or with ANY one of its characters.
 *
 * @param s     the string
 * @param at    the place, from 0
 * @param find  the text
 * @param any   true for ANY
 * @return      true if it is there
 */
static bool found_at(const basic_string_t *s, int64_t at, const basic_string_t *find, bool any) {
    int64_t lf = string_length(find);
    if (any) {
        for (int64_t j = 0; j < lf; j++) {
            if (s->text[at] == find->text[j]) {
                return true;
            }
        }
        return false;
    }
    int64_t j = 0;
    while (j < lf && s->text[at + j] == find->text[j]) {
        j++;
    }
    return j == lf;
}

/**
 * Where INSTR or INSTRREV finds what it looks for (found_at): the first
 * place from start on, or in reverse the last at start or before. In
 * reverse, a start of -1 is the end, and as fbc's run-time library has
 * it, a start past the end, or 0, finds nothing.
 *
 * @param s        the string
 * @param find     the text
 * @param start    where to start, from 1
 * @param any      true for ANY
 * @param reverse  true for INSTRREV
 * @return         the place, from 1; 0 if not found, or find is ""
 */
static int64_t search(const basic_string_t *s, const basic_string_t *find, int64_t start, bool any,
                      bool reverse) {
    int64_t ls = string_length(s), lf = string_length(find);

    /* The last place the text fits (with ANY, the string's last), and the
     * first to look at, from 0. */
    int64_t last = any ? ls - 1 : ls - lf;
    int64_t from = start >= 1 ? start - 1 : last + 1;
    if (reverse) {
        from = start < 0 ? last : start > ls ? -1 : start - 1;
        from = from > last ? last : from;
    }
    for (int64_t i = from; lf > 0 && i >= 0 && i <= last; i += reverse ? -1 : 1) {
        if (found_at(s, i, find, any)) {
            return i + 1;
        }
    }
    return 0;
}

/**
 * INSTR([start,] s, [ANY] find) and INSTRREV(s, [ANY] find [, start]):
 * where find, or ANY of its characters, first appears in s from start on,
 * or last appears at start or before (search).
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      its position, from 1; 0 if not found, or find is ""
 */
static double instr(interp_t *in, const ast_node_t *node) {
    bool            reverse = node->op == TOK_INSTRREV;
    bool            leading = !reverse && argument(node, 2) != NULL; /* INSTR(start, s, find) */
    int64_t         start   = leading ? eval_integer(in, node->a) : reverse ? -1 : 1;
    basic_string_t *s       = eval_string(in, required(in, node, leading ? 1 : 0));
    basic_string_t *find    = eval_string(in, required(in, node, leading ? 2 : 1));
    if (reverse && argument(node, 2)) {
        start = eval_integer(in, argument(node, 2));
    }

    int64_t found = search(s, find, start, node->flags & AST_ANY_OF, reverse);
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
    int64_t         pos  = argument(node, 1) ? eval_integer(in, required(in, node, 1)) : 1;
    double          code = 0;
    if (pos >= 1 && pos <= string_length(s)) {
        code = (uint8_t)s->text[pos - 1];
    }
    string_release(in->heap, s);
    return code;
}

/**
 * A character code for STRING: an INTEGER cut to its low byte, as fbc's
 * run-time library takes it (fb_StrFill1).
 *
 * @param in    the interpreter
 * @param node  the code's expression
 * @return      the code
 */
static char char_code(interp_t *in, const ast_node_t *node) {
    return (char)numeric_value(eval(in, node), TOK_INTEGER).whole;
}

/**
 * CHR: a character for each code, an INTEGER cut to its low byte, as the
 * run-time library does (fb_CHR). Constant codes give the same: fbc,
 * which works them out before the program runs (cStrCHR), counts one
 * past 255 as 255 and ends the text at a 0, a bug not copied
 * (docs/basic.md).
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the string, a new one
 */
static basic_string_t *chr(interp_t *in, const ast_node_t *node) {
    char     text[32] = { 0 };
    uint32_t count    = 0;
    for (const ast_node_t *arg = node->a; arg && count < 32; arg = arg->next) {
        text[count++] = char_code(in, arg);
    }
    return string_new(in->heap, text, count, node->line);
}

/**
 * SPACE and STRING: a character repeated.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the string, a new one
 */
static basic_string_t *repeat(interp_t *in, const ast_node_t *node) {
    int64_t count = eval_integer(in, node->a);
    char    c     = ' ';
    if (node->op == TOK_STRING && required(in, node, 1)->type == TYPE_STRING) {
        basic_string_t *s = eval_string(in, required(in, node, 1));
        if (!s) {
            interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
        }
        c = s->text[0];
        string_release(in->heap, s);
    } else if (node->op == TOK_STRING) {
        c = char_code(in, required(in, node, 1));
    }

    basic_string_t *r = string_new(in->heap, NULL, count > 0 ? (uint64_t)count : 0, node->line);
    for (int64_t i = 0; i < count; i++) {
        r->text[i] = c;
    }
    return r;
}

/**
 * HEX, OCT and BIN: a whole number in base 16, 8 or 2; a negative one as
 * the bits its type holds (HEX of a BYTE -1 is FF), a floating-point one
 * rounded to a ULONGINT, as fbc's overloads take them. With a digit
 * count, cut or padded with zeros to it.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the digits, a new string
 */
static basic_string_t *radix_text(interp_t *in, const ast_node_t *node) {
    cell_t   x     = eval(in, node->a);
    uint32_t bits  = numeric_whole(x.kind) ? numeric_bits(x.kind) : 64;
    uint64_t n     = (uint64_t)numeric_value(x, TOK_ULONGINT).whole;
    n              = bits == 64 ? n : n & ((1ULL << bits) - 1);
    int64_t  want  = argument(node, 1) ? eval_integer(in, required(in, node, 1)) : 0;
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
 * LBOUND and UBOUND: an array's bounds, as FreeBASIC's fb_ArrayLBound and
 * fb_ArrayUBound give them. Dimension 0 tells how many dimensions the
 * array has (UBOUND; LBOUND gives 1); a dimension it does not have, or
 * any of an array not sized yet, gives 0 and -1.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the bound
 */
static double bound(interp_t *in, const ast_node_t *node) {
    _Alignas(8) uint8_t room[ARRAY_VIEW_ROOM];
    const fb_array_t   *a     = array_view(in->heap, array_place(in, node->a), (fb_array_t *)room);
    int64_t             d     = argument(node, 1) ? eval_integer(in, required(in, node, 1)) : 1;
    bool                lower = node->op == TOK_LBOUND;
    int64_t             dimensions = a->ptr ? a->dimensions : 0;
    if (d == 0) {
        return lower ? 1 : (double)dimensions;
    }
    if (d < 0 || d > dimensions) {
        return lower ? 0 : -1;
    }
    return (double)(lower ? a->dims[d - 1].lower : a->dims[d - 1].upper);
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
    const uint8_t *p       = address < 0 ? NULL : pointer_peeked(in, (uint64_t)address, size);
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
 * FreeBASIC's extended code for a key (fb_event.h; its Windows console
 * input for ALT and SHIFT): the second character INKEY gives after
 * CHR(255). SHIFT with a cursor key gives the cursor key's code.
 *
 * @param key  the key
 * @return     the code; 0 if the key has none
 */
static uint8_t extended_code(int key) {
    /* KEY_UP to KEY_F12; 0 for keys FreeBASIC has none for. */
    static const uint8_t codes[] = { 72, 80, 75, 77, 71, 79, 83, 0,  0,  73, 81, 82,
                                     59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70 };
    /* The PC scancodes of A to Z, which ALT with a letter gives. */
    static const uint8_t letters[] = { 30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50,
                                       49, 24, 25, 16, 19, 31, 20, 22, 47, 17, 45, 21, 44 };

    key = keys_without_shift(key);
    if (key >= KEY_UP && key <= KEY_F12) {
        return codes[key - KEY_UP];
    }
    if (key == KEY_SHIFT_TAB) {
        return 15;
    }
    if (KEY_IS_ALT(key) && key >= KEY_ALT('A')) {
        return letters[key - KEY_ALT('A')];
    }
    /* ALT+1 to ALT+9 are 120 to 128, ALT+0 129. */
    return KEY_IS_ALT(key) ? (uint8_t)(key == KEY_ALT('0') ? 129 : 119 + key - KEY_ALT('0')) : 0;
}

/**
 * INKEY: the key pressed, without waiting, as in FreeBASIC: a character (ESC
 * is CHR(27), CTRL+A to CTRL+Z are CHR(1) to CHR(26)), or for the cursor keys
 * and others CHR(255) and the key's code.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the key as a string; "" if none was pressed
 */
static basic_string_t *inkey(interp_t *in, const ast_node_t *node) {
    int key = interp_key(in, false, node->line);

    /* Keys with a FreeBASIC extended code: CHR(255) and the code. */
    uint8_t code = extended_code(key);
    if (code) {
        const char text[2] = { (char)255, (char)code };
        return string_new(in->heap, text, 2, node->line);
    }

    /* Characters, ESC and CTRL+letter: one character; anything else: "". */
    char text[1] = { (char)key };
    if (key == KEY_CLEAR) {
        text[0] = 27;
    } else if (KEY_IS_CTRL(key)) {
        text[0] = (char)(key - KEY_CTRL_BASE);
    } else if (key < 0 || key >= 256) {
        return string_new(in->heap, text, 0, node->line);
    }
    return string_new(in->heap, text, 1, node->line);
}

/**
 * Writes a number as two digits or more, padded with zeros, for TIME and
 * DATE.
 *
 * @param out     where the digits go
 * @param value   the number
 * @param digits  how many digits
 */
static void put_digits(char *out, uint32_t value, uint32_t digits) {
    for (uint32_t i = digits; i > 0; i--) {
        out[i - 1] = (char)('0' + value % 10);
        value /= 10;
    }
}

/**
 * COMMAND([n]), as fbc has it: n 0 is the program's own name, the file it
 * was loaded from (as __FB_ARGV__ has it); any other n, or none, gives its
 * arguments, of which a program run here has none.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the text, a new string
 */
static basic_string_t *command_text(interp_t *in, const ast_node_t *node) {
    int64_t     index = node->a ? eval_integer(in, node->a) : -1;
    const char *text  = "";
    if (index == 0 && in->in_program && in->program) {
        text = program_file_name(in->program, BASIC_LINE(0, 1));
    }
    return string_new(in->heap, text, strlen(text), node->line);
}

/**
 * TIME and DATE: the real-time clock's time as "hh:mm:ss", and its date
 * as "mm-dd-yyyy", as FreeBASIC gives them (rtlib time_time.c,
 * time_date.c).
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the text, a new string
 */
static basic_string_t *clock_text(interp_t *in, const ast_node_t *node) {
    kernal_clock_t now;
    in->io->clock(in->io, &now);
    char text[10];
    if (node->op == TOK_TIME) {
        put_digits(text, now.hour, 2);
        put_digits(text + 3, now.minute, 2);
        put_digits(text + 6, now.second, 2);
        text[2] = text[5] = ':';
        return string_new(in->heap, text, 8, node->line);
    }
    put_digits(text, now.month, 2);
    put_digits(text + 3, now.day, 2);
    put_digits(text + 6, now.year, 4);
    text[2] = text[5] = '-';
    return string_new(in->heap, text, 10, node->line);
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
        return chr(in, node);
    case TOK_SPACE:
    case TOK_STRING:
        return repeat(in, node);
    case TOK_HEX:
    case TOK_OCT:
    case TOK_BIN:
        return radix_text(in, node);
    case TOK_STR:
        if (node->a->type == TYPE_STRING) {
            return eval_string(in, node->a); /* fbc's STR of a string is the string */
        }
        return number_text(in, eval(in, node->a), node->line);
    case TOK_INKEY:
        return inkey(in, node);
    case TOK_TIME:
    case TOK_DATE:
        return clock_text(in, node);
    case TOK_MONTHNAME:
    case TOK_WEEKDAYNAME:
        return datetime_name(in, node);
    case TOK_FORMAT:
        return format_function(in, node);
    case TOK_CURDIR:
    case TOK_DIR:
        return drive_function(in, node);
    case TOK_COMMAND:
        return command_text(in, node);
    default: /* UCASE, LCASE and the TRIMs */
        return transform(in, node);
    }
}

/**
 * MULTIKEY(scancode): whether a key is held down.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      -1 if it is, 0 if not or there is no such key
 */
static double multikey(interp_t *in, const ast_node_t *node) {
    int64_t scancode = eval_integer(in, node->a);
    return scancode >= 0 && scancode < 128 && in->io->key_down(in->io, (uint32_t)scancode) ? -1 : 0;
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
    case TOK_INSTRREV:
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
        return interp_timer(in);
    case TOK_ERR:
        return in->err;
    case TOK_ERL:
        return in->erl;
    case TOK_FREEFILE:
    case TOK_EOF:
    case TOK_LOF:
    case TOK_LOC:
    case TOK_SEEK:
        return file_function(in, node);
    case TOK_POINT:
        return graphics_point(in, node);
    case TOK_PMAP:
        return view_pmap(in, node);
    case TOK_DEVICE:
        return device_number(in, node);
    case TOK_PLAYING:
        return music_playing(in, node);
    case TOK_PLAYFILE:
        return music_play_file(in, node);
    case TOK_MULTIKEY:
        return multikey(in, node);
    case TOK_FILEEXISTS:
        return file_exists(in, node);
    case TOK_FILELEN:
    case TOK_FILEDATETIME:
    case TOK_FILEATTR:
    case TOK_FILEFLUSH:
    case TOK_FILESETEOF:
        return file_bi_function(in, node);
    case TOK_LOCATE:
        return interp_locate(in, node);
    case TOK_KILL:
    case TOK_NAME:
    case TOK_MKDIR:
    case TOK_RMDIR:
    case TOK_FILECOPY:
        return manage_function(in, node);
    case TOK_LEN: {
        basic_string_t *s = eval_string(in, node->a);
        double          n = string_length(s);
        string_release(in->heap, s);
        return n;
    }
    case TOK_CSRLIN:
    case TOK_POS:
        in->io->cursor_get(in->io, &col, &row);
        return node->op == TOK_CSRLIN ? row + 1 : col + 1;
    default:
        return maths(node->op, eval_number(in, node->a));
    }
}

/**
 * ABS, INT, FIX, FRAC or SGN of a whole number, which stays whole as in
 * fbc: of its type promoted (numeric_promoted); SGN an INTEGER.
 *
 * @param op  the function's keyword
 * @param x   the number
 * @return    the result
 */
static cell_t whole_maths(token_type_t op, cell_t x) {
    token_type_t kind = numeric_builtin(op, x.kind);
    int64_t      v    = numeric_value(x, numeric_promoted(x.kind)).whole;
    bool         neg  = !numeric_unsigned(numeric_promoted(x.kind)) && v < 0;
    switch (op) {
    case TOK_ABS:
        return cell_whole(kind, neg ? (int64_t)(0 - (uint64_t)v) : v);
    case TOK_FRAC:
        return cell_whole(kind, 0);
    case TOK_SGN:
        return cell_whole(kind, neg ? -1 : v != 0);
    default: /* INT, FIX */
        return cell_whole(kind, v);
    }
}

/**
 * Whether a function works on a number as fbc's unary operators do,
 * keeping its type: ABS, SGN, INT, FIX, FRAC, and the functions of a
 * SINGLE that give a SINGLE (SIN, SQR, ...).
 *
 * @param op  the function's keyword
 * @return    true for those
 */
static bool typed_maths(token_type_t op) {
    switch (op) {
    case TOK_ABS:
    case TOK_SGN:
    case TOK_INT:
    case TOK_FIX:
    case TOK_FRAC:
    case TOK_SIN:
    case TOK_COS:
    case TOK_TAN:
    case TOK_ATN:
    case TOK_ASIN:
    case TOK_ACOS:
    case TOK_SQR:
    case TOK_LOG:
    case TOK_EXP:
        return true;
    default:
        return false;
    }
}

/**
 * VAL, VALINT, VALLNG, VALUINT or VALULNG: a number read from a text, as
 * FreeBASIC's run-time library reads it (number_val).
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the number, of the function's type
 */
static cell_t val_function(interp_t *in, const ast_node_t *node) {
    basic_string_t *s      = eval_string(in, node->a);
    const char     *text   = string_text(s);
    uint32_t        length = string_length(s);
    cell_t          result;
    switch (node->op) {
    case TOK_VALINT:
        result = cell_whole(TOK_LONG, number_val_long(text, length));
        break;
    case TOK_VALUINT:
        result = cell_whole(TOK_ULONG, number_val_ulong(text, length));
        break;
    case TOK_VALLNG:
    case TOK_VALULNG:
        result = cell_whole(numeric_builtin(node->op, TOK_DOUBLE),
                            (int64_t)number_val_longint(text, length));
        break;
    default:
        result = cell_number(number_val(text, length));
        break;
    }
    string_release(in->heap, s);
    return result;
}

/**
 * Calls a built-in function. Its value is of the type fbc gives it
 * (numeric_builtin).
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      its value, which the caller owns
 */
cell_t call_builtin(interp_t *in, const ast_node_t *node) {
    if (node->type == TYPE_STRING) {
        return cell_string(string_function(in, node));
    }
    if (typed_maths(node->op)) {
        cell_t x = eval(in, node->a);
        if (numeric_whole(numeric_builtin(node->op, x.kind))) {
            return whole_maths(node->op, x);
        }
        double r = maths(node->op, numeric_double(&x));
        return numeric_value(cell_number(r), numeric_builtin(node->op, numeric_kind(&x)));
    }
    if (node->op == TOK_ALLOCATE || node->op == TOK_CALLOCATE || node->op == TOK_REALLOCATE) {
        return allocate_function(in, node);
    }
    if (node->op == TOK_CLEAR) {
        return allocate_clear(in, node);
    }
    if (node->op == TOK_SCREENPTR) {
        return graphics_pointer(in);
    }
    if (node->op == TOK_SCREENLIST) {
        return graphics_list(in, node);
    }
    if (node->op == TOK_SCREENSET) {
        return pages_set(in, node);
    }
    if (node->op == TOK_SCREEN) {
        return node->a ? graphics_read_cell(in, node) : pages_set(in, node);
    }
    if (node->op == TOK_SCREENCOPY || node->op == TOK_FLIP || node->op == TOK_PCOPY) {
        return pages_copy(in, node);
    }
    if (node->op == TOK_SCREENSYNC) {
        return pages_sync(in);
    }
    if (node->op == TOK_INP || node->op == TOK_OUT || node->op == TOK_WAIT) {
        return ports_call(in, node);
    }
    if (node->op == TOK_IMAGECREATE) {
        return image_create(in, node);
    }
    if (node->op == TOK_IMAGEINFO) {
        return image_info(in, node);
    }
    if (node->op == TOK_GETMOUSE) {
        return mouse_get(in, node);
    }
    if (node->op == TOK_SETMOUSE) {
        return mouse_set(in, node);
    }
    if (node->op == TOK_ERFN || node->op == TOK_ERMN) {
        return interp_error_name(in, node->op == TOK_ERMN);
    }
    if (token_declared_only(node->op)) {
        return datetime_function(in, node);
    }
    if (node->op == TOK_VAL || node->op == TOK_VALINT || node->op == TOK_VALLNG
        || node->op == TOK_VALUINT || node->op == TOK_VALULNG) {
        return val_function(in, node);
    }
    double r = number_function(in, node);
    return numeric_value(cell_number(r), numeric_builtin(node->op, TOK_DOUBLE));
}
