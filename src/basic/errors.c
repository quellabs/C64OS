#include "basic/errors.h"
#include "shared/kernal.h"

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
 * The BASIC error for what a KERNAL call returned.
 *
 * @param code  a KERNAL_ERR_* code
 * @return      the error: a missing file is FILE NOT FOUND, a directory
 *              where a file was needed FILE TYPE MISMATCH, ...
 */
basic_error_code_t basic_kernal_error(int64_t code) {
    switch (code) {
    case KERNAL_ERR_NOT_FOUND:
        return BASIC_ERR_FILE_NOT_FOUND;
    case KERNAL_ERR_NOT_DIRECTORY:
        return BASIC_ERR_PATH_NOT_FOUND;
    case KERNAL_ERR_IS_DIRECTORY:
    case KERNAL_ERR_NOT_PROGRAM:
        return BASIC_ERR_FILE_TYPE_MISMATCH;
    case KERNAL_ERR_DISK:
        return BASIC_ERR_DISK;
    case KERNAL_ERR_NO_DRIVE:
        return BASIC_ERR_DRIVE_NOT_READY;
    case KERNAL_ERR_TOO_MANY_FILES:
        return BASIC_ERR_TOO_MANY_FILES;
    case KERNAL_ERR_NO_MEMORY:
        return BASIC_ERR_OUT_OF_MEMORY;
    default: /* a bad argument, a path too long */
        return BASIC_ERR_ILLEGAL_FUNCTION_CALL;
    }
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
