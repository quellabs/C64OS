/*
 * BASIC's parser (parser.h): statements, labels and blocks. The statements
 * themselves are read by the rules in rules/.
 */
#include "basic/parser.h"
#include "basic/preprocessor/preprocessor.h"
#include "basic/rules/rules.h"

/**
 * Starts a parser on a program, or on a line typed at READY.
 *
 * @param p       the parser
 * @param source  the text
 * @param length  its length
 * @param prompt  true for a line typed at READY.
 * @param arena   where the tree's nodes are taken from
 * @param errors  where errors are raised to
 */
void parser_init(parser_t *p, const char *source, uint32_t length, bool prompt, ast_arena_t *arena,
                 basic_error_t *errors) {
    lexer_init(&p->lx, source, length, errors);
    if (!prompt) {
        lexer_mode(&p->lx, 0);
    }
    p->arena         = arena;
    p->errors        = errors;
    p->prompt        = prompt;
    p->depth         = 0;
    p->spaces        = 0;
    p->declarations  = 0;
    p->own_sixtyfour = false;
    p->procedure     = false;
    p->prototype     = false;
    p->routine       = NULL;
    p->all_static    = false;
    p->types         = NULL;
    p->owner         = NULL;
    p->member        = false;
    p->hidden        = NULL;
    p->next          = NULL;
    p->no_equal      = false;
    p->reference     = false;
    p->external      = false;
    p->angled        = false;
}

/**
 * Raises an error.
 *
 * @param p     the parser
 * @param code  what went wrong
 * @param line  the line it is on
 */
__attribute__((noreturn)) void parser_raise(parser_t *p, basic_error_code_t code, uint32_t line) {
    p->errors->position = p->lx.source + lexer_peek(&p->lx).offset;
    basic_raise(p->errors, code, line);
}

/**
 * Raises the error for a token that does not fit where it is: its own
 * error if the lexer could not read it (such as OVERFLOW), else SYNTAX.
 *
 * @param p  the parser
 */
__attribute__((noreturn)) void parser_unexpected(parser_t *p) {
    token_t t           = lexer_peek(&p->lx);
    p->errors->position = p->lx.source + t.offset;
    lexer_next(&p->lx);
    basic_raise(p->errors, BASIC_ERR_SYNTAX, t.line);
}

/**
 * Raises the error for what follows a whole statement on its line: its
 * own error if the lexer could not read it, else EXPECTED END-OF-LINE, as
 * fbc says.
 *
 * @param p  the parser
 */
__attribute__((noreturn)) void parser_junk(parser_t *p) {
    token_t t           = lexer_peek(&p->lx);
    p->errors->position = p->lx.source + t.offset;
    lexer_next(&p->lx);
    basic_raise(p->errors, BASIC_ERR_EXPECTED_END_OF_LINE, t.line);
}

/**
 * Makes a node.
 *
 * @param p     the parser
 * @param kind  what it is
 * @param line  the line it starts on
 * @return      the node
 */
ast_node_t *parser_node(parser_t *p, ast_kind_t kind, uint32_t line) {
    return ast_new(p->arena, kind, line);
}

/**
 * Takes a name: an identifier, or the name of one of FreeBASIC's run-time
 * procedures (token_runtime), which it does not reserve. One of those with
 * "$" is DEFAULT TYPES OR SUFFIXES ARE ONLY VALID IN ..., as in fbc; a
 * macro's name, fbc's error for it (rule_expect_no_macro).
 *
 * @param p  the parser
 * @return   its token; raises SYNTAX if no name is next
 */
token_t parser_name_token(parser_t *p) {
    rule_expect_no_macro(p);
    token_t t = lexer_peek(&p->lx);
    if (token_runtime(t.type) && t.suffixed) {
        parser_raise(p, BASIC_ERR_DEFAULT_TYPES, t.line);
    }
    if (token_runtime(t.type)) {
        return lexer_next(&p->lx);
    }
    return lexer_match(&p->lx, TOK_IDENTIFIER);
}

/**
 * Whether the next token is a keyword a member procedure may be named as:
 * one of fbc's quirk keywords (TYPE T: DECLARE FUNCTION get, then t.get()),
 * not a keyword proper, an operator, or one written with a suffix.
 *
 * @param p  the parser
 * @return   true if it is
 */
bool parser_at_member_keyword(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    return t.type >= TOK_KEYWORD_FIRST && !t.suffixed && !token_reserved(t.type)
           && !token_operator(t.type) && !token_runtime(t.type);
}

/**
 * Takes a member procedure's name: a name (parser_name_token), or one of
 * the keywords it may be named as (parser_at_member_keyword).
 *
 * @param p  the parser
 * @return   its token
 */
