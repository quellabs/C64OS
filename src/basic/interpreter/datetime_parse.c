/*
 * Reading a date or a time of day from text, for datetime.bi's DATEVALUE,
 * TIMEVALUE and ISDATE, by the rules of FreeBASIC's run-time library
 * (rtlib time_parsedate.c, time_parsetime.c, time_parsedatetime.c) without
 * a locale: dates are written month first (fbc's "MM/dd/yyyy"), months
 * named in English.
 *
 * A date is "m/d/y", "m-d-y" or "m.d.y" (the same divider twice), "d
 * Month[,] y", "d. Month y" or "Month d, y", a month named in full or
 * shortened to three letters (and a dot), its case as written here. A
 * year of two digits is in the 1900s. A time is "h:m[:s]" with an
 * optional AM or PM, or "h AM" / "h PM". Text may hold a date and a time
 * in either order, a comma between them, and spaces around them.
 */
#include "basic/interpreter/runtime.h"
#include "lib/lib.h"

#define LONG_MOST  2147483647LL /* strtol's clamp where fbc runs (a 32-bit long) */
#define LONG_LEAST (-2147483647LL - 1)

static const char *const month_names[12] = { "January",   "February", "March",    "April",
                                             "May",       "June",     "July",     "August",
                                             "September", "October",  "November", "December" };

/**
 * A month's name in English.
 *
 * @param month  the month, 1 to 12
 * @return       its name
 */
const char *datetime_month_name(int32_t month) {
    return month_names[month - 1];
}

/**
 * Whether a character is white space, as C's isspace in its own locale.
 *
 * @param c  the character
 * @return   true for a space, tab, line feed, vertical tab, form feed or
 *           carriage return
 */
static bool is_space(char c) {
    return c == ' ' || (c >= '\t' && c <= '\r');
}

/**
 * Whether a character is a letter, as C's isalpha in its own locale.
 *
 * @param c  the character
 * @return   true for A to Z and a to z
 */
