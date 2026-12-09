/*
 * BASIC's lexer: cuts source text into tokens, one at a time, as the parser
 * asks for them (objectquel's Lexer).
 *
 * The parser looks at the next token with lexer_peek (and the one after
 * with lexer_lookahead), takes it with lexer_next, lexer_match or
 * lexer_optional_match, and can go back with lexer_save and lexer_restore.
 * Taking a token the lexer could not read, or matching the wrong one,
 * raises an error (errors.h) on the line it is on.
 *
 * What it reads (docs/basic.md, "Writing programs"):
 *   - names and keywords, in any case; built-in string functions may end in
 *     "$" (LEFT$), other names may not;
 *   - numbers: 42, 3.5, .5, 1.5E3 (or D3), &HFF, &O17, &B101, $FF, 0xFF, 0b101;
 *   - strings in double quotes, a quote inside written twice;
 *   - comments: ' and REM to the end of the line, and blocks between /' and
 *     '/ (which may be nested);
 *   - " _" at the end of a line, which joins the next line to it;
 *   - ? as PRINT, and the operators and punctuation in token.h.
 */
#ifndef SIXTYFOUR_BASIC_LEXER_H
#define SIXTYFOUR_BASIC_LEXER_H

#include <stdbool.h>
#include <stdint.h>
#include "basic/errors.h"
#include "basic/token.h"

#define BASIC_NAME_MAX 40 /* longest name: all characters count */

/* Where the lexer is; lexer_save and lexer_restore copy it (objectquel's
 * LexerState). */
typedef struct {
    uint32_t pos;   /* the next character to scan */
    uint32_t line;  /* the line that character is on */
    token_t  next;  /* the next token, scanned ahead */
    token_t  after; /* the token after it */
} lexer_state_t;

/* Which words are keywords besides FreeBASIC's (lexer_mode). */
#define LEXER_COMMANDS 1 /* SIXTYFOUR OS's commands, at READY. (token_command_only) */
#define LEXER_FILE_BI  2 /* all the functions file.bi declares (token_file_bi) */

typedef struct {
    const char    *source;
    uint32_t       length;
    lexer_state_t  state;
    basic_error_t *errors;   /* where errors are raised to */
    const char    *halt;     /* errors->halt if in this source: it ends there */
    uint32_t       mode;     /* LEXER_COMMANDS and LEXER_FILE_BI */
    uint32_t       declared; /* file.bi's and datetime.bi's functions declared so far
                                (token_runtime_bit) */
} lexer_t;

void          lexer_init(lexer_t *lx, const char *source, uint32_t length, basic_error_t *errors);
void          lexer_init_at(lexer_t *lx, const char *source, uint32_t length, uint32_t first_line,
                            basic_error_t *errors);
token_t       lexer_peek(const lexer_t *lx);
bool          lexer_halted(const lexer_t *lx);
bool          lexer_at_arrow(const lexer_t *lx);
token_type_t  lexer_lookahead(const lexer_t *lx);
uint32_t      lexer_report_line(const lexer_t *lx);
token_t       lexer_next(lexer_t *lx);
token_t       lexer_match(lexer_t *lx, token_type_t type);
bool          lexer_optional_match(lexer_t *lx, token_type_t type, token_t *out);
uint32_t      lexer_line(const lexer_t *lx);
bool          lexer_word(lexer_t *lx, uint32_t *start, uint32_t *length);
void          lexer_mode(lexer_t *lx, uint32_t mode);
void          lexer_declare(lexer_t *lx, token_type_t type);
lexer_state_t lexer_save(const lexer_t *lx);
void          lexer_restore(lexer_t *lx, lexer_state_t state);
long double   lexer_scale10(long double m, int e);
void          lexer_add_digit(uint64_t *mant, int *digits, int *exponent, int d, bool fraction);

#endif
