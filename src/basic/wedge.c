/*
 * The wedge (wedge.h).
 */
#include "basic/wedge.h"
#include "lib/wildcard.h"

#define COMMAND_MAX (2 * KERNAL_NAME_MAX + 8) /* the longest command: two paths and more */

/* The drive status for each error a command can end in, numbered as
 * Commodore's drives number them (the 1541's manual, "DOS error
 * messages"), with the text of SIXTYFOUR's error where Commodore had none
 * that fits. */
static const struct {
    basic_error_code_t error;
    uint8_t            code;
    const char        *text;
} statuses[] = {
    { BASIC_ERR_DISK,                  20, "DISK ERROR"          },
    { BASIC_ERR_FILE_IS_READ_ONLY,     26, "WRITE PROTECT ON"    },
    { BASIC_ERR_ILLEGAL_FUNCTION_CALL, 32, "SYNTAX ERROR"        }, /* a path too long */
    { BASIC_ERR_BAD_FILE_NAME,         33, "SYNTAX ERROR"        },
    { BASIC_ERR_PATH_NOT_FOUND,        39, "PATH NOT FOUND"      },
    { BASIC_ERR_FILE_ALREADY_OPEN,     60, "WRITE FILE OPEN"     },
    { BASIC_ERR_FILE_NOT_FOUND,        62, "FILE NOT FOUND"      },
    { BASIC_ERR_FILE_ALREADY_EXISTS,   63, "FILE EXISTS"         },
    { BASIC_ERR_FILE_TYPE_MISMATCH,    64, "FILE TYPE MISMATCH"  },
    { BASIC_ERR_TOO_MANY_FILES,        70, "NO CHANNEL"          },
    { BASIC_ERR_DIRECTORY_NOT_EMPTY,   71, "DIRECTORY NOT EMPTY" },
    { BASIC_ERR_DIRECTORY_IN_USE,      71, "DIRECTORY IN USE"    },
    { BASIC_ERR_DISK_FULL,             72, "DISK FULL"           },
    { BASIC_ERR_DRIVE_NOT_READY,       74, "DRIVE NOT READY"     },
};

/**
 * Prints a number of two digits, as the status's fields are: "07".
 *
 * @param s      the session
 * @param value  the number, below 100
 */
static void put_two(session_t *s, uint32_t value) {
    char digits[2] = { (char)('0' + value / 10 % 10), (char)('0' + value % 10) };
    s->io->write(s->io, digits, 2);
}

/**
 * Prints the drive status as a drive gives it: code, text, track and
 * sector, "62, FILE NOT FOUND,00,00".
 *
 * @param s  the session
 */
static void put_status(session_t *s) {
    put_two(s, s->status.code);
    session_put(s, ", ");
    session_put(s, s->status.text);
    session_put(s, ",");
    put_two(s, s->status.track);
    session_put(s, ",00\n");
}

/**
 * Sets the drive status, and prints it unless it is 00, OK.
 *
 * @param s      the session
 * @param code   the status's number
 * @param text   its text
 * @param track  its third field: for 01, the number of files scratched
 */
static void set_status(session_t *s, uint8_t code, const char *text, uint8_t track) {
    s->status = (wedge_status_t){ code, track, text };
    if (code != 0) {
        put_status(s);
    }
}

/**
 * Sets the status a session starts with: 00, OK.
 *
 * @param s  the session
 */
void wedge_reset(session_t *s) {
    s->status = (wedge_status_t){ 0, 0, "OK" };
}

/**
 * Sets and prints the drive status for an error a command ended in, if
 * it is a drive's error.
 *
 * @param s      the session
 * @param error  the error
 * @return       true if it was; else the session reports it as BASIC does
 */
bool wedge_failed(session_t *s, basic_error_code_t error) {
    for (uint32_t i = 0; i < sizeof statuses / sizeof statuses[0]; i++) {
        if (statuses[i].error == error) {
            set_status(s, statuses[i].code, statuses[i].text, 0);
            return true;
        }
    }
    return false;
}

/**
 * Stops a command with an error, which wedge_failed turns into a status.
 *
 * @param s      the session
 * @param error  the error
 */
__attribute__((noreturn)) static void fail(session_t *s, basic_error_code_t error) {
    basic_raise(&s->errors, error, 0);
}

/**
 * Whether a line typed at READY. is a wedge command: its first character
 * other than a space is @, / or ^.
 *
 * @param line    the line
 * @param length  its length
 * @return        true if it is
 */
