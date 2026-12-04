/*
 * The SHOW rule (docs/basic.md, "At READY."): SHOW DRIVES, SHOW PCI or
 * SHOW USB lists the hardware. The words are fixed, not strings, and are
 * not keywords: anywhere else they may be names.
 */
#include "basic/rules/rules.h"

static const char *const words[] = { "DRIVES", "PCI", "USB" };

/**
 * Reads SHOW and its word.
 *
 * @param p  the parser
 * @return   its SHOW node: text the word
 */
ast_node_t *rule_show(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_name(p, AST_SHOW);
    node->line       = t.line;

    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) {
        uint32_t length = 0;
        while (words[i][length]) {
            length++;
        }
        if (parser_same_name(node, words[i], length)) {
            return node;
        }
    }
    parser_raise(p, BASIC_ERR_SYNTAX, node->line);
}
