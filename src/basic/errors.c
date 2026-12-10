#include "basic/errors.h"
#include "shared/kernal.h"

#define BASIC_ERROR_TEXT(name, text, number)   text,
#define BASIC_ERROR_NUMBER(name, text, number) number,

/* The messages and numbers, in the order of the codes (BASIC_OK has
 * none). */
static const char *const messages[] = { "", BASIC_ERRORS(BASIC_ERROR_TEXT) };
static const uint16_t    numbers[]  = { 0, BASIC_ERRORS(BASIC_ERROR_NUMBER) };

_Static_assert(sizeof messages / sizeof messages[0] == BASIC_ERROR_COUNT, "a message per code");
_Static_assert(sizeof numbers / sizeof numbers[0] == BASIC_ERROR_COUNT, "a number per code");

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
 * The number ERR gives for an error.
 *
 * @param code  the error
 * @return      its number, such as 2 for FILE NOT FOUND; 0 for BASIC_OK,
 *              an unknown code, or an error found before a program runs
 */
uint32_t basic_error_number(basic_error_code_t code) {
    if (code <= BASIC_OK || code >= BASIC_ERROR_COUNT) {
        return 0;
    }
    return numbers[code];
}

/**
 * The number ERR gives for an error raised: its code's, or for NUMBERED
 * the one it was raised with.
 *
 * @param error  the error
 * @return       its number
 */
int32_t basic_error_value(const basic_error_t *error) {
    if (error->code == BASIC_ERR_NUMBERED) {
        return error->number;
    }
    return (int32_t)basic_error_number(error->code);
}

/**
 * The code of the run-time error with a number (ERROR n raises it).
 *
 * @param number  the number
 * @return        its code; NUMBERED for a number no error has
 */
basic_error_code_t basic_error_code(int32_t number) {
    for (uint32_t code = BASIC_OK + 1; number > 0 && code < BASIC_ERROR_COUNT; code++) {
        if (numbers[code] == number) {
            return (basic_error_code_t)code;
        }
    }
    return BASIC_ERR_NUMBERED;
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
    case KERNAL_ERR_NOT_SOUND:
        return BASIC_ERR_FILE_TYPE_MISMATCH;
    case KERNAL_ERR_DISK:
        return BASIC_ERR_DISK;
    case KERNAL_ERR_NO_DRIVE:
        return BASIC_ERR_DRIVE_NOT_READY;
    case KERNAL_ERR_TOO_MANY_FILES:
        return BASIC_ERR_TOO_MANY_FILES;
    case KERNAL_ERR_NO_MEMORY:
        return BASIC_ERR_OUT_OF_MEMORY;
    case KERNAL_ERR_EXISTS:
        return BASIC_ERR_FILE_ALREADY_EXISTS;
    case KERNAL_ERR_DISK_FULL:
        return BASIC_ERR_DISK_FULL;
    case KERNAL_ERR_BAD_NAME:
        return BASIC_ERR_BAD_FILE_NAME;
    case KERNAL_ERR_NOT_EMPTY:
        return BASIC_ERR_DIRECTORY_NOT_EMPTY;
    case KERNAL_ERR_IN_USE:
        return BASIC_ERR_FILE_ALREADY_OPEN; /* a directory: the caller says so */
    case KERNAL_ERR_READ_ONLY:
        return BASIC_ERR_FILE_IS_READ_ONLY;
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
    if (error->trap) {
        error->trap(error->trap_owner, code, line);
    }
    error->code = code;
    error->line = line;
    basic_longjmp(&error->jump, 1);
}