token_t parser_member_token(parser_t *p) {
    return parser_at_member_keyword(p) ? lexer_next(&p->lx) : parser_name_token(p);
}

/**
 * Raises an error if the next name is one the preprocessor marked: a
 * macro's, with parameters, written without them. fbc counts it as taken:
 * declaring it is DUPLICATED DEFINITION, naming it as a label to go to or
 * a procedure to declare EXPECTED IDENTIFIER.
 *
 * @param p     the parser, before the name
 * @param code  the error
 */
void parser_expect_unmarked(parser_t *p, basic_error_code_t code) {
    token_t t = lexer_peek(&p->lx);
    if (t.macro) {
        parser_raise(p, code, t.line);
    }
}

/**
 * Notes a parameter's or variable's name in a member procedure that is a
 * run-time procedure's, which fbc allows there: it hides the procedure
 * in the rest of the member procedure (parser_own_field).
 *
 * @param p  the parser
 * @param t  the name
 */
static void hide(parser_t *p, token_t t) {
    ast_node_t *name = parser_node(p, AST_NAME, t.line);
    name->text       = p->lx.source + t.offset;
    name->length     = t.length;
    name->next       = p->hidden;
    p->hidden        = name;
}

/**
 * Raises DUPLICATED DEFINITION, as fbc does, if the name a variable, CONST
 * or parameter is about to be given is a run-time procedure's or one a
 * header has declared (MONTH after #include "datetime.bi"), or any
 * keyword with "$" (left$, mid$). In a member procedure, fbc looks names
 * up in its TYPE first and lets one be a run-time procedure's (hide).
 *
 * @param p  the parser, before the name
 */
void parser_expect_free_name(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (p->member && token_runtime(t.type) && !t.suffixed && !token_declared(t.type)) {
        hide(p, t);
        return;
    }
    if ((token_runtime(t.type) && !t.suffixed) || (t.type >= TOK_KEYWORD_FIRST && t.suffixed)
        || token_declared(t.type)) {
        parser_raise(p, BASIC_ERR_DUPLICATED_DEFINITION, t.line);
    }
}

/**
 * Takes a name and makes a node holding it.
 *
 * @param p     the parser
 * @param kind  the node's kind
 * @return      the node, its text the name; raises SYNTAX if no name is next
 */
ast_node_t *parser_name(parser_t *p, ast_kind_t kind) {
    token_t     t    = parser_name_token(p);
    ast_node_t *node = parser_node(p, kind, t.line);
    node->text       = p->lx.source + t.offset;
    node->length     = t.length;
    return node;
}

/**
 * Reads the name of a record's field: an identifier, or a keyword other
 * than an operator, as FreeBASIC allows for fields (TYPE T: print AS
 * INTEGER, then t.print). A keyword written with "$" is not a name.
 *
 * @param p     the parser
 * @param kind  the kind of node to make
 * @return      the node, with the name as written as its text; flags
 *              KEYWORD for one of FreeBASIC's keywords proper
 */
ast_node_t *parser_field_name(parser_t *p, ast_kind_t kind) {
    token_t t = lexer_peek(&p->lx);
    if (t.type >= TOK_KEYWORD_FIRST && t.suffixed) {
        parser_raise(p, BASIC_ERR_SYNTAX, t.line); /* left$ AS INTEGER */
    }
    if (t.type < TOK_KEYWORD_FIRST || token_operator(t.type)) {
        return parser_name(p, kind);
    }
    lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, kind, t.line);
    node->text       = p->lx.source + t.offset;
    node->length     = t.length;
    node->flags      = token_reserved(t.type) ? AST_KEYWORD : 0;
    return node;
}

/**
 * Finds a TYPE read so far by its name, following aliases of TYPEs.
 *
 * @param p     the parser
 * @param name  the name (a NAME)
 * @return      the TYPE, an alias of a keyword's type, or NULL if none of
 *              the name is above
 */
const ast_node_t *parser_find_type(const parser_t *p, const ast_node_t *name) {
    const ast_node_t *found = NULL;
    for (uint32_t steps = 0; name && steps < 64; steps++) { /* aliases may go round */
        const parser_type_t *t = p->types;
        while (t && !parser_same_name(t->type, name->text, name->length)) {
            t = t->next;
        }
        found = t ? t->type : NULL;
        name  = found && found->op == TOK_IDENTIFIER ? found->c : NULL; /* an alias of a TYPE */
    }
    return found;
}

/**
 * Whether a keyword is, inside a member procedure, the name of one of its
 * TYPE's fields or of a field its TYPE inherits, which hides the keyword
 * there as in FreeBASIC (a field named print makes "print = 1" an
 * assignment to it).
 *
 * @param p  the parser
 * @param t  the token
 * @return   true if it names such a field
 */
