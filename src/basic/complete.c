/*
 * Completing names with TAB at READY. (complete.h).
 */
#include "basic/complete.h"
#include "lib/wildcard.h"

/* The name being typed, and what kind of names fit it. */
typedef struct {
    const char *name;      /* the name so far, perhaps after a directory */
    bool        dirs_only; /* only directories fit (@CD, @MD, @RD) */
} word_t;

/* The names in a directory that fit what was typed, one after another. */
typedef struct {
    basic_io_t *io;
    int64_t     handle;    /* the directory, open */
    const char *start;     /* what the names start with */
    uint32_t    length;    /* its length */
    bool        dirs_only; /* only directories fit */
    bool        lower;     /* the last letter typed was a small one */
} scan_t;

/**
 * Skips spaces.
 *
 * @param p  the text
 * @return   the first character that is not a space
 */
static const char *skip_spaces(const char *p) {
    while (*p == ' ') {
        p++;
    }
    return p;
}

/**
 * The length of a text.
 *
 * @param text  the text
 * @return      its length, without the NUL
 */
static uint32_t length_of(const char *text) {
    uint32_t n = 0;
    while (text[n]) {
        n++;
    }
    return n;
}

/**
 * Reads a wedge command up to its value: $, or a word of letters, of which
 * CD, MD and RD take directories and S, T, R and C files (wedge.c reads
 * them so).
 *
 * @param p          after the @, its spaces and quote
 * @param dirs_only  receives whether only directories fit
 * @return           just after the command, or NULL if it takes no names
 */
static const char *wedge_command(const char *p, bool *dirs_only) {
    const char *start = p;
    if (*p == '$') {
        *dirs_only = false;
        return p + 1;
    }
    while (wildcard_upper(*p) >= 'A' && wildcard_upper(*p) <= 'Z') {
        p++;
    }

    /* Two letters and D are CD, MD and RD; else the first letter counts. */
    char first = wildcard_upper(*start);
    bool two   = p - start == 2 && wildcard_upper(start[1]) == 'D'
                 && (first == 'C' || first == 'M' || first == 'R');
    bool names =
        two || (p > start && (first == 'S' || first == 'T' || first == 'R' || first == 'C'));
    *dirs_only = two;

    /* A value is cut off from the word by a space, a drive's 0 or a colon. */
    return names && (*p == ' ' || *p == '0' || *p == ':') ? p : NULL;
}

/**
 * Finds the name being typed in a wedge command: the last of its value's
 * names, after a ',' (@S:A,B) or '=' (@R:NEW=OLD).
 *
 * @param p     just after the @
 * @param word  receives the name and whether only directories fit
 * @return      true if the command takes names
 */
static bool wedge_word(const char *p, word_t *word) {
    p = skip_spaces(p);
    if (*p == '"') {
        p = skip_spaces(p + 1);
    }
    p = wedge_command(p, &word->dirs_only);
    if (!p) {
        return false;
    }

    /* Spaces, a drive's 0 and a colon may come before the value. */
    p = skip_spaces(p);
    p += *p == '0';
    p += *p == ':';
    const char *name = p;
    for (; *p; p++) {
        name = *p == ',' || *p == '=' ? p + 1 : name;
    }
    word->name = skip_spaces(name);
    return true;
}

/**
 * Finds the name being typed in a line: in a wedge command, after / or ^,
 * or in a string left open (LOAD "GU).
 *
 * @param line  the line up to the cursor
 * @param word  receives the name and whether only directories fit
 * @return      true if a name is being typed
 */
static bool find_word(const char *line, word_t *word) {
    const char *p   = skip_spaces(line);
    word->dirs_only = false;
    if (*p == '@') {
        return wedge_word(p + 1, word);
    }
    if (*p == '/' || *p == '^') {
        word->name = skip_spaces(p + 1);
        return true;
    }

    /* Quotes open and close strings; the name is in the last one left open. */
    const char *open = NULL;
    for (; *p; p++) {
        if (*p == '"') {
            open = open ? NULL : p + 1;
        }
    }
    word->name = open;
    return open != NULL;
}

