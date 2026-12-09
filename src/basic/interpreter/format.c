/*
 * FORMAT(number [, mask]), which FreeBASIC's string.bi declares (format.h):
 * a number, or a date serial number, written as a mask says, as fbc's
 * fb_hStrFormat writes it without a locale. See docs/basic.md, "Formatted
 * text".
 */

#include "basic/interpreter/format.h"
#include "basic/interpreter/number.h"
#include "basic/interpreter/runtime.h"
#include "lib/lib.h"

/* Where the second pass writes: a string made big enough beforehand. */
typedef struct {
    char    *text;
    uint32_t length;
    uint32_t room;
} format_out_t;

/* One pass over a mask, the first (output false) or the second. */
typedef struct {
    const char     *mask;
    uint32_t        length;
    uint32_t        i; /* the character the pass is at */
    double          value;
    bool            output;
    bool            failed; /* the mask is wrong: ILLEGAL FUNCTION CALL */
    format_mask_t   info;
    format_number_t n;
    format_out_t   *out;
    bool            skip;          /* after "\": the next character as it is */
    bool            in_exponent;   /* after "E": its sign next */
    bool            in_string;     /* between quotes */
    bool            in_frac;       /* after the point */
    bool            did_sign;      /* the sign is written */
    bool            did_exponent;  /* "E" and its sign are past */
    bool            did_hour;      /* "h" or "H" just before: "m" is the minute */
    bool            did_separator; /* a "," is written before the next digits */
    bool            padded;        /* a 0 is written before the number's digits */
    bool            last_comma;    /* the character before was a "," */
    bool            divides;       /* the commas in a row drop digits */
    bool            trailing;      /* the mask ends in a "," that drops 3 digits */
} format_t;

static bool format_text(format_out_t *out, double value, const char *mask, uint32_t length);

/**
 * Adds text to what the second pass writes.
 *
 * @param f       the pass
 * @param text    the text
 * @param length  its length
 */
static void put(format_t *f, const char *text, uint32_t length) {
    for (uint32_t k = 0; k < length && f->out->length < f->out->room; k++) {
        f->out->text[f->out->length++] = text[k];
    }
}

/**
 * Adds a character to what the second pass writes; in the first, nothing.
 *
 * @param f  the pass
 * @param c  the character
 */
static void literal(format_t *f, char c) {
    if (f->output) {
        put(f, &c, 1);
    }
}

/**
 * Adds a whole number as C's %d or %02d writes it: zeros in front up to
 * a width, the minus sign counted in it.
 *
 * @param f      the pass
 * @param value  the number
 * @param width  the width: 1, 2 or 4
 */
static void put_number(format_t *f, int64_t value, int32_t width) {
    char     text[24];
    uint32_t n = sizeof text;
    uint64_t u = value < 0 ? (uint64_t)-value : (uint64_t)value;
    do {
        text[--n] = (char)('0' + u % 10);
        u /= 10;
    } while (u);
    while ((int32_t)(sizeof text - n) < width - (value < 0)) {
        text[--n] = '0';
    }
    if (value < 0) {
        text[--n] = '-';
    }
    put(f, text + n, (uint32_t)(sizeof text - n));
}

/**
 * Whether a character is one of a set.
 *
 * @param set  the set
 * @param c    the character
 * @return     true if it is, never for NUL
 */
static bool among(const char *set, char c) {
    for (; c && *set; set++) {
        if (*set == c) {
            return true;
        }
    }
    return false;
}

/**
 * Works out what kind of mask it is from its first character that tells:
 * a number's ("0", "#", ".", "%" ...), or a date's ("d", "m", "h", "/" ...).
 *
 * @param f  the pass
 * @param c  the character
 */
static void classify(format_t *f, char c) {
    if (f->info.kind != MASK_UNKNOWN) {
        return;
    }
    if (among("%,#0+Ee-.", c)) {
        f->info.kind = MASK_NUMBER;
    } else if (among("dnmMyhHst:/", c)) {
        f->info.kind = MASK_DATETIME;
    }
}