bool parser_own_field(const parser_t *p, token_t t) {
    if (t.type < TOK_KEYWORD_FIRST || t.suffixed) {
        return false;
    }
    for (const ast_node_t *name = p->hidden; name; name = name->next) {
        if (parser_same_name(name, p->lx.source + t.offset, t.length)) {
            return true; /* a parameter or variable named as a run-time procedure */
        }
    }
    for (const ast_node_t *type = p->owner; type;
         type                   = type->d ? parser_find_type(p, type->d) : NULL) {
        for (const ast_node_t *field = type->a; field; field = field->next) {
            if (parser_same_name(field, p->lx.source + t.offset, t.length)) {
                return true;
            }
        }
        for (const ast_node_t *method = type->b; method; method = method->next) {
            if (parser_same_name(method, p->lx.source + t.offset, t.length)) {
                return true; /* a member procedure named as a run-time one */
            }
        }
    }
    return false;
}

/**
 * Whether a node's name is the given one; case does not matter.
 *
 * @param node    the node
 * @param text    the other name
 * @param length  its length
 * @return        true if they are the same name
 */
bool parser_same_name(const ast_node_t *node, const char *text, uint32_t length) {
    if (node->length != length) {
        return false;
    }
    for (uint32_t i = 0; i < length; i++) {
        char a = node->text[i], b = text[i];
        a = (a >= 'a' && a <= 'z') ? (char)(a - 32) : a;
        b = (b >= 'a' && b <= 'z') ? (char)(b - 32) : b;
        if (a != b) {
            return false;
        }
    }
    return true;
}

/**
 * Whether a statement's own parts stop here: at ":", the line's end, or an
 * ELSE (of a one-line IF).
 *
 * @param p  the parser
 * @return   true if they do
 */
bool parser_at_statement_end(const parser_t *p) {
    token_type_t t = lexer_peek(&p->lx).type;
    return t == TOK_COLON || t == TOK_NEWLINE || t == TOK_SOURCE_END || t == TOK_ELSE;
}

/**
 * Whether the line ends here.
 *
 * @param p  the parser
 * @return   true at a line end or the end of the source
 */
bool parser_at_line_end(const parser_t *p) {
    token_type_t t = lexer_peek(&p->lx).type;
    return t == TOK_NEWLINE || t == TOK_SOURCE_END;
}

/**
 * Skips any ":" and line ends.
 *
 * @param p  the parser
 */
void parser_skip_separators(parser_t *p) {
    while (lexer_peek(&p->lx).type == TOK_COLON || lexer_peek(&p->lx).type == TOK_NEWLINE) {
        lexer_next(&p->lx);
    }
}

/**
 * Checks that a SUB, FUNCTION or TYPE stands where it may: in the program
 * itself, outside any block (ILLEGAL INSIDE FUNCTIONS, ... INSIDE A
 * COMPOUND STATEMENT OR SCOPED BLOCK, as fbc says), and not in a line
 * typed at READY.
 *
 * @param p     the parser, just past its keyword
 * @param line  the line it starts on
 */
void parser_top_level(parser_t *p, uint32_t line) {
    if (p->prompt) {
        parser_raise(p, BASIC_ERR_BLOCK_NOT_ALLOWED_AT_READY, line);
    }
    if (p->depth > 0) {
        parser_raise(p,
                     p->procedure ? BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS
                                  : BASIC_ERR_ILLEGAL_INSIDE_COMPOUND,
                     line);
    }
}

/**
 * Where a preprocessor mark that ends just before a place starts: "\x1F"
 * then "B" or "M", or "L", digits and ";" (preprocessor.h).
 *
 * @param text  the source
 * @param i     the place
 * @return      the mark's start; i if no mark ends there
 */
static uint32_t mark_start(const char *text, uint32_t i) {
    uint32_t j = i;
    if (j >= 2 && (text[j - 1] == 'B' || text[j - 1] == 'M') && text[j - 2] == PP_MARK) {
        return j - 2;
    }
    if (j == 0 || text[j - 1] != ';') {
        return i;
    }
    j--;
    while (j > 0 && text[j - 1] >= '0' && text[j - 1] <= '9') {
        j--;
    }
    return j >= 2 && text[j - 1] == 'L' && text[j - 2] == PP_MARK ? j - 2 : i;
}

/**
 * Whether the next token is the first on its line, as a label must be:
 * only blanks and preprocessor marks come before it, after a line end or
 * a macro's statement end.
 *
 * @param p  the parser
 * @return   true if it is
 */