/**
 * Splits a name at its last '/': the directory to look in, and the start
 * of the names in it that fit.
 *
 * @param name       the name typed: "MA", "GAMES/MA", "/GAMES/MA" or the
 *                   wedge's "//GAMES/MA"
 * @param directory  receives the directory: "" for the current one, "/" for
 *                   the top
 * @return           the start of the names
 */
static const char *split(const char *name, char *directory) {
    if (name[0] == '/' && name[1] == '/') {
        name++; /* CMD's // for the top, as the wedge reads it */
    }
    uint32_t slash = 0, length = 0; /* just after the last '/', or 0 */
    for (; name[length]; length++) {
        slash = name[length] == '/' ? length + 1 : slash;
    }

    /* Up to the slash, or "/" for one at the start. */
    uint32_t n   = 0;
    uint32_t end = slash > 1 ? slash - 1 : slash;
    for (; n < end && n < KERNAL_NAME_MAX; n++) {
        directory[n] = name[n];
    }
    directory[n] = '\0';
    return name + slash;
}

/**
 * Starts going through the names that fit what a line is typing.
 *
 * @param s     receives the scan
 * @param io    the machine
 * @param line  the line up to the cursor
 * @return      true if a name is being typed and its directory is open
 */
static bool scan_open(scan_t *s, basic_io_t *io, const char *line) {
    word_t w;
    char   directory[KERNAL_NAME_MAX + 1];
    if (!find_word(line, &w)) {
        return false;
    }

    s->io        = io;
    s->start     = split(w.name, directory);
    s->length    = length_of(s->start);
    s->dirs_only = w.dirs_only;
    s->lower     = false;
    s->handle    = io->opendir(io, directory);

    /* Letters added follow the last one typed: small after a small one. */
    for (const char *c = w.name; *c; c++) {
        if (wildcard_upper(*c) >= 'A' && wildcard_upper(*c) <= 'Z') {
            s->lower = *c >= 'a';
        }
    }
    return s->handle >= 0;
}

/**
 * A letter of a name as TAB types it: in the case of the last one typed.
 *
 * @param s  the scan
 * @param c  the character
 * @return   the character, a letter in that case
 */
static char typed_case(const scan_t *s, char c) {
    char upper = wildcard_upper(c);
    return s->lower && upper >= 'A' && upper <= 'Z' ? (char)(upper - 'A' + 'a') : upper;
}

/**
 * Whether a directory's entry fits: not hidden or a system file, not "."
 * or "..", a directory if only those fit, and starting with what was
 * typed, in capitals or not.
 *
 * @param s     the scan
 * @param info  the entry
 * @return      true if it fits
 */
static bool fits(const scan_t *s, const kernal_file_info_t *info) {
    const char *name = info->name;
    if ((info->attributes & (KERNAL_ATTR_HIDDEN | KERNAL_ATTR_SYSTEM))
        || (s->dirs_only && !(info->attributes & KERNAL_ATTR_DIRECTORY))) {
        return false;
    }
    if (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'))) {
        return false;
    }

    /* A shorter name stops at its NUL, which no typed character matches. */
    for (uint32_t i = 0; i < s->length; i++) {
        if (wildcard_upper(name[i]) != wildcard_upper(s->start[i])) {
            return false;
        }
    }
    return true;
}

/**
 * The next name that fits.
 *
 * @param s     the scan
 * @param info  receives the entry
 * @return      true if there is one; false at the end
 */
static bool scan_next(scan_t *s, kernal_file_info_t *info) {
    while (s->io->readdir(s->io, s->handle, info) > 0) {
        if (fits(s, info)) {
            return true;
        }
    }
    return false;
}