/**
 * The sign after "E": "-" writes a minus sign before a negative exponent,
 * "+" a plus sign before a positive one too. Anything else is wrong.
 *
 * @param f  the pass
 * @param c  the character
 */
static void exponent_sign(format_t *f, char c) {
    if (!f->output && c != '-' && c != '+') {
        f->failed = true;
        return;
    }
    if (!f->output) {
        f->info.exponent      = true;
        f->info.exponent_plus = c == '+';
    } else if (f->info.exponent_plus || f->n.exp_value < 0) {
        literal(f, f->n.exp_value < 0 ? '-' : '+');
    }
    f->in_exponent  = false;
    f->did_exponent = true;
    f->in_frac      = false;
}

/**
 * The second pass at the first digit place of a mask with no "+" or "-":
 * a minus sign goes there.
 *
 * @param f  the pass
 * @return   true if it is that place, and the place is still to come
 */
static bool sign_before(format_t *f) {
    if (f->info.sign || f->did_sign) {
        return false;
    }
    f->did_sign = true;
    if (f->info.sign_plus || f->n.sign == '-') {
        put(f, &f->n.sign, 1);
    }
    return true;
}

/**
 * The second pass at a digit place, before the place itself: the sign
 * goes before the first one, and a number with more digits than places
 * puts those there, with commas between thousands if the mask has them.
 * fbc puts a group of three even where fewer are over, the rest at the
 * next place ("0,000" makes 1234567 "1,2340,567"); this puts what is over.
 *
 * @param f  the pass
 * @return   true if it wrote something, and the place is still to come
 */
static bool before_place(format_t *f) {
    format_number_t *n = &f->n;
    if (sign_before(f)) {
        return true;
    }
    if (n->skip_fix >= 0) {
        return false;
    }

    int32_t over = -n->skip_fix;
    int32_t left = n->len_fix - n->index_fix;
    int32_t take = over;
    if (f->info.thousands && left % 3 == 0 && !f->did_separator && n->index_fix >= 1) {
        f->did_separator = true;
        put(f, ",", 1);
        return true;
    }
    if (f->info.thousands) {
        take             = left % 3 ? left % 3 : f->did_separator ? 3 : 1;
        take             = take < over ? take : over;
        f->did_separator = false;
    }
    put(f, n->fix + n->index_fix, (uint32_t)take);
    n->index_fix += take;
    n->skip_fix += take;
    return true;
}

/**
 * The second pass at a place before the point: a comma first where a
 * group of three starts, then the next digit, or a 0 ("0") or nothing
 * ("#") where the number has none. fbc writes no comma after zeros in
 * front ("0,000" makes 1 "0001"); this does ("0,001").
 *
 * @param f  the pass
 * @param c  the place: '0' or '#'
 * @return   true if it wrote a comma, and the place is still to come
 */
static bool whole_place(format_t *f, char c) {
    format_number_t *n = &f->n;
    if (f->info.thousands && (n->len_fix - n->index_fix + n->skip_fix) % 3 == 0) {
        if (f->did_separator) {
            f->did_separator = false;
        } else if ((n->skip_fix == 0 && n->index_fix != 0) || f->padded) {
            f->did_separator = true;
            put(f, ",", 1);
            return true;
        }
    }

    if (n->skip_fix > 0 && c == '0') {
        f->padded = true;
        put(f, "0", 1);
    }
    if (n->skip_fix > 0) {
        n->skip_fix--;
    } else if (n->index_fix != n->len_fix) {
        put(f, &n->fix[n->index_fix++], 1);
    } else if (c == '0') {
        put(f, "0", 1);
    }
    return false;
}

/**
 * The second pass at a place of the exponent: zeros in front ("0") up to
 * its digits, which all go where the last place is.
 *
 * @param f  the pass
 * @param c  the place: '0' or '#'
 * @return   true if the place is to take another digit
 */
