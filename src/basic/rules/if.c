/*
 * The IF rule (docs/basic.md, "Control flow"). After THEN, the rest of the
 * line decides the form:
 *   - statements follow on the line: a one-line IF, "IF a THEN x: y ELSE z",
 *     whose THEN and ELSE parts run to the line's end;
 *   - nothing follows: a block, with ELSEIF and ELSE parts, up to END IF.
 */
#include "basic/rules/rules.h"

/**
 * Reads the statements of a one-line IF's part: up to ELSE or the line's
 * end, separated by ":".
 *
 * @param p  the parser
 * @return   the statements, as a list
 */
static ast_node_t *line_part(parser_t *p) {
    ast_list_t list;
    ast_list_init(&list);

    while (lexer_peek(&p->lx).type != TOK_ELSE && !parser_at_line_end(p)) {
        if (lexer_optional_match(&p->lx, TOK_COLON, NULL)) {
            continue;
        }
        block_end_t end = parser_block_end(p);
        if (end == BLOCK_END_IF) {
            parser_end_block(p, end, BASIC_ERR_EXPECTED_END_IF, lexer_peek(&p->lx).line);
            break; /* IF x THEN PRINT 1: END IF, as fbc allows */
        }
        if (end != BLOCK_END_NONE) {
            parser_raise(p, parser_misplaced_end(end, BLOCK_ENDS(BLOCK_END_IF)),
                         lexer_peek(&p->lx).line);
        }
        p->depth++; /* inside the IF, as a block's statements are */
        ast_list_add(&list, parser_statement(p));
        p->depth--;
        if (!parser_at_statement_end(p)) {
            parser_junk(p);
        }
    }
    return list.first;
}

/**
 * Reads the rest of a block IF, after "THEN": its statements, then an
 * ELSEIF (read as an IF of its own in the ELSE part), an ELSE, or END IF.
 *
 * @param p     the parser
 * @param node  the IF, its condition read
 * @return      node
 */
static ast_node_t *block_if(parser_t *p, ast_node_t *node) {
    uint32_t ends =
        BLOCK_ENDS(BLOCK_END_ELSEIF) | BLOCK_ENDS(BLOCK_END_ELSE) | BLOCK_ENDS(BLOCK_END_IF);
    node->body = parser_body(p, ends);

    /* ELSEIF: another IF, which takes the END IF that closes them all. */
    if (parser_block_end(p) == BLOCK_END_ELSEIF) {
        ast_node_t *inner = parser_node(p, AST_IF, lexer_next(&p->lx).line);
        inner->flags      = AST_ELSEIF;
        inner->a          = rule_expression(p);
        lexer_match(&p->lx, TOK_THEN);
        node->b = block_if(p, inner);
        return node;
    }

    /* ELSE, then END IF; or END IF straight away. */
    if (parser_block_end(p) == BLOCK_END_ELSE) {
        lexer_next(&p->lx);
        node->b = parser_statements(p, BLOCK_ENDS(BLOCK_END_IF));
    }
    parser_end_block(p, BLOCK_END_IF, BASIC_ERR_EXPECTED_END_IF, node->line);
    return node;
}

/**
 * Reads an IF, in either form.
 *
 * @param p  the parser
 * @return   its IF node
 */
ast_node_t *rule_if(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_IF, t.line);
    node->a          = rule_expression(p);
    lexer_match(&p->lx, TOK_THEN);

    /* Nothing after THEN: a block. */
    if (parser_at_line_end(p)) {
        return block_if(p, node);
    }

    /* Else a one-line IF, with an ELSE part if ELSE follows. */
    node->flags = AST_SINGLE_LINE;
    node->body  = line_part(p);
    if (lexer_optional_match(&p->lx, TOK_ELSE, NULL)) {
        node->b = line_part(p);
    }
    return node;
}