/**
 * Finds what TAB adds to a line: the letters every name that fits goes on
 * with, in the case of the last letter typed, and a '/' if the one name
 * that fits is a directory's.
 *
 * @param io    the machine
 * @param line  the line up to the cursor
 * @param out   receives the names' count and the text to add
 * @return      true if a name is being typed, false if TAB has nothing to
 *              complete there (then out has no matches)
 */
bool complete_line(basic_io_t *io, const char *line, completion_t *out) {
    scan_t s;
    out->matches = 0;
    out->add[0]  = '\0';
    if (!scan_open(&s, io, line)) {
        return false;
    }

    /* The rest of the first name, cut to what each other one shares. */
    kernal_file_info_t info;
    uint32_t           shared = 0;
    bool               dir    = false;
    while (scan_next(&s, &info)) {
        const char *rest = info.name + s.length;
        uint32_t    i    = 0;
        for (; rest[i] && (out->matches == 0 || i < shared); i++) {
            if (out->matches == 0) {
                out->add[i] = typed_case(&s, rest[i]);
            } else if (wildcard_upper(rest[i]) != wildcard_upper(out->add[i])) {
                break;
            }
        }
        shared = i;
        dir    = (info.attributes & KERNAL_ATTR_DIRECTORY) != 0;
        out->matches++;
    }
    s.io->close(s.io, s.handle);

    /* One directory: on into it. */
    if (out->matches == 1 && dir) {
        out->add[shared++] = '/';
    }
    out->add[shared] = '\0';
    return true;
}

/**
 * Prints a name in capitals, a directory's with a '/' after it.
 *
 * @param io    the machine
 * @param info  the entry
 * @return      how many characters it took
 */
static uint32_t put_name(basic_io_t *io, const kernal_file_info_t *info) {
    char     text[KERNAL_NAME_MAX + 2];
    uint32_t n = 0;
    for (; info->name[n]; n++) {
        text[n] = wildcard_upper(info->name[n]);
    }
    if (info->attributes & KERNAL_ATTR_DIRECTORY) {
        text[n++] = '/';
    }
    io->write(io, text, n);
    return n;
}

/**
 * The longest of the names that fit, with a directory's '/'.
 *
 * @param io    the machine
 * @param line  the line up to the cursor
 * @return      its length; 0 if none fits
 */
static uint32_t longest(basic_io_t *io, const char *line) {
    scan_t             s;
    kernal_file_info_t info;
    uint32_t           most = 0;
    if (!scan_open(&s, io, line)) {
        return 0;
    }
    while (scan_next(&s, &info)) {
        uint32_t n = length_of(info.name) + ((info.attributes & KERNAL_ATTR_DIRECTORY) != 0);
        most       = n > most ? n : most;
    }
    io->close(io, s.handle);
    return most;
}

/**
 * Lists the names that fit what a line is typing, in columns as wide as
 * the longest, as many to a row as the screen has room for.
 *
 * @param io    the machine
 * @param line  the line up to the cursor
 */
void complete_list(basic_io_t *io, const char *line) {
    int      cols, rows;
    uint32_t width = longest(io, line) + 2;
    io->screen_size(io, &cols, &rows);
    uint32_t per_row = (uint32_t)cols / width > 0 ? (uint32_t)cols / width : 1;

    /* Spaces fill out a column only when another name follows on the row. */
    scan_t             s;
    kernal_file_info_t info;
    uint32_t           column = 0, used = 0;
    if (width == 2 || !scan_open(&s, io, line)) {
        return;
    }
    while (scan_next(&s, &info)) {
        if (column == per_row) {
            io->write(io, "\n", 1);
            column = 0;
        }
        for (; column > 0 && used < width; used++) {
            io->write(io, " ", 1);
        }
        used = put_name(io, &info);
        column++;
    }
    if (column > 0) {
        io->write(io, "\n", 1);
    }
    io->close(io, s.handle);
}
