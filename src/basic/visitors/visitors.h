/*
 * The passes over the syntax tree (objectquel's Visitors), one per file in
 * this directory.
 *
 * print_tree writes a tree as text, one bracketed form per node, for tests
 * and for looking at what the parser made of a line:
 *
 *     FOR i AS INTEGER = 1 TO 3: PRINT i * 2; : NEXT
 *     (FOR (i INTEGER) 1 3 {(PRINT (* i 2) ;)})
 *
 * Expressions are (operator operands), names and numbers as written,
 * calls and indexes name(arguments); statements are (KEYWORD parts), with
 * a block's statements in { }.
 */
#ifndef C64OS_BASIC_VISITORS_H
#define C64OS_BASIC_VISITORS_H

#include <stdint.h>
#include "basic/ast/ast.h"

uint32_t print_tree(const ast_node_t *list, char *out, uint32_t size);

#endif