static bool exponent_place(format_t *f, char c) {
    format_number_t *n = &f->n;
    if (n->skip_exp > 0) {
        if (c == '0') {
            put(f, "0", 1);
        }
        n->skip_exp--;
        return false;
    }
    if (n->index_exp == n->len_exp) {
        return false;
    }
    put(f, &n->exp[n->index_exp++], 1);
    return n->index_exp - n->exp_adjust >= f->info.digits_exp && n->index_exp != n->len_exp;
}

/**
 * A digit place, "0" or "#": the first pass counts it, before the point,
 * after it or in the exponent; the second puts a digit there. In a date's
 * mask it is as it is.
 *
 * @param f  the pass
 * @param c  the place
 * @return   true if the place is still to come
 */
static bool digit_place(format_t *f, char c) {
    format_number_t *n = &f->n;
    if (f->info.kind != MASK_NUMBER) {
        literal(f, c);
        return false;
    }
    if (!f->output) {
        int32_t *count = f->in_frac        ? &f->info.digits_frac
                         : f->did_exponent ? &f->info.digits_exp
                                           : &f->info.digits_fix;
        (*count)++;
        return false;
    }
    if (!f->in_frac) {
        return f->did_exponent ? exponent_place(f, c) : whole_place(f, c);
    }
    if (n->index_frac != n->len_frac) {
        put(f, &n->frac[n->index_frac++], 1);
    } else if (c == '0') {
        put(f, "0", 1);
    }
    return false;
}

/**
 * "t" and "tt": the first letter of AM or PM, or both, and a 12-hour
 * clock for the hours; "ttttt": the time as "HH:mm:ss".
 *
 * @param f      the pass
 * @param count  how many t's in a row
 * @param p      the value's date and time
 * @return       true for 1, 2 and 5 of them
 */
static bool time_mark(format_t *f, uint32_t count, const datetime_parts_t *p) {
    if (count == 5) {
        if (f->output) {
            format_text(f->out, f->value, "HH:mm:ss", 8);
        }
        return true;
    }
    if (count > 2) {
        return false;
    }
    f->info.ampm |= !f->output;
    if (f->output) {
        put(f, p->hour >= 12 ? "PM" : "AM", count);
    }
    return true;
}

/**
 * "d" and "dd": the day; "ddd" and "dddd": the day of the week's name,
 * short or long; "ddddd": the date as "MM/dd/yyyy".
 *
 * @param f      the pass
 * @param count  how many d's in a row
 * @param p      the value's date and time
 * @return       true for 1 to 5 of them
 */
static bool day_part(format_t *f, uint32_t count, const datetime_parts_t *p) {
    if (count > 5 || !f->output) {
        return count <= 5;
    }
    if (count == 5) {
        format_text(f->out, f->value, "MM/dd/yyyy", 10);
    } else if (count <= 2) {
        put_number(f, p->day, (int32_t)count);
    } else {
        const char *name = datetime_day_name(datetime_weekday(f->value));
        put(f, name, count == 3 ? 3 : (uint32_t)strlen(name));
    }
    return true;
}

/**
 * "M", "MM" (and "m", "mm" not after an hour): the month; "mmm" and
 * "mmmm": its name, short or long. "y" and "yy": the year's last two
 * digits; "yyyy": the year.
 *
 * @param f      the pass
 * @param k      'M' or 'y'
 * @param count  how many in a row
 * @param p      the value's date and time
 * @return       true for the counts that mean something
 */
static bool date_part(format_t *f, char k, uint32_t count, const datetime_parts_t *p) {
    if (k == 'y' ? count == 3 || count > 4 : count > 4) {
        return false;
    }
    if (!f->output) {
        return true;
    }
    if (k == 'y') {
        put_number(f, count == 4 ? p->year : p->year % 100, count == 4 ? 4 : 2);
    } else if (count <= 2) {
        put_number(f, p->month, (int32_t)count);
    } else {
        const char *name = datetime_month_name(p->month);
        put(f, name, count == 3 ? 3 : (uint32_t)strlen(name));
    }
    return true;
}