static bool at_line_start(const parser_t *p) {
    const char *text = p->lx.source;
    uint32_t    i    = lexer_peek(&p->lx).offset;
    for (uint32_t before = i + 1; before != i;) {
        before = i;
        while (i > 0 && (text[i - 1] == ' ' || text[i - 1] == '\t')) {
            i--;
        }
        i = mark_start(text, i);
    }
    return i == 0 || text[i - 1] == '\n' || text[i - 1] == PP_NEWLINE;
}

/**
 * Tells whether the next statement ends a block, and which kind of end.
 *
 * @param p  the parser
 * @return   the block end, or BLOCK_END_NONE for any other statement
 */
block_end_t parser_block_end(const parser_t *p) {
    if (p->next) {
        return BLOCK_END_NEXT; /* the rest of NEXT a, b, c */
    }
    switch (lexer_peek(&p->lx).type) {
    case TOK_NEXT:
        return BLOCK_END_NEXT;
    case TOK_LOOP:
        return BLOCK_END_LOOP;
    case TOK_WEND:
        return BLOCK_END_WEND;
    case TOK_ELSE:
        return BLOCK_END_ELSE;
    case TOK_ELSEIF:
        return BLOCK_END_ELSEIF;
    case TOK_CASE:
        return BLOCK_END_CASE;
    case TOK_END:
        break;
    default:
        return BLOCK_END_NONE;
    }

    /* END on its own ends the program; END IF and the others end a block. */
    switch (lexer_lookahead(&p->lx)) {
    case TOK_IF:
        return BLOCK_END_IF;
    case TOK_SELECT:
        return BLOCK_END_SELECT;
    case TOK_SUB:
        return BLOCK_END_SUB;
    case TOK_FUNCTION:
        return BLOCK_END_FUNCTION;
    case TOK_WITH:
        return BLOCK_END_WITH;
    case TOK_SCOPE:
        return BLOCK_END_SCOPE;
    case TOK_CONSTRUCTOR:
        return BLOCK_END_CONSTRUCTOR;
    case TOK_DESTRUCTOR:
        return BLOCK_END_DESTRUCTOR;
    case TOK_PROPERTY:
        return BLOCK_END_PROPERTY;
    case TOK_OPERATOR:
        return BLOCK_END_OPERATOR;
    case TOK_NAMESPACE:
        return BLOCK_END_NAMESPACE;
    case TOK_EXTERN:
        return BLOCK_END_EXTERN;
    default:
        return BLOCK_END_NONE;
    }
}

/**
 * The error for a block end that closes no open block.
 *
 * @param end  the block end
 * @return     its error, such as NEXT WITHOUT FOR
 */
static basic_error_code_t unopened_error(block_end_t end) {
    switch (end) {
    case BLOCK_END_NEXT:
        return BASIC_ERR_NEXT_WITHOUT_FOR;
    case BLOCK_END_LOOP:
        return BASIC_ERR_LOOP_WITHOUT_DO;
    case BLOCK_END_WEND:
        return BASIC_ERR_WEND_WITHOUT_WHILE;
    case BLOCK_END_ELSE:
    case BLOCK_END_ELSEIF:
        return BASIC_ERR_ELSE_WITHOUT_IF;
    case BLOCK_END_IF:
        return BASIC_ERR_END_IF_WITHOUT_IF;
    case BLOCK_END_SELECT:
        return BASIC_ERR_END_SELECT_WITHOUT_SELECT;
    case BLOCK_END_WITH:
        return BASIC_ERR_END_WITH_WITHOUT_WITH;
    case BLOCK_END_SCOPE:
        return BASIC_ERR_END_SCOPE_WITHOUT_SCOPE;
    case BLOCK_END_CASE:
        return BASIC_ERR_CASE_WITHOUT_SELECT;
    case BLOCK_END_NAMESPACE:
        return BASIC_ERR_END_NAMESPACE_WITHOUT_NAMESPACE;
    case BLOCK_END_EXTERN:
        return BASIC_ERR_END_EXTERN_WITHOUT_EXTERN;
    default:
        return BASIC_ERR_END_PROCEDURE_WITHOUT_PROCEDURE; /* END SUB, END OPERATOR ... */
    }
}

/**
 * The error for a block that is not ended where its statements stop, as
 * fbc says it: EXPECTED 'NEXT', EXPECTED 'END IF' and the others.
 *
 * @param ends  the block ends that end it (BLOCK_ENDS bits)
 * @return      its error; 0 for the program itself, which none ends
 */
