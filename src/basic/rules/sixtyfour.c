/*
 * The SixtyFour namespace: SIXTYFOUR OS's own commands where FreeBASIC's
 * words are all a program has (token_command_only). As statements, with
 * the values the command takes at READY.:
 *
 *   SixtyFour.Dir ["*.BAS"]        lists the directory, as DIR at READY.
 *   SixtyFour.Drive ["B"]          selects a drive, or prints it
 *   SixtyFour.Cd ["GAMES"]         changes directory, or prints it
 *   SixtyFour.Border colour        the border's colour
 *   SixtyFour.Show "DRIVES"        the drives, "PCI" or "USB" devices
 *   SixtyFour.Poke32 address, v    writes 32 bits
 *
 * and as functions SixtyFour.Drive() (the drive's letter), SixtyFour.Cd()
 * (the current directory) and SixtyFour.Peek32(address). The values may
 * be written in parentheses, as any SUB's. At READY. the namespace works
 * as well.
 */
#include "basic/builtins.h"
#include "basic/rules/rules.h"

/**
 * Whether the parser is at SixtyFour followed by ".", the system's
 * namespace: not once the program has opened a NAMESPACE SixtyFour of its
 * own, whose members the name then reaches, as in FreeBASIC, which has no
 * such namespace.
 *
 * @param p  the parser
 * @return   true if it is
 */
bool rule_at_sixtyfour(const parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (p->own_sixtyfour || t.type != TOK_IDENTIFIER || lexer_lookahead(&p->lx) != TOK_DOT) {
        return false;
    }
    ast_node_t name = { .text = p->lx.source + t.offset, .length = t.length };
    return parser_same_name(&name, "SIXTYFOUR", 9);
}

/**
 * Reads SixtyFour. and the member's name after it. A name the namespace
 * does not have is UNDEFINED SYMBOL, as fbc says for a namespace.
 *
 * @param p      the parser, at SixtyFour
 * @param value  true where a value is wanted: only the functions are one
 * @return       the member's name, as its keyword (TOK_DIR)
 */
static token_t member(parser_t *p, bool value) {
    lexer_next(&p->lx);
    lexer_next(&p->lx);
    token_t name = lexer_next(&p->lx);
    if (name.type != TOK_IDENTIFIER && name.type < TOK_KEYWORD_FIRST) {
        parser_raise(p, BASIC_ERR_EXPECTED_IDENTIFIER, name.line);
    }
    name.type = token_keyword(p->lx.source + name.offset, name.length);
    switch (name.type) {
    case TOK_DIR:
    case TOK_BORDER:
    case TOK_SHOW:
    case TOK_POKE32:
        if (value) {
            parser_raise(p, BASIC_ERR_TYPE_MISMATCH, name.line); /* a SUB has no value */
        }
        return name;
    case TOK_DRIVE:
    case TOK_CD:
    case TOK_PEEK32:
        return name;
    default:
        parser_raise(p, BASIC_ERR_UNDEFINED_SYMBOL, name.line);
    }
}

/**
 * Reads a statement of the namespace: SixtyFour.Show's word, worked out as
 * the program runs, or any other member's values, as its command takes
 * them.
 *
 * @param p  the parser, at SixtyFour
 * @return   a SHOW, or a COMMAND (one of a function, its value let go)
 */
ast_node_t *rule_sixtyfour_statement(parser_t *p) {
    token_t name = member(p, false);
    if (name.type == TOK_SHOW) {
        ast_node_t *node = parser_node(p, AST_SHOW, name.line);
        node->a          = rule_expression(p);
        return node;
    }
    ast_node_t *node = parser_node(p, AST_COMMAND, name.line);
    node->op         = name.type;
    if (name.type == TOK_PEEK32) {
        node->flags |= AST_DISCARD;
    }
    rule_command_values(p, node);
    return node;
}

/**
 * Reads a function of the namespace where a value is wanted.
 *
 * @param p  the parser, at SixtyFour
 * @return   its BUILTIN
 */
ast_node_t *rule_sixtyfour_value(parser_t *p) {
    token_t     name = member(p, true);
    ast_node_t *node = parser_node(p, AST_BUILTIN, name.line);
    node->op         = name.type;
    node->a          = rule_arguments(p, &node->flags);
    return node;
}
