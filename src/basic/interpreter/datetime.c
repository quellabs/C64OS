/*
 * FreeBASIC's datetime.bi (docs/basic.md, "Dates and times"): date serial
 * numbers, the days since 30 December 1899 with the time of day as the
 * fraction, and the functions on them, as fbc's run-time library has them
 * (rtlib time_*.c), without a locale: weeks start on Sunday, the first
 * week of a year is the one with 1 January, names are English. ERR is
 * set where fbc sets it.
 */
#include "basic/interpreter/number.h"
#include "basic/interpreter/runtime.h"
#include "lib/lib.h"

#define SERIAL_1970    25569 /* the serial number of 1 January 1970 */
#define SERIAL_MOST    1e15  /* past this, fbc's whole-number days overflow anyway */
#define INTERVAL_COUNT 10

/* The intervals of DATEADD, DATEPART and DATEDIFF, as fbc names them. */
typedef enum {
    IV_NONE,
    IV_YEAR,
    IV_QUARTER,
    IV_MONTH,
    IV_DAY_OF_YEAR,
    IV_DAY,
    IV_WEEKDAY,
    IV_WEEK,
    IV_HOUR,
    IV_MINUTE,
    IV_SECOND,
} interval_t;

static const char *const intervals[INTERVAL_COUNT] = { "yyyy", "q",  "m", "y", "d",
                                                       "w",    "ww", "h", "n", "s" };

/**
 * Whether a year has 29 February, in the calendar run back before 1582 as
 * fbc does.
 *
 * @param year  the year
 * @return      true if it does
 */
static bool leap(int64_t year) {
    return year % 400 == 0 || (year % 100 != 0 && year % 4 == 0);
}

/**
 * The days of a month.
 *
 * @param month  the month, 1 to 12
 * @param year   its year
 * @return       28 to 31
 */