bool wedge_is(const char *line, uint32_t length) {
    uint32_t i = 0;
    while (i < length && line[i] == ' ') {
        i++;
    }
    return i < length && (line[i] == '@' || line[i] == '/' || line[i] == '^');
}

/**
 * Takes the spaces off both ends of a text, in place.
 *
 * @param text  the text
 * @return      where it now starts
 */
static char *trim(char *text) {
    while (*text == ' ') {
        text++;
    }
    uint32_t length = 0;
    while (text[length]) {
        length++;
    }
    while (length > 0 && text[length - 1] == ' ') {
        text[--length] = '\0';
    }
    return text;
}

/**
 * Takes the quotes off a command written in them, @"S:OLD.TXT", in place;
 * the closing quote may be left out, as on the C64.
 *
 * @param text  the command, trimmed
 * @return      where it now starts, trimmed
 */
static char *unquote(char *text) {
    if (*text != '"') {
        return text;
    }
    text++;
    uint32_t length = 0;
    while (text[length]) {
        length++;
    }
    if (length > 0 && text[length - 1] == '"') {
        text[length - 1] = '\0';
    }
    return trim(text);
}

/**
 * A path as the wedge writes it: CMD's "//" for the top directory is our
 * "/" ("//GAMES" is "/GAMES").
 *
 * @param text  the path, trimmed
 * @return      the path
 */
static char *path(char *text) {
    return text[0] == '/' && text[1] == '/' ? text + 1 : text;
}

/**
 * The value after a command's word: a drive's 0 and a colon may come
 * first, as in S0:OLD.TXT.
 *
 * @param text  after the word
 * @return      the value, trimmed, its "//" made "/"
 */
static char *value(char *text) {
    text = trim(text);
    if (*text == '0') {
        text++;
    }
    if (*text == ':') {
        text++;
    }
    return path(trim(text));
}

/**
 * Splits "NEW=OLD", for @R and @C, in place.
 *
 * @param text  the value
 * @param old   receives the part after the '=', trimmed
 * @return      the part before it, trimmed, or NULL if there is no '=' or
 *              either part is empty
 */
static char *split_names(char *text, char **old) {
    char *equals = text;
    while (*equals && *equals != '=') {
        equals++;
    }
    if (!*equals) {
        return NULL;
    }
    *equals = '\0';
    *old    = path(trim(equals + 1));
    text    = path(trim(text));
    return text[0] && (*old)[0] ? text : NULL;
}

/**
 * Whether a name has a wildcard in it.
 *
 * @param name  the name
 * @return      true if it has '*' or '?'
 */
static bool has_wildcard(const char *name) {
    for (; *name; name++) {
        if (*name == '*' || *name == '?') {
            return true;
        }
    }
    return false;
}

/**
 * Copies text to the end of a path being built.
 *
 * @param out   the path
 * @param n     its length so far; moved on
 * @param text  what to add
 * @param stop  where to stop in text (NULL: at its end)
 */
static void append(char *out, uint32_t *n, const char *text, const char *stop) {
    for (; *text && text != stop && *n < KERNAL_NAME_MAX; text++) {
        out[(*n)++] = *text;
    }
    out[*n] = '\0';
}

/**
 * Splits a pattern with wildcards at its last '/': the directory to look
 * in and the pattern for names in it.
 *
 * @param given      the pattern, "B*.TXT" or "GAMES/B*.TXT"
 * @param directory  receives the directory: "" for the current one
 * @return           the pattern for the names
 */
static const char *split_directory(const char *given, char *directory) {
    const char *slash = NULL;
    for (const char *c = given; *c; c++) {
        slash = *c == '/' ? c : slash;
    }

    /* Up to the slash, or "/" for one at the start. */
    uint32_t n   = 0;
    directory[0] = '\0';
    if (slash) {
        append(directory, &n, given, slash == given ? slash + 1 : slash);
    }
    return slash ? slash + 1 : given;
}

/**
 * Finds the first file that matches a pattern with wildcards: not a
 * directory, hidden or system file, as @$ leaves those out.
 *
 * @param s        the session
 * @param given    the pattern, perhaps after a directory
 * @param found    receives the file's path
 * @return         true if one matches
 */
