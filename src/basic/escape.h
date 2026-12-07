/*
 * A string literal's characters, as fbc reads them: a quote written twice
 * is one, and in an escaped string (!"...") a backslash starts an escape
 * sequence (\n, \t, \65, \&h41, \x41, A ...). The lexer finds where a
 * literal ends; the parser and the preprocessor's #IF take its characters
 * from here.
 */
#ifndef BASIC_ESCAPE_H
#define BASIC_ESCAPE_H

#include <stdbool.h>
#include <stdint.h>

uint32_t escape_string(const char *text, uint32_t length, bool escapes, char *out);

#endif
