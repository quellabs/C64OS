/*
 * The command rule: statements that are a keyword followed by values
 * separated by commas, any of which may be left out ("COLOR , 2"). What
 * each takes and what it does is for the later passes; here they all read
 * alike. Statements with a shape of their own (PSET, LINE, INPUT, OPEN,
 * PRINT) have rules of their own. At READY., DRIVE also takes a bare
 * letter, as at the kernel's prompt: DRIVE B is DRIVE "B", and the
 * commands that take paths (CD, CHDIR, DIR, KILL, MKDIR, RMDIR, NAME,
 * FILECOPY) take them bare: CD GAMES is CD "GAMES", NAME A.TXT, B.TXT is
 * NAME "A.TXT", "B.TXT". A program reads them as FreeBASIC does: DIR is
 * its function, called and its value let go (AST_DISCARD), as is file.bi's
 * FILECOPY; NEW is no statement, and RUN is no program's: programs start at READY.
 */
#include "basic/builtins.h"
#include "basic/rules/rules.h"

/**
 * Whether a keyword starts a command statement (builtins.c lists them).
 *
 * @param type  the keyword
 * @return      true if it does
 */
bool rule_is_command(token_type_t type) {
    return builtin_command(type) != NULL;
}

/**
 * Reads one value of a command, or notes that it was left out.
 *
 * @param p  the parser
 * @return   its node: an expression, or OMITTED
 */
static ast_node_t *argument(parser_t *p) {
    if (lexer_peek(&p->lx).type == TOK_COMMA || parser_at_statement_end(p)) {
        return parser_node(p, AST_OMITTED, lexer_line(&p->lx));
    }
    return rule_expression(p);
}

/**
 * Reads DRIVE's bare letter (DRIVE B), as the string "B". A name of one
 * letter after DRIVE is always the letter, never a variable.
 *
 * @param p  the parser
 * @return   the STRING node, or NULL if a letter is not next
 */
static ast_node_t *drive_letter(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (t.type != TOK_IDENTIFIER || t.length != 1) {
        return NULL;
    }
    char c = p->lx.source[t.offset];
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))) {
        return NULL;
    }

    /* The letter is the whole statement. */
    lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_STRING, t.line);
    node->text       = p->lx.source + t.offset;
    node->length     = 1;
    if (!parser_at_statement_end(p)) {
        parser_raise(p, BASIC_ERR_SYNTAX, t.line);
    }
    return node;
}

/**
 * Whether a command takes paths, which may be bare.
 *
 * @param type  the command's keyword
 * @return      true if it does
 */
static bool takes_paths(token_type_t type) {
    switch (type) {
    case TOK_CD:
    case TOK_CHDIR:
    case TOK_DIR:
    case TOK_KILL:
    case TOK_MKDIR:
    case TOK_RMDIR:
    case TOK_NAME:
    case TOK_FILECOPY:
        return true;
    default:
        return false;
    }
}

/**
 * Reads a bare path (KILL OLD.TXT) as a string. A single word up to a
 * comma or the end of the statement is always the path, never a variable;
 * a string, or anything with a space, quote or parenthesis, is an
 * expression.
 *
 * @param p  the parser
 * @return   the STRING node, or NULL if a bare path is not next
 */
static ast_node_t *bare_path(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (t.type == TOK_STRING) {
        return NULL;
    }

    uint32_t start, length;
    if (!lexer_word(&p->lx, &start, &length)) {
        return NULL;
    }
    ast_node_t *node = parser_node(p, AST_STRING, t.line);
    node->text       = p->lx.source + start;
    node->length     = length;
    return node;
}

/**
 * Whether the parentheses that follow end the statement: CLS() or
 * LOCATE(1, 2), unlike SLEEP (1 + 2) * 3.
 *
 * @param p  the parser, before the "("
 * @return   true if they do
 */
static bool group_ends_statement(parser_t *p) {
    token_type_t after = parser_after_group(p);
    return after == TOK_COLON || after == TOK_NEWLINE || after == TOK_SOURCE_END
           || after == TOK_ELSE;
}

/**
 * Reads a command's values, after its keyword (or SixtyFour.name): bare
 * ones only at READY., and in parentheses for a run-time procedure or a
 * member of the SixtyFour namespace.
 *
 * @param p     the parser
 * @param node  the COMMAND, whose op is the command; gets the values as a
 */
void rule_command_values(parser_t *p, ast_node_t *node) {
    token_type_t type = node->op;
    if (token_runtime(type) && lexer_peek(&p->lx).type == TOK_EQUAL) {
        parser_raise(p, BASIC_ERR_RESULT_OUTSIDE_FUNCTION, node->line); /* CLS = 3, as fbc */
    }
    if (parser_at_statement_end(p)) {
        return;
    }
    if (type == TOK_DRIVE && p->prompt && (node->a = drive_letter(p)) != NULL) {
        return;
    }

    /* A run-time procedure's call may hold its values in parentheses, as
     * any SUB's: CLS(), LOCATE(1, 2). */
    bool parens = lexer_peek(&p->lx).type == TOK_PAREN_OPEN && group_ends_statement(p)
                  && (token_runtime(type) || token_command_only(type) || type == TOK_DIR);
    if (parens) {
        lexer_next(&p->lx);
        if (lexer_optional_match(&p->lx, TOK_PAREN_CLOSE, NULL)) {
            return;
        }
    }

    /* At READY., each value of a command that takes paths may be bare. */
    bool       paths = p->prompt && takes_paths(type);
    ast_list_t list;
    ast_list_init(&list);
    do {
        ast_node_t *path = paths ? bare_path(p) : NULL;
        ast_list_add(&list, path ? path : argument(p));
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    node->a = list.first;
    if (parens) {
        lexer_match(&p->lx, TOK_PAREN_CLOSE);
    }
}

/**
 * Whether a command is a function of the pages or the ports called as a
 * statement: SCREENSET, FLIP, OUT and the others give a LONG in fbc, which
 * the statement lets go.
 *
 * @param type  the keyword
 * @return      true for one of them
 */
static bool called_function(token_type_t type) {
    switch (type) {
    case TOK_SCREENSET:
    case TOK_SCREENCOPY:
    case TOK_FLIP:
    case TOK_PCOPY:
    case TOK_SCREENSYNC:
    case TOK_OUT:
    case TOK_WAIT:
        return true;
    default:
        return false;
    }
}

/**
 * Reads a command statement: its keyword and values.
 *
 * @param p  the parser
 * @return   its COMMAND node
 */
ast_node_t *rule_command(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_COMMAND, t.line);
    node->op         = t.type;

    /* A program has FreeBASIC's statements only (see the top). */
    if (!p->prompt && t.type == TOK_NEW) {
        parser_raise(p, BASIC_ERR_EXPECTED_IDENTIFIER, t.line);
    }
    if (!p->prompt && t.type == TOK_RUN) { /* no program starts another */
        parser_raise(p, BASIC_ERR_ARGUMENT_COUNT_MISMATCH, t.line);
    }
    if ((!p->prompt && (t.type == TOK_DIR || t.type == TOK_FILECOPY))
        || (token_declared(t.type) && t.type != TOK_FILECOPY) || called_function(t.type)) {
        node->flags |= AST_DISCARD; /* FILESETEOF 1, FILELEN "x", MONTHNAME 3 */
    }
    rule_command_values(p, node);
    return node;
}