static bool find_match(session_t *s, const char *given, char *found) {
    char        directory[KERNAL_NAME_MAX + 1];
    const char *pattern = split_directory(given, directory);
    int64_t     handle  = s->io->opendir(s->io, directory);
    if (handle < 0) {
        fail(s, basic_kernal_error(handle));
    }

    /* The first match is joined to the directory, which is closed again. */
    kernal_file_info_t info;
    uint32_t           ignore = KERNAL_ATTR_DIRECTORY | KERNAL_ATTR_HIDDEN | KERNAL_ATTR_SYSTEM;
    bool               match  = false;
    while (!match && s->io->readdir(s->io, handle, &info) > 0) {
        match = !(info.attributes & ignore) && wildcard_match(pattern, info.name);
    }
    s->io->close(s->io, handle);
    if (match) {
        uint32_t n = 0;
        append(found, &n, directory, NULL);
        append(found, &n, n > 0 && directory[n - 1] != '/' ? "/" : "", NULL);
        append(found, &n, info.name, NULL);
    }
    return match;
}

/**
 * Scratches the files one name of @S names: the file, or all that match
 * if it has wildcards. A file that is not there is no error, as on a
 * Commodore drive: nothing is scratched.
 *
 * @param s     the session
 * @param name  the name or pattern
 * @return      the number of files scratched
 */
static uint32_t scratch_name(session_t *s, const char *name) {
    char found[KERNAL_NAME_MAX + 1];
    if (!has_wildcard(name)) {
        basic_error_code_t r = interp_manage(&s->interp, TOK_KILL, name, "");
        if (r != BASIC_OK && r != BASIC_ERR_FILE_NOT_FOUND) {
            fail(s, r);
        }
        return r == BASIC_OK;
    }

    /* Each scratched file is gone from the directory: look again. */
    uint32_t count = 0;
    while (find_match(s, name, found)) {
        basic_error_code_t r = interp_manage(&s->interp, TOK_KILL, found, "");
        if (r != BASIC_OK) {
            fail(s, r);
        }
        count++;
    }
    return count;
}

/**
 * Scratch, @S:A,B*.TXT: deletes the files named, separated by commas, and says
 * how many: "01, FILES SCRATCHED,03,00".
 *
 * @param s     the session
 * @param text  the names
 */
static void scratch(session_t *s, char *text) {
    uint32_t count = 0;
    while (*text) {
        char *comma = text;
        while (*comma && *comma != ',') {
            comma++;
        }
        bool last = !*comma;
        *comma    = '\0';

        /* An empty name between commas scratches nothing. */
        const char *name = path(trim(text));
        if (*name) {
            count += scratch_name(s, name);
        }
        text = last ? comma : comma + 1;
    }
    set_status(s, 1, "FILES SCRATCHED", (uint8_t)(count > 99 ? 99 : count));
}

/**
 * Selects a device, @#9; @# alone shows the device selected.
 *
 * @param s     the session
 * @param text  after the '#'
 */
static void select_device(session_t *s, char *text) {
    text = trim(text);
    if (!*text) {
        int64_t device = s->io->drive_get(s->io);
        if (device < 0) {
            fail(s, basic_kernal_error(device));
        }
        put_two(s, (uint32_t)device);
        session_put(s, "\n");
        return;
    }

    /* Digits only: a device number. */
    int64_t device = 0;
    for (; *text >= '0' && *text <= '9' && device < 1000; text++) {
        device = device * 10 + (*text - '0');
    }
    if (*text) {
        set_status(s, 30, "SYNTAX ERROR", 0);
        return;
    }
    int64_t r = s->io->drive_set(s->io, (int)device);
    if (r < 0) {
        fail(s, basic_kernal_error(r));
    }
    set_status(s, 0, "OK", 0);
}

/**
 * Changes directory, @CD:GAMES; @CD alone shows the current one.
 *
 * @param s     the session
 * @param text  the directory
 */
static void change_directory(session_t *s, const char *text) {
    char    current[KERNAL_NAME_MAX + 1];
    int64_t r = *text ? s->io->chdir(s->io, text) : s->io->getcwd(s->io, current, sizeof current);
    if (r == KERNAL_ERR_NOT_FOUND) {
        r = KERNAL_ERR_NOT_DIRECTORY; /* PATH NOT FOUND, as CD says */
    }
    if (r < 0) {
        fail(s, basic_kernal_error(r));
    }
    if (!*text) {
        session_put(s, current);
        session_put(s, "\n");
    }
    set_status(s, 0, "OK", 0);
}

/**
 * Renames and copies, @R:NEW=OLD and @C:NEW=OLD: the new name first, as on
 * a Commodore drive.
 *
 * @param s     the session
 * @param op    TOK_NAME or TOK_FILECOPY
 * @param text  "NEW=OLD"
 */
