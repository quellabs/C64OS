/*
 * The SHOW rule (docs/basic.md, "At READY."): SHOW DRIVES, SHOW PCI,
 * SHOW USB or SHOW DISPLAYS lists the hardware, and SHOW DISPLAY "id"
 * describes one display. The words are fixed, not strings, and are not
 * keywords: anywhere else they may be names.
 */
#include "basic/rules/rules.h"

static const char *const words[] = { "DRIVES", "PCI", "USB", "DISPLAYS", "DISPLAY" };

/**
 * Whether a SHOW's word is the given one, in any case.
 *
 * @param node  the SHOW, its word in text
 * @param word  the word, in capitals
 * @return      true if it is
 */
static bool is_word(const ast_node_t *node, const char *word) {
    uint32_t length = 0;
    while (word[length]) {
        length++;
    }
    return parser_same_name(node, word, length);
}

/**
 * Reads SHOW and its word, and for SHOW DISPLAY the display's ID.
 *
 * @param p  the parser
 * @return   its SHOW node: text the word, b the ID's expression
 */
ast_node_t *rule_show(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_name(p, AST_SHOW);
    node->line       = t.line;

    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) {
        if (is_word(node, words[i])) {
            node->b = is_word(node, "DISPLAY") ? rule_expression(p) : NULL;
            return node;
        }
    }
    parser_raise(p, BASIC_ERR_SYNTAX, node->line);
}