static basic_error_code_t expected_end(uint32_t ends) {
    static const struct {
        block_end_t        end;
        basic_error_code_t error;
    } blocks[] = {
        { BLOCK_END_IF,          BASIC_ERR_EXPECTED_END_IF          },
        { BLOCK_END_SELECT,      BASIC_ERR_EXPECTED_END_SELECT      },
        { BLOCK_END_NEXT,        BASIC_ERR_EXPECTED_NEXT            },
        { BLOCK_END_LOOP,        BASIC_ERR_EXPECTED_LOOP            },
        { BLOCK_END_WEND,        BASIC_ERR_EXPECTED_WEND            },
        { BLOCK_END_SUB,         BASIC_ERR_EXPECTED_END_SUB         },
        { BLOCK_END_FUNCTION,    BASIC_ERR_EXPECTED_END_FUNCTION    },
        { BLOCK_END_WITH,        BASIC_ERR_EXPECTED_END_WITH        },
        { BLOCK_END_SCOPE,       BASIC_ERR_EXPECTED_END_SCOPE       },
        { BLOCK_END_CONSTRUCTOR, BASIC_ERR_EXPECTED_END_CONSTRUCTOR },
        { BLOCK_END_DESTRUCTOR,  BASIC_ERR_EXPECTED_END_DESTRUCTOR  },
        { BLOCK_END_PROPERTY,    BASIC_ERR_EXPECTED_END_PROPERTY    },
        { BLOCK_END_OPERATOR,    BASIC_ERR_EXPECTED_END_OPERATOR    },
        { BLOCK_END_NAMESPACE,   BASIC_ERR_EXPECTED_END_NAMESPACE   },
        { BLOCK_END_EXTERN,      BASIC_ERR_EXPECTED_END_EXTERN      },
    };

    for (uint32_t i = 0; i < sizeof blocks / sizeof blocks[0]; i++) {
        if (ends & BLOCK_ENDS(blocks[i].end)) {
            return blocks[i].error;
        }
    }
    return 0;
}

/**
 * The error for a block end where it ends nothing: inside a block, that
 * block's own end is expected (EXPECTED 'NEXT' for END IF in a FOR, as
 * fbc says), but ELSE and CASE are without their IF and SELECT; in the
 * program itself, it closes no open block (NEXT WITHOUT FOR).
 *
 * @param end   the block end
 * @param ends  the ends of the block being read (BLOCK_ENDS bits)
 * @return      the error
 */
basic_error_code_t parser_misplaced_end(block_end_t end, uint32_t ends) {
    basic_error_code_t expected = expected_end(ends);
    if (expected && end != BLOCK_END_ELSE && end != BLOCK_END_ELSEIF && end != BLOCK_END_CASE) {
        return expected;
    }
    return unopened_error(end);
}

/**
 * Reads a label if one is next: a name followed by ":", first on its line.
 *
 * @param p  the parser
 * @return   the LABEL node, or NULL if no label is next
 */
static ast_node_t *label(parser_t *p) {
    if (lexer_peek(&p->lx).type != TOK_IDENTIFIER || lexer_lookahead(&p->lx) != TOK_COLON
        || !at_line_start(p)) {
        return NULL;
    }
    parser_expect_unmarked(p, BASIC_ERR_DUPLICATED_DEFINITION);
    ast_node_t *node = parser_name(p, AST_LABEL);
    lexer_next(&p->lx);
    return node;
}

/**
 * Reads statements until the end of the source or a statement that ends
 * a block.
 *
 * @param p     the parser
 * @param ends  the block ends that stop it (BLOCK_ENDS bits); any other
 *              raises its error, such as NEXT WITHOUT FOR
 * @return      the statements, as a list
 */
static ast_node_t *block(parser_t *p, uint32_t ends) {
    ast_list_t list;
    ast_list_init(&list);

    for (;;) {
        /* NEXT a, b ends the loop around too, where it stands: before the
         * line's end, which ends that loop's statement. */
        if (p->next && !(ends & BLOCK_ENDS(BLOCK_END_NEXT))) {
            parser_raise(p, BASIC_ERR_NEXT_WITHOUT_FOR, p->next->line);
        }
        if (p->next) {
            return list.first;
        }

        /* Stop at the end of the source, or at a block end. */
        parser_skip_separators(p);
        token_t     t   = lexer_peek(&p->lx);
        block_end_t end = parser_block_end(p);
        if (t.type == TOK_SOURCE_END || (end != BLOCK_END_NONE && (ends & BLOCK_ENDS(end)))) {
            return list.first;
        }
        if (end != BLOCK_END_NONE) {
            parser_raise(p, parser_misplaced_end(end, ends), t.line);
        }

        /* A label, or a statement, which must end at ":" or the line's end. */
        ast_node_t *node = label(p);
        if (node && parser_declarations_only(p)) {
            parser_raise(p, parser_declarations_only(p), node->line);
        }
        if (!node) {
            node = parser_statement(p);
            if (lexer_peek(&p->lx).type == TOK_ELSE || !parser_at_statement_end(p)) {
                parser_junk(p);
            }
        }
        ast_list_add(&list, node);
    }
}