int32_t datetime_days_in_month(int32_t month, int64_t year) {
    static const uint8_t days[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    return days[month - 1] + (month == 2 && leap(year));
}

/**
 * A whole number divided by another, rounded down (C rounds toward 0).
 *
 * @param a  the number
 * @param b  what it is divided by, more than 0
 * @return   the quotient
 */
static int64_t floor_div(int64_t a, int64_t b) {
    return a / b - (a % b != 0 && a < 0);
}

/**
 * The days from 1 January 1970 to a date in the calendar (Howard
 * Hinnant's days_from_civil).
 *
 * @param y  the year
 * @param m  the month, 1 to 12
 * @param d  the day, 1 to 31
 * @return   the days, negative before
 */
static int64_t days_from_date(int64_t y, int64_t m, int64_t d) {
    y -= m <= 2;
    int64_t era = floor_div(y, 400);
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

/**
 * fbc's DATESERIAL: the serial number of a date, a month or day out of
 * range carried into the next (month 13 is January of the year after,
 * day 0 the last of the month before).
 *
 * @param year   the year
 * @param month  the month
 * @param day    the day
 * @return       the serial number
 */
int64_t datetime_date_serial(int64_t year, int64_t month, int64_t day) {
    year += floor_div(month - 1, 12);
    month = month - 1 - floor_div(month - 1, 12) * 12 + 1;
    return days_from_date(year, month, 1) + SERIAL_1970 + (day - 1);
}

/**
 * fbc's TIMESERIAL: the fraction of a day a time is, each part added as
 * fbc adds them.
 *
 * @param hour    the hours
 * @param minute  the minutes
 * @param second  the seconds
 * @return        the fraction, more than a day for more than 24 hours
 */
static double time_serial(int64_t hour, int64_t minute, int64_t second) {
    return (double)hour / 24.0 + (double)minute / (24.0 * 60.0) + (double)second / 86400.0;
}

/**
 * The serial number of a date and time of day, as fbc's NOW and
 * FILEDATETIME make it.
 *
 * @param c  the date and time
 * @return   the serial number
 */
double datetime_serial(const kernal_clock_t *c) {
    return (double)datetime_date_serial(c->year, c->month, c->day)
           + time_serial(c->hour, c->minute, c->second);
}

/**
 * The whole days of a serial number, rounded down, kept where a whole
 * number holds them.
 *
 * @param serial  the serial number
 * @return        the days
 */
static int64_t whole_days(double serial) {
    double days = number_floor(serial);
    return (int64_t)(days > SERIAL_MOST ? SERIAL_MOST : days < -SERIAL_MOST ? -SERIAL_MOST : days);
}

/**
 * The date of a serial number (Howard Hinnant's civil_from_days), as
 * fbc's fb_hDateDecodeSerial finds it.
 *
 * @param serial  the serial number; its fraction does not count
 * @param parts   gets the year, month and day
 */
static void decode_date(double serial, datetime_parts_t *parts) {
    int64_t z    = whole_days(serial) - SERIAL_1970 + 719468;
    int64_t era  = floor_div(z, 146097);
    int64_t doe  = z - era * 146097;
    int64_t yoe  = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t doy  = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp   = (5 * doy + 2) / 153;
    int64_t m    = mp < 10 ? mp + 3 : mp - 9;
    parts->day   = (int32_t)(doy - (153 * mp + 2) / 5 + 1);
    parts->month = (int32_t)m;
    parts->year  = (int32_t)(yoe + era * 400 + (m <= 2));
}

/**
 * The time of day of a serial number, as fbc's fb_hTimeDecodeSerial finds
 * it: a hair (1e-9 days) added against rounding. Before 30 December 1899
 * the fraction counts back from midnight; QB counted the first day before
 * it (between 0 and -1) forward, which HOUR, MINUTE and SECOND do (qb).
 *
 * @param serial  the serial number
 * @param qb      true for QB's way with the day before 0
 * @param parts   gets the hour, minute and second
 */
static void decode_time(double serial, bool qb, datetime_parts_t *parts) {
    double whole = number_fix(serial);
    double t     = serial - whole;
    if (t < 0) {
        t = qb && whole == 0 ? -t : t + 1.0;
    }
    t += 0.000000001;
    t *= 24.0;
    parts->hour   = (int32_t)t;
    t             = (t - parts->hour) * 60.0;
    parts->minute = (int32_t)t;
    t             = (t - parts->minute) * 60.0;
    parts->second = (int32_t)t;
}

/**
 * The date and time of a serial number, as fbc's DAY, MONTH, YEAR, HOUR,
 * MINUTE and SECOND give them (the time QB's way).
 *
 * @param serial  the serial number
 * @param parts   gets them
 */
void datetime_decode(double serial, datetime_parts_t *parts) {
    decode_date(serial, parts);
    decode_time(serial, true, parts);
}

/**
 * fbc's WEEKDAY: the day of the week of a serial number, 1 for the first
 * day of the week (by default, and for 0, Sunday) to 7, worked out as fbc
 * works it out for any first day.
 *
 * @param serial  the serial number
 * @param first   the first day of the week, 1 Sunday to 7 Saturday
 * @return        the day
 */
static int32_t weekday(double serial, int32_t first) {
    int32_t day = (int32_t)((whole_days(serial) - 1) % 7) + 1;
    day -= (first == 0 ? 1 : first) - 1;
    if (day < 1) {
        day += 7;
    } else if (day > 7) {
        day -= 7;
    }
    return day;
}

/**
 * The day of the week of a serial number, 1 for Sunday to 7, as fbc's
 * FORMAT names it.
 *
 * @param serial  the serial number
 * @return        the day
 */
int32_t datetime_weekday(double serial) {
    return weekday(serial, 1);
}

/**
 * A day of the week's English name.
 *
 * @param day  1 for Sunday to 7
 * @return     the name
 */
const char *datetime_day_name(int32_t day) {
    static const char *const days[7] = { "Sunday",   "Monday", "Tuesday", "Wednesday",
                                         "Thursday", "Friday", "Saturday" };
    return days[day - 1];
}

/**
 * The serial number of the start of a year's first week, by fbc's rules
 * for which week is first: the one with 1 January (1, and 0), the first
 * with four days of the year (2), or the first whole one (3).
 *
 * @param year   the year
 * @param rule   which week is first
 * @param first  the first day of the week
 * @return       the serial number
 */
static double first_week(int64_t year, int32_t rule, int32_t first) {
    double  start = (double)datetime_date_serial(year, 1, 1);
    double  begin = start - (weekday(start, first) - 1);
    int32_t days  = (int32_t)((begin + 7.0) - start);
    if ((rule == 2 && days < 4) || (rule == 3 && days < 7)) {
        begin += 7.0;
    }
    return begin;
}

/**
 * The week of the year a serial number is in, counted from a year's first
 * week, as fbc counts it: negative before it.
 *
 * @param year    the year counted from
 * @param serial  the serial number
 * @param rule    which week is first (first_week)
 * @param first   the first day of the week
 * @return        the week
 */
static int32_t week_of_year(int64_t year, double serial, int32_t rule, int32_t first) {
    double days = number_floor(serial - first_week(year, rule, first));
    double sign = days < 0 ? -1.0 : 1.0;
    return (int32_t)(days / 7.0 + sign);
}

/**
 * The interval a string names, as fbc compares it: exactly, up to its
 * first NUL ("yyyy", "q", "m", "y", "d", "w", "ww", "h", "n", "s").
 *
 * @param in    the interpreter
 * @param node  the string's expression
 * @return      the interval, IV_NONE for none
 */
static interval_t interval_of(interp_t *in, const ast_node_t *node) {
    basic_string_t *s    = eval_string(in, node);
    const char     *text = string_text(s);
    interval_t      iv   = IV_NONE;
    for (uint32_t i = 0; s && i < INTERVAL_COUNT && iv == IV_NONE; i++) {
        if (strcmp(text, intervals[i]) == 0) {
            iv = (interval_t)(i + 1);
        }
    }
    string_release(in->heap, s);
    return iv;
}

/**
 * The value of an argument fbc takes as a LONG: rounded, its low 32 bits.
 *
 * @param in        the interpreter
 * @param node      the BUILTIN
 * @param index     the argument's place, from 0
 * @param fallback  its value when left out
 * @return          the value
 */
static int32_t long_argument(interp_t *in, const ast_node_t *node, uint32_t index,
                             int32_t fallback) {
    const ast_node_t *arg = argument(node, index);
    return arg ? (int32_t)numeric_wrap(eval_integer(in, arg), TOK_LONG) : fallback;
}

/**
 * The value of an argument fbc takes as a DOUBLE.
 *
 * @param in     the interpreter
 * @param node   the BUILTIN
 * @param index  the argument's place, from 0
 * @return       the value
 */
static double double_argument(interp_t *in, const ast_node_t *node, uint32_t index) {
    return eval_number(in, argument(node, index));
}

/**
 * Sets ERR as the functions that check their arguments set it: 0, or
 * ILLEGAL FUNCTION CALL.
 *
 * @param in  the interpreter
 * @param ok  true if they were right
 */
static void set_err(interp_t *in, bool ok) {
    in->err = ok ? 0 : basic_error_number(BASIC_ERR_ILLEGAL_FUNCTION_CALL);
}

/**
 * DATEVALUE(text), TIMEVALUE(text) and ISDATE(text): a date's serial
 * number, a time's fraction of a day, or whether there is a date, read
 * from text (datetime_parse). DATEVALUE and TIMEVALUE set ERR, to ILLEGAL
 * FUNCTION CALL and 0 when there is none.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the value
 */
static cell_t value_of_text(interp_t *in, const ast_node_t *node) {
    basic_string_t  *s     = eval_string(in, argument(node, 0));
    datetime_parts_t parts = { 0 };
    bool             time  = node->op == TOK_TIMEVALUE;
    bool             found = datetime_parse(s, &parts, !time, time);
    string_release(in->heap, s);
    if (node->op == TOK_ISDATE) {
        return cell_whole(TOK_LONG, found ? -1 : 0);
    }
    set_err(in, found);
    if (time) {
        return cell_number(found ? time_serial(parts.hour, parts.minute, parts.second) : 0);
    }
    int64_t serial = found ? datetime_date_serial(parts.year, parts.month, parts.day) : 0;
    return cell_whole(TOK_LONG, numeric_wrap(serial, TOK_LONG));
}

/**
 * YEAR, MONTH, DAY, HOUR, MINUTE and SECOND of a serial number, and
 * WEEKDAY(serial [, first day of the week]).
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the part, a LONG
 */
static cell_t part_of_serial(interp_t *in, const ast_node_t *node) {
    double           serial = double_argument(in, node, 0);
    datetime_parts_t p;
    decode_date(serial, &p);
    int32_t r = node->op == TOK_YEAR ? p.year : node->op == TOK_MONTH ? p.month : p.day;
    if (node->op == TOK_HOUR || node->op == TOK_MINUTE || node->op == TOK_SECOND) {
        decode_time(serial, true, &p);
        r = node->op == TOK_HOUR ? p.hour : node->op == TOK_MINUTE ? p.minute : p.second;
    }
    if (node->op == TOK_WEEKDAY) {
        r = weekday(serial, long_argument(in, node, 1, 0));
    }
    return cell_whole(TOK_LONG, r);
}

/**
 * Moves a date by whole months, as DATEADD does for years, quarters and
 * months: the month carried into the year, the day kept within the month.
 *
 * @param p       the date
 * @param months  how many months on
 */
static void add_months(datetime_parts_t *p, int64_t months) {
    int64_t month = p->month + months;
    int64_t carry = month < 1 ? (month - 12) / 12 : (month - 1) / 12;
    p->year       = (int32_t)(p->year + carry);
    p->month      = (int32_t)(month - carry * 12);
    int32_t most  = datetime_days_in_month(p->month, p->year);
    p->day        = p->day > most ? most : p->day;
}

/**
 * DATEADD(interval, number, serial): a serial number moved on by a whole
 * number (the number cut toward 0) of an interval, as fbc's fb_DateAdd:
 * the date and the time of day taken apart, the interval added, and put
 * together again (to whole seconds). An interval that is none is ILLEGAL
 * FUNCTION CALL in ERR, the serial number put together unmoved.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the serial number, a DOUBLE
 */
static cell_t date_add(interp_t *in, const ast_node_t *node) {
    interval_t iv     = interval_of(in, argument(node, 0));
    double     count  = number_fix(double_argument(in, node, 1));
    double     serial = double_argument(in, node, 2);
    int64_t    n = count >= -2147483648.0 && count < 2147483648.0 ? (int64_t)count : -2147483648LL;
    datetime_parts_t p;
    decode_time(serial, false, &p);
    decode_date(serial, &p);
    set_err(in, iv != IV_NONE);

    /* The interval added to its part; days and times carry over by
     * themselves when the serial number is put together. */
    int64_t day = p.day, hour = p.hour, minute = p.minute, second = p.second;
    if (iv == IV_YEAR || iv == IV_QUARTER || iv == IV_MONTH) {
        add_months(&p, iv == IV_YEAR ? n * 12 : iv == IV_QUARTER ? n * 3 : n);
        day = p.day;
    }
    day += iv == IV_DAY_OF_YEAR || iv == IV_DAY || iv == IV_WEEKDAY ? n : iv == IV_WEEK ? n * 7 : 0;
    hour += iv == IV_HOUR ? n : 0;
    minute += iv == IV_MINUTE ? n : 0;
    second += iv == IV_SECOND ? n : 0;
    return cell_number((double)datetime_date_serial(p.year, p.month, day)
                       + time_serial(hour, minute, second));
}

/**
 * The part of a serial number an interval names, as DATEPART gives it.
 *
 * @param iv      the interval, not IV_NONE
 * @param serial  the serial number
 * @param first   the first day of the week
 * @param rule    which week is the year's first (first_week)
 * @return        the part
 */
static int32_t part_named(interval_t iv, double serial, int32_t first, int32_t rule) {
    datetime_parts_t p;
    decode_date(serial, &p);
    if (iv == IV_HOUR || iv == IV_MINUTE || iv == IV_SECOND) {
        decode_time(serial, false, &p);
        return iv == IV_HOUR ? p.hour : iv == IV_MINUTE ? p.minute : p.second;
    }
    if (iv == IV_WEEK) {
        int32_t week = week_of_year(p.year, serial, rule, first);
        return week < 0 ? week_of_year(p.year - 1, serial, rule, first) : week;
    }
    switch (iv) {
    case IV_YEAR:
        return p.year;
    case IV_QUARTER:
        return (p.month - 1) / 3 + 1;
    case IV_MONTH:
        return p.month;
    case IV_DAY_OF_YEAR:
        return (int32_t)(datetime_date_serial(p.year, p.month, p.day)
                         - datetime_date_serial(p.year, 1, 1) + 1);
    case IV_WEEKDAY:
        return weekday(serial, first);
    default:
        return p.day;
    }
}

/**
 * DATEPART(interval, serial [, first day of the week [, first week of the
 * year]]): one part of a serial number; an interval that is none gives 0
 * and ILLEGAL FUNCTION CALL in ERR.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the part, a LONG
 */
static cell_t date_part(interp_t *in, const ast_node_t *node) {
    interval_t iv     = interval_of(in, argument(node, 0));
    double     serial = double_argument(in, node, 1);
    int32_t    first  = long_argument(in, node, 2, 0);
    int32_t    rule   = long_argument(in, node, 3, 0);
    set_err(in, iv != IV_NONE);
    return cell_whole(TOK_LONG, iv == IV_NONE ? 0 : part_named(iv, serial, first, rule));
}

/**
 * The weeks DATEDIFF counts between two serial numbers ("ww"), or ("w")
 * the same less one where the later one's weekday comes before the
 * earlier one's, as fbc counts them: by week of the year, from the first
 * one's year.
 *
 * @param iv     IV_WEEK or IV_WEEKDAY
 * @param a      the first serial number
 * @param b      the second
 * @param first  the first day of the week
 * @param rule   which week is the year's first (first_week)
 * @return       the weeks
 */
static int64_t weeks_between(interval_t iv, double a, double b, int32_t first, int32_t rule) {
    datetime_parts_t p;
    decode_date(a, &p);
    int64_t from = week_of_year(p.year, a, rule, first);
    int64_t to   = week_of_year(p.year, b, rule, first);
    from -= from > 0;
    to -= to > 0;
    int64_t weeks = to - from;
    if (iv == IV_WEEKDAY) {
        double lo = a > b ? b : a, hi = a > b ? a : b;
        if (weekday(lo, first) > weekday(hi, first)) {
            weeks += a > b ? 1 : -1;
        }
    }
    return weeks;
}

/**
 * The hours, minutes or seconds DATEDIFF counts between two serial
 * numbers: of the difference, its whole days and its time of day.
 *
 * @param iv  IV_HOUR, IV_MINUTE or IV_SECOND
 * @param a   the first serial number
 * @param b   the second
 * @return    the count
 */
static int64_t time_between(interval_t iv, double a, double b) {
    double           span = b - a;
    datetime_parts_t p;
    decode_time(span, false, &p);
    double count = p.hour + number_floor(span) * 24.0;
    if (iv != IV_HOUR) {
        count = p.minute + count * 60.0;
    }
    if (iv == IV_SECOND) {
        count = p.second + count * 60.0;
    }
    return (int64_t)count;
}

/**
 * DATEDIFF(interval, serial1, serial2 [, first day of the week [, first
 * week of the year]]): how many intervals from the first serial number to
 * the second, as fbc's fb_DateDiff counts them; an interval that is none
 * gives 0 and ILLEGAL FUNCTION CALL in ERR.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the count, a LONGINT
 */
static cell_t date_diff(interp_t *in, const ast_node_t *node) {
    interval_t iv    = interval_of(in, argument(node, 0));
    double     a     = double_argument(in, node, 1);
    double     b     = double_argument(in, node, 2);
    int32_t    first = long_argument(in, node, 3, 0);
    int32_t    rule  = long_argument(in, node, 4, 0);
    set_err(in, iv != IV_NONE);

    datetime_parts_t pa, pb;
    decode_date(a, &pa);
    decode_date(b, &pb);
    int64_t months = (int64_t)(pb.month - pa.month) + (int64_t)(pb.year - pa.year) * 12;
    int64_t r      = 0;
    if (iv == IV_YEAR) {
        r = pb.year - pa.year;
    } else if (iv == IV_QUARTER || iv == IV_MONTH) {
        r = iv == IV_QUARTER ? months / 3 : months;
    } else if (iv == IV_DAY_OF_YEAR || iv == IV_DAY) {
        r = whole_days(b) - whole_days(a);
    } else if (iv == IV_WEEK || iv == IV_WEEKDAY) {
        r = weeks_between(iv, a, b, first, rule);
    } else if (iv != IV_NONE) {
        r = time_between(iv, a, b);
    }
    return cell_whole(TOK_LONGINT, r);
}

/**
 * NOW: the clock's date and time as a serial number.
 *
 * @param in  the interpreter
 * @return    the serial number, a DOUBLE
 */
static cell_t now(interp_t *in) {
    kernal_clock_t c;
    in->io->clock(in->io, &c);
    return cell_number(datetime_serial(&c));
}

/**
 * Calls one of datetime.bi's functions that give a number.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      its value, of the type fbc gives it
 */
cell_t datetime_function(interp_t *in, const ast_node_t *node) {
    switch (node->op) {
    case TOK_DATESERIAL: {
        int64_t serial =
            datetime_date_serial(long_argument(in, node, 0, 0), long_argument(in, node, 1, 0),
                                 long_argument(in, node, 2, 0));
        return cell_whole(TOK_LONG, numeric_wrap(serial, TOK_LONG));
    }
    case TOK_TIMESERIAL:
        return cell_number(time_serial(long_argument(in, node, 0, 0), long_argument(in, node, 1, 0),
                                       long_argument(in, node, 2, 0)));
    case TOK_DATEVALUE:
    case TOK_TIMEVALUE:
    case TOK_ISDATE:
        return value_of_text(in, node);
    case TOK_DATEADD:
        return date_add(in, node);
    case TOK_DATEPART:
        return date_part(in, node);
    case TOK_DATEDIFF:
        return date_diff(in, node);
    case TOK_NOW:
        return now(in);
    default:
        return part_of_serial(in, node);
    }
}

/**
 * MONTHNAME(month [, abbreviate]) and WEEKDAYNAME(day [, abbreviate [,
 * first day of the week]]): a month's or a day's name in English, its
 * first three letters if abbreviated. A month or day out of range, or a
 * first day of the week, is "" with ILLEGAL FUNCTION CALL in ERR.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the name, a new string
 */
basic_string_t *datetime_name(interp_t *in, const ast_node_t *node) {
    int32_t n     = long_argument(in, node, 0, 0);
    bool    brief = long_argument(in, node, 1, 0) != 0;
    int32_t first = long_argument(in, node, 2, 0);
    bool    month = node->op == TOK_MONTHNAME;
    bool    ok    = month ? n >= 1 && n <= 12 : n >= 1 && n <= 7 && first >= 0 && first <= 7;
    set_err(in, ok);
    if (!ok) {
        return NULL;
    }

    /* The day counted from the first day of the week. */
    n += month ? 0 : (first == 0 ? 1 : first) - 1;
    n -= !month && n > 7 ? 7 : 0;
    const char *name = month ? datetime_month_name(n) : datetime_day_name(n);
    return string_new(in->heap, name, brief ? 3 : strlen(name), node->line);
}