/**
 * "h", "hh", "H", "HH": the hour, from 1 to 12 for "h" with AM/PM in the
 * mask; "m", "mm" just after one, "n", "nn": the minute; "s", "ss": the
 * second.
 *
 * @param f      the pass
 * @param k      the letter
 * @param count  how many in a row
 * @param p      the value's date and time
 * @return       true for 1 or 2 of them
 */
static bool clock_part(format_t *f, char k, uint32_t count, const datetime_parts_t *p) {
    if (count > 2) {
        return false;
    }
    int32_t value = k == 's' ? p->second : k == 'm' || k == 'n' ? p->minute : p->hour;
    if (k == 'h' && f->info.ampm && value > 12) {
        value -= 12;
    } else if (k == 'h' && f->info.ampm && value == 0) {
        value = 12;
    }
    f->did_hour = k == 'h' || k == 'H';
    if (f->output) {
        put_number(f, value, (int32_t)count);
    }
    return true;
}

/**
 * A run of one of a date's letters in a date's mask: the part it names,
 * or, for a run that names none ("yyy"), its first letter as it is. "m"
 * is the month, unless it comes just after an hour.
 *
 * @param f  the pass
 * @param c  the letter
 */
static void date_letters(format_t *f, char c) {
    if (f->info.kind != MASK_DATETIME) {
        literal(f, c);
        return;
    }
    uint32_t count = 1;
    while (f->i + count < f->length && f->mask[f->i + count] == c) {
        count++;
    }
    bool after_hour = f->did_hour;
    f->did_hour     = false;
    char k          = c == 'm' && (count > 2 || !after_hour) ? 'M' : c;

    datetime_parts_t p = { 0 };
    datetime_decode(f->value, &p);
    bool done = k == 't'               ? time_mark(f, count, &p)
                : k == 'd'             ? day_part(f, count, &p)
                : k == 'M' || k == 'y' ? date_part(f, k, count, &p)
                                       : clock_part(f, k, count, &p);
    if (done) {
        f->i += count - 1;
    } else {
        literal(f, c);
    }
}

/**
 * Whether a mask has some text at a place, letters in either case.
 *
 * @param f     the pass, at the place
 * @param text  the text, in capitals
 * @return      true if it has
 */
static bool has_text(const format_t *f, const char *text) {
    uint32_t n = (uint32_t)strlen(text);
    if (f->length - f->i < n) {
        return false;
    }
    for (uint32_t k = 0; k < n; k++) {
        char c = f->mask[f->i + k];
        if ((c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c) != text[k]) {
            return false;
        }
    }
    return true;
}

/**
 * "AM/PM" or "A/P", in either case, in a date's mask: the one before or
 * after the slash, as written, and a 12-hour clock for the hours. Any
 * other "a" is as it is.
 *
 * @param f  the pass
 * @param c  the letter
 */
static void am_pm(format_t *f, char c) {
    if (f->info.kind != MASK_DATETIME || (!has_text(f, "AM/PM") && !has_text(f, "A/P"))) {
        literal(f, c);
        return;
    }
    const char *at    = f->mask + f->i;
    uint32_t    width = at[1] == '/' ? 1 : 2;
    if (f->output) {
        datetime_parts_t p = { 0 };
        datetime_decode(f->value, &p);
        put(f, p.hour >= 12 ? at + width + 1 : at, width);
    }
    f->info.ampm |= !f->output;
    f->i += width * 2;
}

/**
 * "%": the number times 100, and the "%" written. A second one in a
 * number's mask is wrong.
 *
 * @param f  the pass
 */
static void percent(format_t *f) {
    bool number = f->info.kind == MASK_NUMBER;
    if (f->output) {
        put(f, "%", 1);
    } else if (number && f->info.percent) {
        f->failed = true;
    }
    f->info.percent |= number && !f->output;
}