static bool is_letter(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

/**
 * Passes over white space.
 *
 * @param text  where to start, in text ended by a NUL
 * @return      the first character that is no white space
 */
static const char *skip_spaces(const char *text) {
    while (is_space(*text)) {
        text++;
    }
    return text;
}

/**
 * Reads a whole number as C's strtol does in base 10: white space, a sign,
 * then digits, clamped to a 32-bit long as where fbc was built.
 *
 * @param text  where to start, in text ended by a NUL
 * @param end   gets where the number ends; text itself if there is none
 * @return      the number, 0 if there is none
 */
static int32_t read_number(const char *text, const char **end) {
    const char *at       = skip_spaces(text);
    bool        negative = *at == '-';
    at += *at == '-' || *at == '+';

    /* Without a digit there is no number, and nothing is read. */
    int64_t value = 0;
    if (*at < '0' || *at > '9') {
        *end = text;
        return 0;
    }
    while (*at >= '0' && *at <= '9') {
        value = value > LONG_MOST ? value : value * 10 + (*at++ - '0');
    }
    *end  = at;
    value = negative ? -value : value;
    return (int32_t)(value > LONG_MOST ? LONG_MOST : value < LONG_LEAST ? LONG_LEAST : value);
}

/**
 * The month whose name the text starts with, in full or (short) its first
 * three letters, as fbc's fb_hIsMonth matches it: the name, or as much of
 * it as the text holds, not followed by a letter. A dot may follow a
 * short name.
 *
 * @param text    where to look, in text ended by a NUL
 * @param length  how much text there is from there on
 * @param short_  true to look for the short names
 * @param end     gets where the name ends
 * @return        the month, 1 to 12, or 0 for none
 */
static int32_t month_named(const char *text, uint64_t length, bool short_, const char **end) {
    for (int32_t month = 1; month <= 12; month++) {
        const char *name = month_names[month - 1];
        uint64_t    full = short_ ? 3 : strlen(name);
        uint64_t    some = length < full ? length : full;
        if (memcmp(text, name, some) != 0 || (length > some && is_letter(text[some]))) {
            continue;
        }
        *end = text + some + (short_ && text[some] == '.');
        return month;
    }
    *end = text;
    return 0;
}

/**
 * The month whose name the text starts with, full names tried first
 * (fbc's fb_hFindMonth).
 *
 * @param text    where to look, in text ended by a NUL
 * @param length  how much text there is from there on
 * @param end     gets where the name ends
 * @return        the month, 1 to 12, or 0 for none
 */
static int32_t find_month(const char *text, uint64_t length, const char **end) {
    int32_t month = month_named(text, length, false, end);
    return month ? month : month_named(text, length, true, end);
}

/* What reading a date has found so far. */
typedef struct {
    const char *start;  /* the text */
    uint64_t    length; /* how long it is */
    const char *at;     /* how far it is read */
    int32_t     day, month, year;
} date_read_t;

/**
 * Reads the year at the end of a date. A year of two characters is in
 * the 1900s, its sign counted as fbc counts it, the white space before it
 * not: fbc counts that after "Month d," ("Dec 31, 99" is the year 99
 * there), a bug not copied.
 *
 * @param d  the date read so far
 * @return   the number of characters the year took, 0 for no year
 */
static uint64_t read_year(date_read_t *d) {
    const char *from = skip_spaces(d->at);
    const char *end;
    d->year = read_number(from, &end);
    d->at   = end;
    return (uint64_t)(end - from);
}

/**
 * Ends a date with its year (read_year), and checks the day fits the
 * month. A short date's two numbers before the year are month and day, in
 * that order, as fbc's date format without a locale has them: they are
 * swapped into place and checked first.
 *
 * @param d           the date read so far, before the year
 * @param short_form  true for a short date, its first number in day and
 *                    its second in month
 * @return            true if the date is whole and right
 */
static bool end_date(date_read_t *d, bool short_form) {
    uint64_t size = read_year(d);
    if (size == 0) {
        return false;
    }
    if (short_form) {
        int32_t first = d->day;
        d->day        = d->month;
        d->month      = first;
        if (d->day < 1 || d->month < 1 || d->month > 12) {
            return false;
        }
    }
    d->year += size == 2 ? 1900 : 0;
    return d->day <= datetime_days_in_month(d->month, d->year);
}

/**
 * Reads a date that starts with a month's name: "Month d, y".
 *
 * @param d      the date read so far, at the end of the name
 * @param month  the month
 * @return       true if it is one
 */
static bool month_first(date_read_t *d, int32_t month) {
    const char *end;
    d->month = month;
    d->day   = read_number(d->at, &end);
    if (d->day <= 0) {
        return false;
    }
    d->at = skip_spaces(end);
    if (*d->at != ',') {
        return false;
    }
    d->at++;
    return end_date(d, false);
}

/**
 * Reads the rest of a short date, "m/d/y": its second number and the
 * divider after it, then its year (end_date).
 *
 * @param d        the date read so far, after its first divider; day
 *                 holds the first number
 * @param divider  the first divider, which must come again
 * @return         true if it is one
 */
static bool short_date(date_read_t *d, char divider) {
    const char *end;
    d->month = read_number(skip_spaces(d->at), &end);
    if (end == skip_spaces(d->at)) {
        return false;
    }
    d->at = skip_spaces(end);
    if (*d->at != divider) {
        return false;
    }
    d->at++;
    return end_date(d, true);
}

/**
 * Reads the rest of a long date, "d Month[,] y": the month's name, an
 * optional comma, and the year. The day is not checked to be 1 or more,
 * as fbc does not.
 *
 * @param d  the date read so far, after the day (and a dot)
 * @return   true if it is one
 */
static bool long_date(date_read_t *d) {
    const char *end;
    int32_t     month = find_month(d->at, d->length - (uint64_t)(d->at - d->start), &end);
    if (month == 0) {
        return false;
    }
    d->month = month;
    d->at    = skip_spaces(end);
    d->at += *d->at == ',';
    return end_date(d, false);
}

/**
 * Reads a date that starts with a number: short ("m/d/y") or long ("d
 * Month y", "d. Month y").
 *
 * @param d  the date read so far, at its first number
 * @return   true if it is one
 */
static bool day_first(date_read_t *d) {
    const char *end;
    d->day = read_number(d->at, &end);
    if (end == d->at) {
        return false;
    }
    d->at = skip_spaces(end);

    /* A dot divides a short date, unless a month's name follows it. */
    char divider = *d->at;
    if (divider == '.') {
        d->at = skip_spaces(d->at + 1);
        const char *name;
        if (find_month(d->at, d->length - (uint64_t)(d->at - d->start), &name) != 0) {
            return long_date(d);
        }
        return short_date(d, divider);
    }
    if (divider == '-' || divider == '/') {
        d->at++;
        return short_date(d, divider);
    }
    return long_date(d);
}

/**
 * Reads a date at the start of text (fbc's fb_hDateParse).
 *
 * @param text    the text, ended by a NUL
 * @param length  how long it is
 * @param parts   gets the day, month and year if there is a date
 * @param end     gets where the date ends
 * @return        true if there is one
 */
static bool read_date(const char *text, uint64_t length, datetime_parts_t *parts,
                      const char **end) {
    date_read_t d = { .start = text, .length = length, .at = skip_spaces(text) };
    const char *name;
    int32_t     month = find_month(d.at, length - (uint64_t)(d.at - text), &name);
    bool        found;
    if (month != 0) {
        d.at  = name;
        found = month_first(&d, month);
    } else {
        found = day_first(&d);
    }
    if (found) {
        parts->day   = d.day;
        parts->month = d.month;
        parts->year  = d.year;
        *end         = d.at;
    }
    return found;
}

/**
 * Reads AM or PM after a time (fbc's fb_hCheckAMPM): "A", "AM", "P" or
 * "PM" in either case, not followed by a letter, with the white space
 * around it.
 *
 * @param text  where to look, in text ended by a NUL
 * @param end   gets where it ends
 * @return      1 for AM, 2 for PM, 0 for neither
 */
static int32_t am_pm(const char *text, const char **end) {
    const char *at   = skip_spaces(text);
    char        c    = *at;
    int32_t     half = c == 'a' || c == 'A' ? 1 : c == 'p' || c == 'P' ? 2 : 0;
    if (half == 0) {
        return 0;
    }
    at++;
    if (*at == 'm' || *at == 'M') {
        at++;
    } else if (*at != '\0') {
        return 0;
    }
    if (is_letter(*at)) {
        return 0;
    }
    *end = skip_spaces(at);
    return half;
}

/**
 * Reads the minutes and seconds of a time after its first colon.
 *
 * @param at     where the minutes start; gets where the time ends
 * @param parts  gets the minute and second
 * @return       true if they are there and fit
 */
static bool read_minutes(const char **at, datetime_parts_t *parts) {
    const char *end;
    parts->minute = read_number(*at, &end);
    if (parts->minute < 0 || parts->minute >= 60 || end == *at) {
        return false;
    }
    *at = skip_spaces(end);
    if (**at != ':') {
        return true;
    }
    const char *from = *at + 1;
    parts->second    = read_number(from, &end);
    if (end == from || parts->second < 0 || parts->second > 59) {
        return false;
    }
    *at = end;
    return true;
}

/**
 * Reads a time of day at the start of text (fbc's fb_hTimeParse).
 *
 * @param text   the text, ended by a NUL
 * @param parts  gets the hour, minute and second if there is a time
 * @param end    gets where the time ends
 * @return       true if there is one
 */
static bool read_time(const char *text, datetime_parts_t *parts, const char **end) {
    datetime_parts_t t = { 0 };
    const char      *at;
    t.hour = read_number(text, &at);
    if (t.hour < 0 || t.hour >= 24 || at == text) {
        return false;
    }

    /* Hours and minutes, or an hour from 1 to 12 with AM or PM. */
    bool    twelve = t.hour >= 1 && t.hour <= 12;
    int32_t half   = 0;
    at             = skip_spaces(at);
    if (*at == ':') {
        at++;
        if (!read_minutes(&at, &t)) {
            return false;
        }
        half = twelve ? am_pm(at, &at) : 0;
    } else if (!twelve || (half = am_pm(at, &at)) == 0) {
        return false;
    }

    /* 12 AM is midnight, 1 PM is 13. */
    if (half == 1 && t.hour == 12) {
        t.hour = 0;
    } else if (half == 2 && t.hour != 12) {
        t.hour += 12;
    }
    parts->hour   = t.hour;
    parts->minute = t.minute;
    parts->second = t.second;
    *end          = at;
    return true;
}

/**
 * Passes over the white space and the optional comma between a date and a
 * time.
 *
 * @param text  where to start, in text ended by a NUL
 * @return      where the second part may start
 */
static const char *between(const char *text) {
    text = skip_spaces(text);
    return text + (*text == ',');
}

/**
 * Reads a date, a time of day, or both in either order from text, as
 * fbc's fb_DateTimeParse does: nothing but white space may follow. The
 * white space and comma after the first part are passed over whether a
 * second part follows or not.
 *
 * @param s          the text; NULL is ""
 * @param parts      gets what is found
 * @param want_date  true if a date must be there
 * @param want_time  true if a time must be there
 * @return           true if what is wanted is there
 */
bool datetime_parse(const basic_string_t *s, datetime_parts_t *parts, bool want_date,
                    bool want_time) {
    if (!s) {
        return false; /* fbc's "" has no text at all */
    }
    const char *text   = string_text(s);
    uint64_t    length = string_length(s);
    const char *at;
    bool        found;
    if (read_date(text, length, parts, &at)) {
        at    = between(at);
        found = read_time(at, parts, &at) || !want_time;
    } else if (read_time(text, parts, &at)) {
        at    = between(at);
        found = read_date(at, length - (uint64_t)(at - text), parts, &at) || !want_date;
    } else {
        return false;
    }

    /* After what is read, white space only, up to the first NUL. */
    while (found && *at) {
        found = is_space(*at++);
    }
    return found;
}