static void two_names(session_t *s, token_type_t op, char *text) {
    char       *old;
    const char *new_name = split_names(text, &old);
    if (!new_name) {
        set_status(s, 30, "SYNTAX ERROR", 0);
        return;
    }
    basic_error_code_t r = interp_manage(&s->interp, op, old, new_name);
    if (r != BASIC_OK) {
        fail(s, r);
    }
    set_status(s, 0, "OK", 0);
}

/**
 * Runs the commands that take one name, or names: @MD, @RD, @T and @S.
 *
 * @param s      the session
 * @param which  'M', 'R' (for MD and RD), 'T' or 'S'
 * @param text   the name
 */
static void one_name(session_t *s, char which, char *text) {
    if (!*text) {
        set_status(s, 34, "SYNTAX ERROR", 0); /* no name */
        return;
    }
    if (which == 'S') {
        scratch(s, text);
        return;
    }
    if (which == 'T') {
        interp_type(&s->interp, text, 0);
        set_status(s, 0, "OK", 0);
        return;
    }

    basic_error_code_t r =
        interp_manage(&s->interp, which == 'M' ? TOK_MKDIR : TOK_RMDIR, text, "");
    if (r != BASIC_OK) {
        fail(s, r);
    }
    set_status(s, 0, "OK", 0);
}

/**
 * Whether a command's word is a two-letter one: CD, MD or RD.
 *
 * @param word    the word
 * @param length  its length
 * @param first   the first letter wanted
 * @return        true if the word is that letter and D
 */
static bool two_letters(const char *word, uint32_t length, char first) {
    return length == 2 && wildcard_upper(word[0]) == first && wildcard_upper(word[1]) == 'D';
}

/**
 * Runs a command that starts with a word: CD, MD, RD, or one whose first
 * letter counts, as a drive reads it (S and SCRATCH alike).
 *
 * @param s     the session
 * @param text  the command
 */
static void word_command(session_t *s, char *text) {
    uint32_t length = 0;
    while (wildcard_upper(text[length]) >= 'A' && wildcard_upper(text[length]) <= 'Z') {
        length++;
    }
    char *rest = value(text + length);
    if (two_letters(text, length, 'C')) {
        change_directory(s, rest);
    } else if (two_letters(text, length, 'M') || two_letters(text, length, 'R')) {
        one_name(s, wildcard_upper(text[0]), rest);
    } else if (length > 0 && (wildcard_upper(text[0]) == 'S' || wildcard_upper(text[0]) == 'T')) {
        one_name(s, wildcard_upper(text[0]), rest);
    } else if (length > 0 && wildcard_upper(text[0]) == 'R') {
        two_names(s, TOK_NAME, rest);
    } else if (length > 0 && wildcard_upper(text[0]) == 'C') {
        two_names(s, TOK_FILECOPY, rest);
    } else {
        set_status(s, 31, "SYNTAX ERROR", 0); /* no such command */
    }
}

/**
 * Runs what follows the @: nothing reads the status (and leaves 00 for
 * the next time), $ lists, # selects a device, a word is a command.
 *
 * @param s     the session
 * @param text  the command, trimmed and out of its quotes
 */
static void command(session_t *s, char *text) {
    if (!*text) {
        put_status(s);
        wedge_reset(s);
        return;
    }
    if (*text == '$') {
        interp_list(&s->interp, value(text + 1), 0);
        set_status(s, 0, "OK", 0);
        return;
    }
    if (*text == '#') {
        select_device(s, text + 1);
        return;
    }
    word_command(s, text);
}

/**
 * Runs a wedge command (wedge_is). Errors are raised to the session,
 * which shows them with wedge_failed.
 *
 * @param s       the session
 * @param line    the line
 * @param length  its length
 * @return        what the session is to do next: for / and ^, load
 */
wedge_result_t wedge_run(session_t *s, const char *line, uint32_t length) {
    static char text[COMMAND_MAX + 1];
    if (length > COMMAND_MAX) {
        set_status(s, 32, "SYNTAX ERROR", 0); /* too long */
        return WEDGE_DONE;
    }
    for (uint32_t i = 0; i < length; i++) {
        text[i] = line[i];
    }
    text[length] = '\0';

    /* The character that says what it is, then the rest. */
    char *start = trim(text);
    char  kind  = *start;
    char *rest  = unquote(trim(start + 1));
    if (kind == '@') {
        command(s, rest);
        return WEDGE_DONE;
    }

    /* / and ^: the program's name, for LOAD, from the device selected. */
    uint32_t n               = 0;
    s->interp.request_device = 0;
    append(s->interp.request_name, &n, path(rest), NULL);
    return kind == '^' ? WEDGE_LOAD_RUN : WEDGE_LOAD;
}