/**
 * ".": the decimal point. After a "," it drops three digits more ("0,."
 * writes thousands); after commas that drop digits, three more.
 *
 * @param f  the pass
 */
static void point(format_t *f) {
    literal(f, '.');
    if (!f->output && f->info.kind == MASK_NUMBER && !f->info.decimal_point) {
        f->info.decimal_point = true;
        if (f->last_comma) {
            f->info.digits_omit += 3;
            f->divides = true;
        } else if (f->info.digits_omit != 0) {
            f->info.digits_omit += 3;
        }
    }
    f->in_frac = true;
}

/**
 * ",": in a number's mask, commas between thousands, or, two in a row,
 * three digits dropped (after_char says which); in a date's, as it is.
 *
 * @param f  the pass
 */
static void comma(format_t *f) {
    if (f->info.kind != MASK_NUMBER) {
        literal(f, ',');
        return;
    }
    if (!f->output && f->last_comma) {
        f->info.digits_omit += 3;
        f->divides = true;
    }
    f->last_comma = !f->output;
}

/**
 * "+" or "-": where the sign goes; "+" writes a plus sign too. In a
 * date's mask, and after the first, as it is.
 *
 * @param f  the pass
 * @param c  the character
 */
static void sign_place(format_t *f, char c) {
    if (!f->output && !f->info.sign) {
        f->info.sign      = true;
        f->info.sign_plus = c == '+';
    }
    if (!f->output) {
        return;
    }
    if (f->info.kind == MASK_DATETIME || f->did_sign) {
        put(f, &c, 1);
        return;
    }
    f->did_sign = true;
    if (f->info.sign_plus || f->n.sign == '-') {
        put(f, &f->n.sign, 1);
    }
}

/**
 * "E" or "e": in a number's mask, the exponent, its sign next; a second
 * one is wrong. In a date's, as it is.
 *
 * @param f  the pass
 * @param c  the letter
 */
static void exponent_mark(format_t *f, char c) {
    if (f->info.kind == MASK_NUMBER && f->did_exponent) {
        f->failed = true;
        return;
    }
    f->in_exponent = f->info.kind == MASK_NUMBER;
    literal(f, c);
}

/**
 * One character of the mask, by what it means.
 *
 * @param f  the pass
 * @param c  the character
 * @return   true if it is still to come (a digit place after a comma)
 */
static bool interpret(format_t *f, char c) {
    switch (c) {
    case '%':
        percent(f);
        return false;
    case '.':
        point(f);
        return false;
    case ',':
        comma(f);
        return false;
    case '#':
    case '0':
        return digit_place(f, c);
    case 'E':
    case 'e':
        exponent_mark(f, c);
        return false;
    case '+':
    case '-':
        sign_place(f, c);
        return false;
    case 'a':
    case 'A':
        am_pm(f, c);
        return false;
    case '\\':
        f->skip = true;
        return false;
    case '"':
        f->in_string = true;
        return false;
    default:
        if (among("dmnMyhHst", c)) {
            date_letters(f, c);
        } else {
            literal(f, c); /* "/" and ":" too: no locale has other dividers */
        }
        return false;
    }
}

/**
 * One step of a pass, at a character: after "\" or "E", between quotes,
 * or one that means something.
 *
 * @param f  the pass
 * @param c  the character
 * @return   true if the pass is to stay at it
 */
static bool step(format_t *f, char c) {
    if (f->skip) {
        f->skip = false;
        literal(f, c);
        return false;
    }
    if (f->in_exponent) {
        exponent_sign(f, c);
        return false;
    }
    if (f->in_string) {
        f->in_string = c != '"';
        if (f->in_string) {
            literal(f, c);
        }
        return false;
    }
    if (f->output && among(".#0", c) && before_place(f)) {
        return true;
    }
    classify(f, c);
    return interpret(f, c);
}

/**
 * The first pass, after a character: the commas in a row before it, if
 * any, are thousands' unless they drop digits. A single "," that ends a
 * mask without a point drops three digits, as one before the point does
 * (fbc writes thousands for it, as if it were between digits).
 *
 * @param f  the pass
 * @param c  the character
 */
