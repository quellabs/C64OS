#include "kernel/commands.h"
#include "kernel/console.h"
#include "kernel/disk_commands.h"
#include "kernel/memory_commands.h"
#include "lib/lib.h"
#include <stdbool.h>
#include <stddef.h>

/*
 * A command is either a single keyword (CLS) or a family: a keyword whose
 * members are picked by a second word (SHOW PCI, later SHOW USB).
 * A command with a syntax text takes arguments: the rest of the line is
 * passed to it as is. Others get an empty string, and ?SYNTAX ERROR if the
 * line has more words.
 */
typedef struct command command_t;

struct command {
    const char      *name;
    const char      *syntax;                   /* arguments for HELP ("[LETTER]"), or NULL: none */
    const char      *help;                     /* one line for HELP; NULL for a family */
    void             (*run)(const char *args); /* NULL for a family */
    const command_t *members;                  /* a family's commands, else NULL */
    size_t           member_count;
};

#define COUNT(array) (sizeof(array) / sizeof(array)[0])
#define HELP_WIDTH   18 /* column where HELP's explanations start */

static void cmd_cls(const char *args);
static void cmd_help(const char *args);

/* Tables in alphabetical order, as HELP lists them. */
static const command_t commands[] = {
    { "CD",     "[PATH]",      "SHOW OR CHANGE THE DIRECTORY", cmd_cd,     NULL, 0 },
    { "CLS",    NULL,          "CLEAR THE SCREEN",             cmd_cls,    NULL, 0 },
    { "DIR",    "[PATTERN]",   "LIST THE FILES ON THE DRIVE",  cmd_dir,    NULL, 0 },
    { "DRIVE",  "[LETTER]",    "SHOW OR SELECT THE DRIVE",     cmd_drive,  NULL, 0 },
    { "HELP",   NULL,          "LIST THE COMMANDS",            cmd_help,   NULL, 0 },
    { "PEEK",   "ADDR",        "SHOW A BYTE OF MEMORY",        cmd_peek,   NULL, 0 },
    { "PEEK32", "ADDR",        "SHOW 32 BITS OF MEMORY",       cmd_peek32, NULL, 0 },
    { "POKE",   "ADDR,VALUE",  "CHANGE A BYTE OF MEMORY",      cmd_poke,   NULL, 0 },
    { "POKE32", "ADDR,VALUE",  "CHANGE 32 BITS OF MEMORY",     cmd_poke32, NULL, 0 },
    { "RUN",    "NAME [ARGS]", "RUN A PROGRAM (.PRG)",         cmd_run,    NULL, 0 },
    { "TYPE",   "NAME",        "SHOW A TEXT FILE",             cmd_type,   NULL, 0 },
};

/**
 * Upper-case version of an ASCII letter.
 *
 * @param c  any character
 * @return   c in upper case, or c itself if it is not a lower-case letter
 */
static char to_upper(char c) {
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

/**
 * Prints a string followed by spaces up to a width.
 *
 * @param s      NUL-terminated string
 * @param width  minimum number of characters to print
 * @return       number of characters printed
 */
static size_t put_padded(const char *s, size_t width) {
    size_t n = 0;
    for (; s[n]; n++) {
        console_putc(s[n]);
    }
    for (; n < width; n++) {
        console_putc(' ');
    }
    return n;
}

/**
 * Prints the HELP lines for a command: one line, or one per member for a
 * family ("SHOW PCI     LIST THE PCI DEVICES").
 *
 * @param command  the command or family
 */
static void put_help(const command_t *command) {
    if (!command->members) {
        console_puts(" ");
        size_t n = put_padded(command->name, 0);
        if (command->syntax) {
            console_puts(" ");
            n += 1 + put_padded(command->syntax, 0);
        }
        put_padded("", HELP_WIDTH - 1 - n);
        console_puts(command->help);
        console_puts("\n");
        return;
    }
    for (size_t i = 0; i < command->member_count; i++) {
        const command_t *member = &command->members[i];
        console_puts(" ");
        size_t n = put_padded(command->name, 0);
        console_puts(" ");
        put_padded(member->name, HELP_WIDTH - 2 - n);
        console_puts(member->help);
        console_puts("\n");
    }
}

/* ---- Commands ------------------------------------------------------------ */

/**
 * CLS: clears the screen.
 *
 * @param args  unused (always empty)
 */
static void cmd_cls(const char *args) {
    (void)args;
    console_clear();
}

/**
 * HELP: lists every command, and every member of each family, with a line
 * of explanation each.
 *
 * @param args  unused (always empty)
 */
static void cmd_help(const char *args) {
    (void)args;
    console_puts("COMMANDS:\n");
    for (size_t i = 0; i < COUNT(commands); i++) {
        put_help(&commands[i]);
    }
}

/* ---- Interpreter ----------------------------------------------------------- */

/**
 * Finds the next word on the command line and moves past it.
 *
 * @param cursor  position in the line; advanced to just after the word
 * @param len     receives the word's length
 * @return        start of the word, or NULL if only spaces are left
 */
static const char *next_word(const char **cursor, size_t *len) {
    /* Skip the spaces before it. */
    const char *p = *cursor;
    while (*p == ' ') {
        p++;
    }
    if (*p == '\0') {
        return NULL;
    }

    /* The word runs up to the next space or the end. */
    const char *word = p;
    while (*p && *p != ' ') {
        p++;
    }
    *len    = (size_t)(p - word);
    *cursor = p;
    return word;
}

/**
 * Looks a word up in a command table, ignoring case.
 *
 * @param table  the commands to search
 * @param count  number of entries in table
 * @param word   the word (not NUL-terminated)
 * @param len    length of the word
 * @return       the matching command, or NULL
 */
static const command_t *find_command(const command_t *table, size_t count, const char *word,
                                     size_t len) {
    for (size_t i = 0; i < count; i++) {
        const char *name = table[i].name;
        size_t      j    = 0;
        while (j < len && name[j] && to_upper(word[j]) == name[j]) {
            j++;
        }
        if (j == len && name[j] == '\0') {
            return &table[i];
        }
    }
    return NULL;
}

/**
 * Runs one line entered at the READY. prompt. The first word picks the
 * command; for a family, the second word picks the member, and the family's
 * name alone lists its members. Prints ?SYNTAX ERROR for an unknown command
 * or unexpected words, then READY. An empty line does nothing.
 *
 * @param line  the line, NUL-terminated
 */
void command_execute(const char *line) {
    size_t      len;
    const char *word = next_word(&line, &len);
    if (!word) {
        return;
    }

    /* The first word picks the command; for a family, the second word
     * picks the member, and without one the family's members are listed. */
    const command_t *command = find_command(commands, COUNT(commands), word, len);
    if (command && command->members) {
        const command_t *family = command;

        word = next_word(&line, &len);
        if (!word) {
            put_help(family);
            console_puts("READY.\n");
            return;
        }
        command = find_command(family->members, family->member_count, word, len);
    }

    /* A command without a syntax text takes no more words. */
    const char *rest = line;
    if (!command || (!command->syntax && next_word(&line, &len))) {
        console_puts("?SYNTAX ERROR\n");
    } else {
        command->run(command->syntax ? rest : "");
    }

    /* A command that cleared the screen leaves it clear: no READY. on it. */
    if (!console_at_home()) {
        console_puts("READY.\n");
    }
}
