#include "basic/errors.h"

#define BASIC_ERROR_TEXT(name, text) text,

/* The messages, in the order of the codes (BASIC_OK has none). */
static const char *const messages[] = { "", BASIC_ERRORS(BASIC_ERROR_TEXT) };

_Static_assert(sizeof messages / sizeof messages[0] == BASIC_ERROR_COUNT, "a message per code");

/**
 * The message for an error code, without the "?" and " ERROR" around it.
 *
 * @param code  the error
 * @return      the message, such as "SYNTAX"; "" for BASIC_OK or an unknown code
 */
const char *basic_error_message(basic_error_code_t code) {
    if (code <= BASIC_OK || code >= BASIC_ERROR_COUNT) {
        return "";
    }
    return messages[code];
}

/**
 * Raises an error: records it and jumps back to the basic_setjmp of the
 * work it belongs to.
 *
 * @param error  where the work catches errors
 * @param code   what went wrong
 * @param line   the program line it happened on, 0 for none
 */
__attribute__((noreturn)) void basic_raise(basic_error_t *error, basic_error_code_t code,
                                           uint32_t line) {
    error->code = code;
    error->line = line;
    basic_longjmp(&error->jump, 1);
}
