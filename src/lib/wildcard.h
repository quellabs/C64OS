/*
 * Matching file names against patterns with wildcards, as DIR "*.BAS"
 * does: '*' stands for any run of characters, '?' for exactly one, and
 * case does not count. The kernel's DIR and BASIC's DIR and DIR() share it.
 */
#ifndef SIXTYFOUR_LIB_WILDCARD_H
#define SIXTYFOUR_LIB_WILDCARD_H

#include <stdbool.h>

/**
 * Upper-case version of an ASCII letter.
 *
 * @param c  any character
 * @return   c in upper case, or c itself if it is not a lower-case letter
 */
static inline char wildcard_upper(char c) {
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

/**
 * Matches a name against a pattern with wildcards, ignoring case.
 *
 * @param pattern  the pattern
 * @param name     the name
 * @return         true if the name matches
 */
static inline bool wildcard_match(const char *pattern, const char *name) {
    const char *star = NULL, *retry = NULL;

    /* On a mismatch after a '*', let the '*' take one more character and
     * try again from there. */
    while (*name) {
        if (*pattern == '*') {
            star  = ++pattern;
            retry = name;
        } else if (*pattern == '?' || wildcard_upper(*pattern) == wildcard_upper(*name)) {
            pattern++;
            name++;
        } else if (star) {
            pattern = star;
            name    = ++retry;
        } else {
            return false;
        }
    }

    /* The name is used up: only '*'s may be left of the pattern. */
    while (*pattern == '*') {
        pattern++;
    }
    return *pattern == '\0';
}

#endif