/**
 * Reads the body of a block: statements until one of the given ends, or
 * the end of the source, which the block's rule then checks for. The
 * block's first line must end where its rule stopped reading (WHILE x
 * (1): EXPECTED END-OF-LINE, as fbc says).
 *
 * @param p     the parser
 * @param ends  the block ends that stop it (BLOCK_ENDS bits)
 * @return      the statements, as a list
 */
ast_node_t *parser_body(parser_t *p, uint32_t ends) {
    if (!parser_at_statement_end(p)) {
        parser_junk(p);
    }
    return parser_statements(p, ends);
}

/**
 * Reads the statements of a block, as parser_body does, without looking
 * at what is left of the line before them (ELSE's may follow it on its
 * line).
 *
 * @param p     the parser
 * @param ends  the block ends that stop it (BLOCK_ENDS bits)
 * @return      the statements, as a list
 */
ast_node_t *parser_statements(parser_t *p, uint32_t ends) {
    p->depth++;
    ast_node_t *body = block(p, ends);
    p->depth--;
    return body;
}

/**
 * Reads the statements of a NAMESPACE or an EXTERN block, up to its END
 * NAMESPACE or END EXTERN. They stand as in the program itself, outside
 * any block: a SUB or TYPE may be among them, but nothing that runs.
 *
 * @param p      the parser
 * @param end    the end that ends it
 * @param error  the error for a statement that runs there
 * @return       the statements, as a list
 */
ast_node_t *parser_declarations_body(parser_t *p, block_end_t end, basic_error_code_t error) {
    basic_error_code_t outer = p->declarations;
    p->declarations          = error;
    ast_node_t *body         = block(p, BLOCK_ENDS(end));
    p->declarations          = outer;
    return body;
}

/**
 * Whether the statement being read stands directly in a NAMESPACE or an
 * EXTERN block, not in a procedure inside it, and if so the error for one
 * that runs.
 *
 * @param p  the parser
 * @return   that error, as the innermost block says it; 0 elsewhere
 */
basic_error_code_t parser_declarations_only(const parser_t *p) {
    return p->depth == 0 ? p->declarations : 0;
}

/**
 * Whether a statement may stand directly in a NAMESPACE or an EXTERN
 * block, as fbc allows (cCompStmtIsAllowed): declarations of variables,
 * CONSTs, TYPEs, ENUMs, procedures and namespaces, EXTERN blocks, and
 * USING; nothing that runs.
 *
 * @param p  the parser, at the statement's first token
 * @return   true if it may
 */
static bool declares(const parser_t *p) {
    switch (lexer_peek(&p->lx).type) {
    case TOK_DIM:
    case TOK_STATIC:
    case TOK_VAR:
    case TOK_CONST:
    case TOK_TYPE:
    case TOK_UNION:
    case TOK_ENUM:
    case TOK_SUB:
    case TOK_FUNCTION:
    case TOK_PROPERTY:
    case TOK_CONSTRUCTOR:
    case TOK_DESTRUCTOR:
    case TOK_OPERATOR:
    case TOK_VIRTUAL:
    case TOK_ABSTRACT:
    case TOK_DECLARE:
    case TOK_PRIVATE:
    case TOK_PUBLIC:
    case TOK_NAMESPACE:
    case TOK_EXTERN:
    case TOK_USING:
    case TOK_HASH:
        return true;
    default:
        return false;
    }
}

/**
 * Takes the end of a block, which must be next.
 *
 * @param p         the parser
 * @param end       the end expected
 * @param unclosed  the error if the source ends first, such as EXPECTED
 *                  'NEXT' (at READY.: BLOCK NOT ALLOWED AT READY)
 * @param line      the line the block starts on, for that error
 */
void parser_end_block(parser_t *p, block_end_t end, basic_error_code_t unclosed, uint32_t line) {
    if (lexer_halted(&p->lx)) {
        return; /* the source was stopped before it, for an error */
    }
    if (lexer_peek(&p->lx).type == TOK_SOURCE_END) {
        parser_raise(p, p->prompt ? BASIC_ERR_BLOCK_NOT_ALLOWED_AT_READY : unclosed, line);
    }
    if (parser_block_end(p) != end) {
        parser_unexpected(p);
    }
    if (p->next) {
        return; /* NEXT was read by the loop inside */
    }

    /* END IF and the others are two tokens; NEXT, LOOP and WEND one. */
    if (lexer_next(&p->lx).type == TOK_END) {
        lexer_next(&p->lx);
    }
}