static void after_char(format_t *f, char c) {
    bool last = f->i + 1 == f->length;
    if (!f->last_comma || (c == ',' && !last)) {
        return;
    }
    if (c == ',' && last && !f->divides && !f->info.decimal_point) {
        f->trailing = true;
    } else if (!f->divides) {
        f->info.thousands = true;
    }
    f->last_comma = false;
    f->divides    = false;
}

/**
 * Runs a pass over the whole mask, or up to where it is wrong.
 *
 * @param f  the pass
 */
static void run(format_t *f) {
    for (f->i = 0; f->i < f->length && !f->failed;) {
        char c     = f->mask[f->i];
        bool again = step(f, c);
        if (!f->output) {
            after_char(f, c);
        }
        f->i += again ? 0 : 1;
    }
}

/**
 * Writes a number as a mask says: the first pass finds what the mask
 * asks for, the second writes it.
 *
 * @param out     where to write
 * @param value   the number, finite
 * @param mask    the mask
 * @param length  its length, not 0
 * @return        false if the mask is wrong
 */
static bool format_text(format_out_t *out, double value, const char *mask, uint32_t length) {
    format_t first = { .mask = mask, .length = length, .value = value, .out = out };
    run(&first);
    if (first.failed) {
        return false;
    }

    /* Commas that drop digits with no point drop three more, as before
     * one; a single one at the end drops three. */
    if (!first.info.decimal_point && first.info.digits_omit != 0) {
        first.info.digits_omit += 3;
    } else if (!first.info.decimal_point && first.trailing) {
        first.info.digits_omit = 3;
    }

    format_t second = { .mask = mask, .length = length, .value = value, .out = out };
    second.output   = true;
    second.info     = first.info;
    if (second.info.kind == MASK_NUMBER) {
        format_number(value, &second.info, &second.n);
    }
    run(&second);
    return true;
}

/**
 * Writes a number as FORMAT does: as STR writes it if it is infinite or
 * not a number, without a mask as fbc's FORMAT does, or as the mask says.
 *
 * @param out    where to write
 * @param value  the number
 * @param mask   the mask; NULL for none
 * @return       false if the mask is wrong
 */
static bool format_write(format_out_t *out, double value, const basic_string_t *mask) {
    if (!number_is_finite(value)) {
        out->length = number_format(value, out->text);
        return true;
    }
    if (!mask) {
        out->length = format_general(value, out->text);
        return true;
    }
    return format_text(out, value, mask->text, mask->length);
}

/**
 * FORMAT(number [, mask]): the number written as the mask says, or
 * without one as FreeBASIC writes it with up to 11 decimals. A wrong mask
 * gives "" and sets ERR to ILLEGAL FUNCTION CALL; else ERR is 0. A number
 * that is infinite or not a number is written as STR writes it.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the text, a new string; NULL for ""
 */
basic_string_t *format_function(interp_t *in, const ast_node_t *node) {
    double            value = eval_number(in, argument(node, 0));
    const ast_node_t *arg   = argument(node, 1);
    basic_string_t   *mask  = arg ? eval_string(in, arg) : NULL;

    /* Room for the most any character of the mask writes, and a number. */
    uint64_t        room = (uint64_t)(mask ? mask->length : 0) * 10 + FORMAT_DIGITS + 200;
    basic_string_t *r    = string_new(in->heap, NULL, room, node->line);
    format_out_t    out  = { r->text, 0, (uint32_t)room };
    bool            ok   = format_write(&out, value, mask);
    string_release(in->heap, mask);

    in->err = ok ? 0 : basic_error_number(BASIC_ERR_ILLEGAL_FUNCTION_CALL);
    if (!ok || out.length == 0) {
        string_release(in->heap, r);
        return NULL;
    }
    r->length           = out.length;
    r->text[out.length] = '\0';
    return r;
}