/**
 * Looks past the parentheses that follow, without reading them.
 *
 * @param p  the parser, before the "("
 * @return   the token after the matching ")"
 */
token_type_t parser_after_group(parser_t *p) {
    lexer_state_t at    = lexer_save(&p->lx);
    int           depth = 0;
    token_type_t  t;
    do {
        t = lexer_next(&p->lx).type;
        depth += (t == TOK_PAREN_OPEN) - (t == TOK_PAREN_CLOSE);
    } while (depth > 0 && t != TOK_SOURCE_END);
    token_type_t after = lexer_peek(&p->lx).type;
    lexer_restore(&p->lx, at);
    return after;
}

/**
 * Reads one statement, choosing the rule by its first token.
 *
 * @param p  the parser
 * @return   the statement's node
 */
ast_node_t *parser_statement(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (parser_declarations_only(p) && !declares(p)) {
        parser_raise(p, parser_declarations_only(p), t.line);
    }
    /* In a procedure, CONSTRUCTOR(arguments) calls another constructor
     * (resolve_symbols); DESTRUCTOR starts one there, as for fbc (ILLEGAL
     * INSIDE FUNCTIONS), even in a member procedure that sees its own. */
    if (p->procedure && t.type == TOK_CONSTRUCTOR) {
        return rule_assignment(p);
    }
    if (parser_own_field(p, t) && t.type != TOK_DESTRUCTOR) {
        return rule_assignment(p);
    }
    if (rule_at_sixtyfour(p)) {
        return rule_sixtyfour_statement(p);
    }
    ast_node_t *poke = t.type == TOK_POKE ? rule_poke(p) : NULL;
    if (poke) {
        return poke; /* POKE type, address, value */
    }
    switch (t.type) {
    case TOK_IDENTIFIER:
    case TOK_THIS:
        return rule_assignment(p);
    case TOK_BASE:
        return rule_base_statement(p);
    case TOK_SWAP:
        return rule_swap(p);
    case TOK_MID:
        return rule_mid(p);
    case TOK_LSET:
    case TOK_RSET:
        return rule_lset(p);
    case TOK_ERASE:
        return rule_erase(p);
    case TOK_DELETE:
        return rule_delete(p);
    case TOK_PRINT:
        return rule_print(p);
    case TOK_WRITE:
        return rule_write(p);
    case TOK_WIDTH:
        return rule_width(p, false);
    case TOK_LPRINT:
        parser_raise(p, BASIC_ERR_ONLY_VALID_IN_LANG, t.line); /* as fbc in -lang fb */
    case TOK_INPUT:
        return rule_input(p);
    case TOK_LINE:
        return lexer_lookahead(&p->lx) == TOK_INPUT ? rule_input(p) : rule_line(p);
    case TOK_PSET:
    case TOK_PRESET:
        return rule_pset(p);
    case TOK_CIRCLE:
        return rule_circle(p);
    case TOK_PAINT:
        return rule_paint(p);
    case TOK_DRAW:
        return rule_draw(p);
    case TOK_VIEW:
    case TOK_WINDOW:
        return rule_view(p);
    case TOK_OPEN:
        return rule_open(p);
    case TOK_GET:
    case TOK_PUT:
        if (lexer_lookahead(&p->lx) != TOK_HASH) {
            return rule_image_get_put(p); /* the graphics statement */
        }
        return rule_get_put(p, false);
    case TOK_SEEK:
        return rule_seek(p);
    case TOK_CLOSE:
        return rule_close(p);
    case TOK_DATA:
        return rule_data(p);
    case TOK_READ:
        return rule_read(p);
    case TOK_RESTORE:
        return rule_restore(p);
    case TOK_SHOW:
        return rule_show(p);
    case TOK_HASH:
        /* The preprocessor reads a directive first on its line. */
        parser_raise(p, p->prompt ? BASIC_ERR_SYNTAX : BASIC_ERR_EXPECTED_END_OF_LINE,
                     lexer_line(&p->lx));
    case TOK_STATIC:
        if (rule_is_procedure(lexer_lookahead(&p->lx))) {
            return rule_static_procedure(p);
        }
        return rule_dim(p);
    case TOK_DIM:
        return rule_dim(p);
    case TOK_REDIM:
        return rule_redim(p);
    case TOK_VAR:
        return rule_var(p);
    case TOK_CONST:
        return rule_is_const_procedure(p) ? rule_virtual_procedure(p) : rule_const(p);
    case TOK_TYPE:
    case TOK_UNION:
        return rule_type_declaration(p);
    case TOK_ENUM:
        return rule_enum(p);
    case TOK_IF:
        return rule_if(p);
    case TOK_IIF:
    case TOK_CAST:
    case TOK_CPTR:
    case TOK_PROCPTR:
    case TOK_PAREN_OPEN:
    case TOK_STAR:
        return rule_converted_assignment(p);
    case TOK_FOR:
        return rule_for(p);
    case TOK_DO:
        return rule_do(p);
    case TOK_WHILE:
        return rule_while(p);
    case TOK_WITH:
        return rule_with(p);
    case TOK_SCOPE:
        return rule_scope(p);
    case TOK_NAMESPACE:
        return rule_namespace(p);
    case TOK_EXTERN:
        return rule_extern(p);
    case TOK_USING:
        return rule_using(p);
    case TOK_DOT:
        return rule_assignment(p);
    case TOK_SELECT:
        return rule_select(p);
    case TOK_FUNCTION:
    case TOK_PROPERTY:
        return lexer_lookahead(&p->lx) == TOK_EQUAL ? rule_result(p) : rule_procedure(p);
    case TOK_SUB:
    case TOK_CONSTRUCTOR:
    case TOK_DESTRUCTOR:
        return rule_procedure(p);
    case TOK_VIRTUAL:
    case TOK_ABSTRACT:
        return rule_virtual_procedure(p);
    case TOK_OPERATOR:
        /* Inside a procedure, OPERATOR = value sets an OPERATOR's result. */
        return p->depth > 0 ? rule_result(p) : rule_procedure(p);
    case TOK_DECLARE:
        return rule_declare(p);
    case TOK_PRIVATE:
    case TOK_PUBLIC:
        return rule_linkage(p);
    case TOK_OVERLOAD:
    case TOK_ANY:
    case TOK_BYVAL:
    case TOK_BYREF:
        parser_raise(p, BASIC_ERR_EXPECTED_END_OF_LINE, t.line); /* as fbc */
    case TOK_RESUME:
        parser_raise(p, BASIC_ERR_ONLY_VALID_IN_LANG, t.line);
    case TOK_NUMBER:
        /* A line number; a number after ":" is a value where none belongs. */
        parser_raise(p,
                     at_line_start(p) ? BASIC_ERR_ONLY_VALID_IN_LANG : BASIC_ERR_INVALID_DATA_TYPES,
                     t.line);
    case TOK_ERROR:
    case TOK_ERR:
        return rule_error(p);
    case TOK_GOSUB:
        parser_raise(p, BASIC_ERR_ONLY_VALID_IN_FBLITE, t.line);
    case TOK_ON:
    case TOK_GOTO:
    case TOK_EXIT:
    case TOK_CONTINUE:
    case TOK_RETURN:
    case TOK_END:
        return rule_jump(p);
    default:
        break;
    }

    /* The statements that are a keyword and a list of values; a conversion
     * may be assigned to; a run-time FUNCTION's name starts a call (or a
     * wrong assignment to it). */
    if (rule_is_command(t.type)) {
        return rule_command(p);
    }
    if (rule_conversion_type(t.type) != TOK_NONE) {
        return rule_converted_assignment(p);
    }
    if (token_runtime(t.type)) {
        return rule_assignment(p);
    }
    parser_junk(p); /* no statement starts so: fbc reads none, then wants the line's end */
}

/**
 * Reads the whole program, or the whole line typed at READY.
 *
 * @param p  the parser
 * @return   its statements, as a list (NULL if there are none)
 */
ast_node_t *parser_parse(parser_t *p) {
    return block(p, 0);
}

/**
 * Reads a whole program, after the variables fbc's main procedure has
 * before it: its parameters __FB_ARGC__, a LONG, which here is 1, as a
 * program is run without arguments, and __FB_ARGV__, a ZSTRING PTR PTR to
 * the arguments, here the program's name (its file's, ERMN in the main
 * program) and a 0 after it (fb-main.bas), in memory the program took.
 * They are the program's, not its procedures', and no constants; a DIM
 * of one again is DUPLICATED DEFINITION.
 *
 * @param p  the parser
 * @return   the statements, the main procedure's variables first
 */
ast_node_t *parser_parse_program(parser_t *p) {
    static const char main_variables[] =
        "DIM __FB_ARGC__ AS LONG = 1\n"
        "DIM __FB_ARGV__ AS ZSTRING PTR PTR = CALLOCATE(2, SIZEOF(ANY PTR))\n"
        "*__FB_ARGV__ = ERMN";
    static parser_t own;
    ast_node_t     *program = parser_parse(p);

    parser_init(&own, main_variables, sizeof main_variables - 1, false, p->arena, p->errors);
    ast_node_t *first = parser_parse(&own);
    ast_node_t *last  = first;
    while (last->next) {
        last = last->next;
    }
    last->next = program;
    return first;
}
