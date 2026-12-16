/*
 * The primary rule: the operands of expressions. A number, a string, an
 * expression in parentheses, a name (a variable, an array element or a
 * call of one's own FUNCTION, all written alike), maybe followed by a
 * record's fields (rooms(i).exits(2)), or a built-in function (builtins.c
 * lists them).
 */
#include "basic/builtins.h"
#include "basic/escape.h"
#include "basic/rules/rules.h"
#include "lib/lib.h"

/**
 * Reads one argument in parentheses, or notes that it was left out, as a
 * call may leave out those that are optional: f(, 2). Elsewhere one left
 * out is an error once the name is known (resolve_symbols).
 *
 * @param p  the parser
 * @return   the expression, or OMITTED
 */
static ast_node_t *argument(parser_t *p) {
    token_type_t next = lexer_peek(&p->lx).type;
    if (next == TOK_COMMA || next == TOK_PAREN_CLOSE) {
        return parser_node(p, AST_OMITTED, lexer_line(&p->lx));
    }
    return rule_expression(p);
}

/**
 * Reads arguments in parentheses: "(a, b)", or "()" for none; any may be
 * left out, "(, b)". When the program is parsed again for an error
 * (REPARSE), the "(" at the cut is not taken: fbc ends the operand before
 * it, and whatever is read next says what was expected there. A list the
 * cut leaves short of arguments has the error the analysis gave for it
 * (cut_short).
 *
 * @param p      the parser
 * @param flags  gets AST_PARENS added if there are parentheses
 * @return       the arguments, as a list; NULL if there are none or no
 *               parentheses follow
 */
ast_node_t *rule_arguments(parser_t *p, uint32_t *flags) {
    ast_list_t list;
    ast_list_init(&list);
    token_t t = lexer_peek(&p->lx);
    if (t.type == TOK_PAREN_OPEN && p->lx.source + t.offset == p->errors->cut) {
        return NULL;
    }
    if (!lexer_optional_match(&p->lx, TOK_PAREN_OPEN, NULL)) {
        return NULL;
    }
    *flags |= AST_PARENS;
    if (lexer_halted(&p->lx)) {
        *flags |= AST_HALTED; /* the source stops after the "(" */
        return NULL;
    }

    if (!lexer_optional_match(&p->lx, TOK_PAREN_CLOSE, NULL)) {
        do {
            ast_list_add(&list, argument(p));
        } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
        t = lexer_peek(&p->lx);
        if (t.type != TOK_PAREN_CLOSE && p->errors->cut_short) {
            parser_raise(p, p->errors->cut_short, t.line);
        }
        if (lexer_halted(&p->lx)) {
            *flags |= AST_HALTED; /* the source stops before the ")" */
        }
        lexer_match(&p->lx, TOK_PAREN_CLOSE);
    }
    return list.first;
}

/**
 * Reads the arguments of INSTR and INSTRREV, whose search may be written
 * ANY "abc", as in fbc: INSTR's second or third argument, which is then
 * its last, or INSTRREV's second.
 *
 * @param p     the parser
 * @param node  the BUILTIN: gets AST_PARENS, and AST_ANY_OF for ANY
 * @return      the arguments, as a list
 */
static ast_node_t *instr_arguments(parser_t *p, ast_node_t *node) {
    ast_list_t list;
    ast_list_init(&list);
    lexer_match(&p->lx, TOK_PAREN_OPEN);
    node->flags |= AST_PARENS;

    /* Before INSTR's last, or INSTRREV's second; anywhere else fbc
     * expects an expression. */
    uint32_t i = 0;
    do {
        bool search = node->op == TOK_INSTRREV ? i == 1 : i == 1 || i == 2;
        if (search && lexer_optional_match(&p->lx, TOK_ANY, NULL)) {
            node->flags |= AST_ANY_OF;
        }
        ast_list_add(&list, argument(p));
        i++;
    } while (!((node->flags & AST_ANY_OF) && node->op == TOK_INSTR)
             && lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    lexer_match(&p->lx, TOK_PAREN_CLOSE);
    return list.first;
}

/**
 * Reads the arguments of SCREEN as a function, as fbc's cScreenFunct
 * does: none, "()", or "(row, column)" with a colour flag after them if
 * wanted. One alone is EXPECTED ','; where no value starts after the "("
 * there are none, and ")" must follow.
 *
 * @param p     the parser
 * @param node  the BUILTIN: gets AST_PARENS if there are parentheses
 * @return      the arguments, as a list; NULL for none
 */
static ast_node_t *screen_arguments(parser_t *p, ast_node_t *node) {
    if (!lexer_optional_match(&p->lx, TOK_PAREN_OPEN, NULL)) {
        return NULL;
    }
    node->flags |= AST_PARENS;
    if (!rule_starts_operand(p)) {
        lexer_match(&p->lx, TOK_PAREN_CLOSE);
        return NULL;
    }

    ast_list_t list;
    ast_list_init(&list);
    ast_list_add(&list, rule_expression(p));
    lexer_match(&p->lx, TOK_COMMA);
    ast_list_add(&list, rule_expression(p));
    if (lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        ast_list_add(&list, rule_expression(p));
    }
    lexer_match(&p->lx, TOK_PAREN_CLOSE);
    return list.first;
}

/**
 * Reads the fields that follow a record: ".name" for each, with indexes
 * for an array field, as in rooms(i).spot.x or room.exits(2); "->name"
 * for a field of the record a pointer points to, p->x.
 *
 * @param p       the parser
 * @param record  the NAME the first field belongs to
 * @return        the last MEMBER, or the NAME if no field follows
 */
ast_node_t *rule_members(parser_t *p, ast_node_t *record) {
    return rule_members_at(p, record, NULL);
}

/**
 * Reads the fields that follow a record, as rule_members does, noting
 * where the last one's arguments start: for a member procedure's call as
 * a statement, "r.box (1 + 2) * 3, 4" is read again from there.
 *
 * @param p       the parser
 * @param record  the NAME the first field belongs to
 * @param before  gets where the last field's arguments start; may be NULL
 * @return        the last MEMBER, or the NAME if no field follows
 */
ast_node_t *rule_members_at(parser_t *p, ast_node_t *record, lexer_state_t *before) {
    token_type_t next = lexer_peek(&p->lx).type;
    while (next == TOK_DOT || next == TOK_ARROW) {
        token_t arrow = lexer_next(&p->lx);
        if (next == TOK_ARROW) {
            ast_node_t *deref = parser_node(p, AST_DEREF, arrow.line);
            deref->op         = TOK_ARROW;
            deref->a          = record;
            record            = deref;
        }
        token_t t = lexer_peek(&p->lx);
        if (t.type != TOK_IDENTIFIER && t.type < TOK_KEYWORD_FIRST) {
            parser_raise(p, BASIC_ERR_EXPECTED_IDENTIFIER, t.line); /* PRINT . */
        }
        ast_node_t *member = parser_field_name(p, AST_MEMBER);
        if (before) {
            *before = lexer_save(&p->lx);
        }
        member->b = record;
        member->a = rule_arguments(p, &member->flags);
        record    = member;
        next      = lexer_peek(&p->lx).type;
    }
    return record;
}

/**
 * Reads the characters of a string that follow it, s[i], as fbc reads
 * them after a variable, element, field or IIF (cStrIdxOrMemberDeref):
 * each an INDEX of what comes before, s[i][j] too, which is an error once
 * its type is known (check_types). After a pointer, p[i] is what it
 * points to i further on, whose fields may follow, p[i].x.
 *
 * @param p       the parser
 * @param string  what the first "[" follows
 * @return        the last INDEX, or the string if no "[" follows
 */
ast_node_t *rule_indexes(parser_t *p, ast_node_t *string) {
    while (lexer_peek(&p->lx).type == TOK_BRACKET_OPEN) {
        lexer_next(&p->lx);
        ast_node_t *node = parser_node(p, AST_INDEX, string->line);
        node->a          = string;
        node->b          = rule_expression(p);
        lexer_match(&p->lx, TOK_BRACKET_CLOSE);
        string = rule_members(p, node);
    }
    return string;
}

/**
 * Reads the calls through a procedure pointer that follow a value, as in
 * arr(1)(4), pick()(6) or (*fp)(x): each an INDIRECT of what comes before
 * (b), with its arguments (a), and maybe fields and characters after it.
 * Whether the value is a procedure pointer check_types knows: if not, fbc
 * stops at the "(", which the INDIRECT's text is for (semantic_cut).
 *
 * @param p       the parser
 * @param callee  what the first "(" follows
 * @return        the last INDIRECT, or the callee if no "(" follows
 */
ast_node_t *rule_calls(parser_t *p, ast_node_t *callee) {
    while (lexer_peek(&p->lx).type == TOK_PAREN_OPEN) {
        token_t     t    = lexer_peek(&p->lx);
        ast_node_t *node = parser_node(p, AST_INDIRECT, t.line);
        node->text       = p->lx.source + t.offset;
        node->a          = rule_arguments(p, &node->flags);
        if (!(node->flags & AST_PARENS)) {
            return callee; /* the "(" at the cut: fbc stops there */
        }
        node->b = callee;
        callee  = rule_indexes(p, rule_members(p, node));
    }
    return callee;
}

/**
 * Reads the characters of a string in parentheses, ("ab")[1], which fbc
 * takes of any string (cParentExpression): the first INDEX is marked
 * AST_PARENS for check_types.
 *
 * @param p       the parser
 * @param string  the expression in parentheses, with its fields
 * @return        the last INDEX, or the string if no "[" follows
 */
static ast_node_t *grouped_indexes(parser_t *p, ast_node_t *string) {
    ast_node_t *last  = rule_indexes(p, string);
    ast_node_t *first = last;
    while (first != string && first->a != string) {
        first = first->a;
    }
    if (first != string) {
        first->flags |= AST_PARENS;
    }
    return last;
}

/**
 * Adds text to a name being put together, in capitals, or in small
 * letters, or as it is.
 *
 * @param name    the name so far
 * @param n       its length; moved on
 * @param text    the text
 * @param length  its length
 * @param letters 'U' for capitals, 'L' for small letters, else as it is
 */
static void append(char *name, uint32_t *n, const char *text, uint32_t length, char letters) {
    for (uint32_t i = 0; i < length && *n < BASIC_NAME_MAX * 2 + 32; i++) {
        char c = text[i];
        if (letters == 'U' && c >= 'a' && c <= 'z') {
            c = (char)(c - 'a' + 'A');
        } else if (letters == 'L' && c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
        name[(*n)++] = c;
    }
}

/**
 * Adds the name of a word, a NUL-terminated text, as it is.
 *
 * @param name   the name so far
 * @param n      its length; moved on
 * @param word   the word
 * @param letters 'U', 'L' or as it is (append)
 */
static void append_word(char *name, uint32_t *n, const char *word, char letters) {
    uint32_t length = 0;
    while (word[length]) {
        length++;
    }
    append(name, n, word, length, letters);
}

/**
 * The name fbc gives the procedure being read, for __FUNCTION__: its
 * name in capitals, after its TYPE's for a member (T.M); "constructor",
 * "destructor", "operator." and the operator, NAME.property.get or
 * .set; __FB_MAINPROC__ outside any.
 *
 * @param p     the parser
 * @param name  gets the name
 * @return      its length
 */
static uint32_t routine_name(const parser_t *p, char *name) {
    const ast_node_t *r = p->routine;
    uint32_t          n = 0;
    if (!r) {
        append_word(name, &n, "__FB_MAINPROC__", ' ');
        return n;
    }
    if (r->d) {
        append(name, &n, r->d->text, r->d->length, 'U');
        append_word(name, &n, ".", ' ');
    }
    if (r->flags & (AST_CONSTRUCTOR | AST_DESTRUCTOR)) {
        append_word(name, &n, r->flags & AST_CONSTRUCTOR ? "constructor" : "destructor", ' ');
    } else if (r->flags & AST_OPERATOR) {
        const char *op = r->flags & AST_SELF ? token_self_name(r->oper) : NULL;
        op             = op ? op : token_name(r->oper); /* LET, CAST and the like */
        append_word(name, &n, "operator.", ' ');
        append_word(name, &n, op, 'L');
    } else {
        append(name, &n, r->text, r->length, 'U');
        if (r->flags & AST_PROPERTY) {
            append_word(name, &n, r->kind == AST_FUNCTION ? ".property.get" : ".property.set", ' ');
        }
    }
    return n;
}

/**
 * Reads __FUNCTION__ or __FUNCTION_NQ__, which the preprocessor leaves
 * (intrinsic.c): the name of the procedure it is in, as a string or as
 * a name, as fbc puts it in its place.
 *
 * @param p     the parser
 * @param kind  AST_STRING for __FUNCTION__, AST_NAME for __FUNCTION_NQ__
 * @return      its node
 */
static ast_node_t *function_name(parser_t *p, ast_kind_t kind) {
    token_t     t = lexer_next(&p->lx);
    char        name[BASIC_NAME_MAX * 2 + 32];
    uint32_t    n    = routine_name(p, name);
    char       *text = ast_alloc(p->arena, n + 1, t.line);
    ast_node_t *node = parser_node(p, kind, t.line);
    memcpy(text, name, n);
    node->text   = text;
    node->length = n;
    return node;
}

/**
 * Whether a token is the given word, written in any letters.
 *
 * @param p       the parser
 * @param t       the token
 * @param word    the word, in capitals
 * @param length  its length
 * @return        true if it is
 */
static bool at_word(const parser_t *p, token_t t, const char *word, uint32_t length) {
    ast_node_t name = { .text = p->lx.source + t.offset, .length = t.length };
    return t.type == TOK_IDENTIFIER && parser_same_name(&name, word, length);
}

/**
 * Reads a name a statement or an operand starts with: an identifier,
 * THIS, the record a member procedure was called for, a keyword that
 * names one of its fields (parser_own_field), or __FUNCTION_NQ__.
 *
 * @param p  the parser
 * @return   its NAME
 */
ast_node_t *rule_reference(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (at_word(p, t, "__FUNCTION_NQ__", 15)) {
        return function_name(p, AST_NAME);
    }
    if (t.type != TOK_THIS && t.type != TOK_CONSTRUCTOR && !parser_own_field(p, t)) {
        return parser_name(p, AST_NAME); /* CONSTRUCTOR: parser_statement chose it */
    }
    lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_NAME, t.line);
    node->text       = p->lx.source + t.offset;
    node->length     = t.length;
    return node;
}

/**
 * Appends a string literal to the one before it, as fbc joins adjacent
 * literals ("a" "b" is "ab"), each with its own escapes or none
 * (escape_string), in a copy in the arena.
 *
 * @param p     the parser
 * @param node  the STRING so far
 * @param t     the literal after it, already taken
 */
static void join(parser_t *p, ast_node_t *node, token_t t) {
    char *text = ast_alloc(p->arena, node->length + t.length + 1, t.line);
    memcpy(text, node->text, node->length);
    node->length +=
        escape_string(p->lx.source + t.offset, t.length, t.escapes, text + node->length);
    node->text = text;
}

/**
 * Makes the node for one string literal: its characters, the text as
 * written if it has neither doubled quotes nor escapes, else a copy in the
 * arena (escape_string).
 *
 * @param p  the parser
 * @param t  its token, already taken
 * @return   the STRING node
 */
static ast_node_t *string_node(parser_t *p, token_t t) {
    ast_node_t *node = parser_node(p, AST_STRING, t.line);
    node->text       = p->lx.source + t.offset;
    node->length     = t.length;
    if (t.quotes || t.escapes) {
        char *text   = ast_alloc(p->arena, t.length + 1, t.line);
        node->length = escape_string(node->text, t.length, t.escapes, text);
        node->text   = text;
    }
    return node;
}

/**
 * Makes the node for a literal: a number or a string.
 *
 * @param p  the parser
 * @param t  its token, already taken
 * @return   the node
 */
static ast_node_t *literal(parser_t *p, token_t t) {
    if (t.type == TOK_NUMBER) {
        ast_node_t *node = parser_node(p, AST_NUMBER, t.line);
        node->number     = t.number;
        node->whole      = t.whole;
        node->numeric    = t.kind;
        node->text       = p->lx.source + t.offset; /* tells 1 from 1.0 */
        node->length     = t.length;
        return node;
    }

    /* String literals side by side are one, as in fbc. */
    ast_node_t *node = string_node(p, t);
    while (lexer_peek(&p->lx).type == TOK_STRING_LITERAL) {
        join(p, node, lexer_next(&p->lx));
    }
    return node;
}

/**
 * Reads one string literal, without joining the ones after it, as fbc
 * reads INPUT's prompt.
 *
 * @param p  the parser, at the literal
 * @return   its STRING node
 */
ast_node_t *rule_string(parser_t *p) {
    return string_node(p, lexer_next(&p->lx));
}

/**
 * Reads the start of ".field" inside a WITH block: the "." stands for the
 * block's record, held in a variable without a name (rule_with). Outside
 * one, and written "..name" anywhere, it stands for the program itself:
 * the name is the one declared there, not a namespace's (resolve_symbols),
 * as fbc reads it (its hGlobalId).
 *
 * @param p  the parser
 * @return   a NAME of length 0, the fields to follow it; its op TOK_DOT
 *           for ".."
 */
ast_node_t *rule_with_record(parser_t *p) {
    token_t     dot  = lexer_peek(&p->lx);
    ast_node_t *node = parser_node(p, AST_NAME, dot.line);
    node->text       = p->lx.source + dot.offset;
    node->length     = 0;
    if (lexer_lookahead(&p->lx) == TOK_DOT) {
        lexer_next(&p->lx);
        node->op = TOK_DOT;
    }
    return node;
}

/**
 * Reads a name with its arguments or indexes and the fields after it, or
 * ".field" inside a WITH block: a variable, an array element, a call or a
 * field; and the characters of a string after it, s[i].
 *
 * @param p  the parser
 * @return   the NAME, or the last MEMBER
 */
ast_node_t *rule_named(parser_t *p) {
    if (lexer_peek(&p->lx).type == TOK_DOT) {
        return rule_indexes(p, rule_members(p, rule_with_record(p)));
    }
    ast_node_t *node = rule_reference(p);
    node->a          = rule_arguments(p, &node->flags);
    return rule_calls(p, rule_indexes(p, rule_members(p, node)));
}

/**
 * Reads BASE in a member procedure, the record it was called for seen as
 * of its TYPE's base, or BASE.BASE for the base's base and so on, the
 * field or member procedure to follow (FreeBASIC's BaseMemberAccess).
 * Without a "." after it, it is an error once it is known to stand where
 * it may (resolve_symbols).
 *
 * @param p  the parser
 * @return   its BASE node
 */
ast_node_t *rule_base(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_BASE, t.line);
    node->number     = 1;
    while (lexer_peek(&p->lx).type == TOK_DOT && lexer_lookahead(&p->lx) == TOK_BASE) {
        lexer_next(&p->lx);
        lexer_next(&p->lx);
        node->number++;
    }
    return node;
}

/**
 * Reads TYPE<type> value for a type that is no TYPE, as fbc's cAnonType
 * reads it: a starting value of the type, a whole expression (the
 * parentheses, if any, are its own: TYPE<UBYTE>(255) + 1 is 0). It
 * converts as a starting value does (check_types). ANY is INVALID DATA
 * TYPES, no ">" SYNTAX, as fbc says.
 *
 * @param p  the parser, after the "<"
 * @param t  the TYPE
 * @return   its CONVERT
 */
static ast_node_t *builtin_temporary(parser_t *p, token_t t) {
    ast_node_t *node = parser_node(p, AST_CONVERT, t.line);
    if (lexer_peek(&p->lx).type == TOK_ANY) {
        parser_raise(p, BASIC_ERR_INVALID_DATA_TYPES, t.line);
    }
    p->angled = true;
    rule_typed(p, node);
    p->angled = false;
    node->flags |= AST_INITIALIZER;
    if (!lexer_optional_match(&p->lx, TOK_GREATER, NULL)) {
        parser_raise(p, BASIC_ERR_SYNTAX, lexer_line(&p->lx)); /* TYPE<INTEGER(3) */
    }
    node->a = rule_expression(p);
    return node;
}

/**
 * Reads a record made on the spot: TYPE<name>(values), or TYPE(values)
 * with the TYPE taken from where the record goes. A value is an
 * initializer: TYPE<Room>("HALL", {1, 2, 3, 4}).
 *
 * @param p  the parser
 * @return   its RECORD
 */
static ast_node_t *temporary(parser_t *p) {
    token_t     t    = lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_RECORD, t.line);
    if (lexer_optional_match(&p->lx, TOK_LESS, NULL)) {
        token_type_t next = lexer_peek(&p->lx).type;
        if (next == TOK_CONST || next == TOK_ANY || rule_is_type_keyword(next)) {
            return builtin_temporary(p, t);
        }
        node->op = TOK_IDENTIFIER;
        node->c  = rule_type_name(p, AST_NAME);
        lexer_match(&p->lx, TOK_GREATER);
    } else if (lexer_peek(&p->lx).type != TOK_PAREN_OPEN) {
        parser_raise(p, BASIC_ERR_INCOMPLETE_TYPE, t.line); /* PRINT TYPE */
    }
    lexer_match(&p->lx, TOK_PAREN_OPEN);
    node->flags = AST_PARENS;
    if (lexer_optional_match(&p->lx, TOK_PAREN_CLOSE, NULL)) {
        return node;
    }
    node->a = rule_record_values(p);
    return node;
}

/**
 * Reads the values of a record written TYPE(values), after the "(" and
 * up to the ")" that ends them, which it takes.
 *
 * @param p  the parser, at the first value
 * @return   the values
 */
ast_node_t *rule_record_values(parser_t *p) {
    ast_list_t list;
    ast_list_init(&list);
    do {
        ast_list_add(&list, rule_initializer(p));
    } while (lexer_optional_match(&p->lx, TOK_COMMA, NULL));
    lexer_match(&p->lx, TOK_PAREN_CLOSE);
    return list.first;
}

/**
 * Makes the operand that stands in for one past where the source was
 * stopped for a parse error (lexer_halted): the analysis gives way to that
 * error once it reaches it (resolve_symbols). For a group in parentheses
 * the halt cuts off, it holds what the group has so far as a.
 *
 * @param p  the parser
 * @return   a NUMBER flagged HALTED
 */
static ast_node_t *halted_operand(parser_t *p) {
    ast_node_t *node = parser_node(p, AST_NUMBER, lexer_line(&p->lx));
    node->text       = "0";
    node->length     = 1;
    node->numeric    = TOK_INTEGER;
    node->flags      = AST_HALTED;
    return node;
}

/**
 * Raises fbc's error for a token where an operand belongs: EXPECTED
 * POINTER for "*" (fbc's dereference), SYNTAX for a run-time SUB's name
 * (x = CLS), else EXPECTED EXPRESSION.
 *
 * @param p  the parser
 */
__attribute__((noreturn)) static void missing_operand(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (t.type == TOK_BAD || token_runtime(t.type)) {
        parser_unexpected(p);
    }
    parser_raise(p, t.type == TOK_STAR ? BASIC_ERR_EXPECTED_POINTER : BASIC_ERR_EXPECTED_EXPRESSION,
                 t.line);
}

/**
 * Whether the next token can start an operand, with any sign or NOT
 * before it: a literal, "(", a name, or a keyword that is a function or a
 * run-time procedure's name. PRINT ends where none does, as in fbc.
 *
 * @param p  the parser
 * @return   true if it can
 */
bool rule_starts_operand(const parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    switch (t.type) {
    case TOK_NUMBER:
    case TOK_STRING_LITERAL:
    case TOK_PAREN_OPEN:
    case TOK_IDENTIFIER:
    case TOK_DOT:
    case TOK_THIS:
    case TOK_BASE:
    case TOK_TYPE:
    case TOK_CAST:
    case TOK_CPTR:
    case TOK_IIF:
    case TOK_RGB:
    case TOK_RGBA:
    case TOK_WIDTH:
    case TOK_VIEW:
    case TOK_SIZEOF:
    case TOK_MINUS:
    case TOK_PLUS:
    case TOK_NOT:
    case TOK_STAR:
    case TOK_NEW:
    case TOK_AT:
    case TOK_VARPTR:
    case TOK_STRPTR:
    case TOK_SADD:
    case TOK_PROCPTR:
    case TOK_GET:
    case TOK_PUT:
    case TOK_BAD:
        return true;
    default:
        return token_runtime(t.type) || builtin_function(t.type)
               || rule_conversion_type(t.type) != TOK_NONE || parser_own_field(p, t);
    }
}

/**
 * Checks the start of the arguments of one of fbc's intrinsic functions
 * (ABS, LEN ...), which fbc reads as "(" and an expression: EXPECTED '('
 * without one, EXPECTED EXPRESSION for "()".
 *
 * @param p  the parser, after the function's name
 */
static void intrinsic_open(parser_t *p) {
    if (lexer_peek(&p->lx).type != TOK_PAREN_OPEN) {
        parser_raise(p, BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, lexer_line(&p->lx));
    }
    if (lexer_lookahead(&p->lx) == TOK_PAREN_CLOSE) {
        lexer_next(&p->lx);
        missing_operand(p);
    }
}

/**
 * Whether a type is next in SIZEOF( or LEN(, as fbc tells one from an
 * expression (cTypeOrExpression): ANY, CONST, or a type's keyword that no
 * operator but "*" (STRING * n) or "<" follows, nor "(" or "[". A name is
 * left to resolve_symbols, which takes a TYPE's for the type.
 *
 * @param p  the parser, after the "("
 * @return   true if one is
 */
static bool type_follows(const parser_t *p) {
    token_type_t type = lexer_peek(&p->lx).type;
    token_type_t next = lexer_lookahead(&p->lx);
    if (type == TOK_ANY || type == TOK_CONST || type == TOK_TYPEOF) {
        return true;
    }
    if (!rule_is_type_keyword(type) || next == TOK_PAREN_OPEN || next == TOK_BRACKET_OPEN) {
        return false;
    }
    bool operator=(next >= TOK_PLUS && next <= TOK_GREATER_EQUAL) || token_operator(next);
    return !operator|| next == TOK_STAR || next == TOK_LESS;
}

/**
 * Whether LEN is next with a type in its parentheses, LEN(INTEGER), which
 * is SIZEOF's.
 *
 * @param p  the parser, at LEN
 * @return   true if it is
 */
static bool len_of_type(parser_t *p) {
    lexer_state_t before = lexer_save(&p->lx);
    lexer_next(&p->lx);
    bool type = lexer_optional_match(&p->lx, TOK_PAREN_OPEN, NULL) && type_follows(p);
    lexer_restore(&p->lx, before);
    return type;
}

/**
 * Reads SIZEOF(type or expression), or LEN(type), which gives the type's
 * size: its type as a DECL has it (ANY alone 0, ANY PTR a pointer's), or
 * the expression (a name of a TYPE among them, which resolve_symbols
 * takes for it).
 *
 * @param p  the parser, at SIZEOF or LEN
 * @return   its SIZEOF node
 */
static ast_node_t *size_of(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    intrinsic_open(p);
    lexer_next(&p->lx);

    ast_node_t  *node = parser_node(p, AST_SIZEOF, t.line);
    token_type_t next = lexer_lookahead(&p->lx);
    if (lexer_peek(&p->lx).type == TOK_ANY && next != TOK_PTR && next != TOK_POINTER) {
        lexer_next(&p->lx);
        node->op = TOK_ANY;
    } else if (type_follows(p)) {
        p->reference = true; /* SIZEOF(ZSTRING) is a character's */
        rule_typed(p, node);
        p->reference = false;
    } else {
        node->a = rule_expression(p);
    }
    lexer_match(&p->lx, TOK_PAREN_CLOSE);
    return node;
}

/**
 * Reads what may follow PROCPTR's procedure, as fbc's cProcPtrBody does:
 * ", [VIRTUAL] [ANY | type]". VIRTUAL asks for the procedure's slot in
 * its TYPE's table of virtual procedures (AST_VIRTUAL); a type, a SUB or
 * FUNCTION type, picks the procedure of that type, kept in the node's
 * body (which no walk goes into: resolve_symbols and check_types see to
 * it). ANY, or nothing, picks none. Anything else that is no type is
 * INVALID DATA TYPES, as fbc says.
 *
 * @param p     the parser, after the procedure
 * @param node  the ADDRESS
 */
static void procedure_type_argument(parser_t *p, ast_node_t *node) {
    if (!lexer_optional_match(&p->lx, TOK_COMMA, NULL)) {
        return;
    }
    if (lexer_optional_match(&p->lx, TOK_VIRTUAL, NULL)) {
        node->flags |= AST_VIRTUAL;
    }

    /* ANY alone is any type: ANY PTR is a type, which fits no procedure. */
    token_t      t    = lexer_peek(&p->lx);
    token_type_t next = lexer_lookahead(&p->lx);
    if (t.type == TOK_PAREN_CLOSE) {
        return;
    }
    if (t.type == TOK_ANY && next != TOK_PTR && next != TOK_POINTER) {
        lexer_next(&p->lx);
        return;
    }
    if (!rule_starts_type(t.type) && t.type != TOK_SUB && t.type != TOK_FUNCTION
        && t.type != TOK_ANY) {
        parser_raise(p, BASIC_ERR_INVALID_DATA_TYPES, t.line); /* PROCPTR(f, 3) */
    }
    node->body = parser_node(p, AST_CONVERT, t.line);
    rule_typed(p, node->body);
}

/**
 * Reads VARPTR(x), STRPTR(s), SADD(s) or PROCPTR(f): the address of a
 * variable, of a string's text, or of a SUB or FUNCTION. PROCPTR may say
 * which procedure, or ask for its slot (procedure_type_argument), and be
 * called on the spot.
 *
 * @param p  the parser, at the keyword
 * @return   its ADDRESS node, or the INDIRECT of a call after PROCPTR
 */
static ast_node_t *address_of(parser_t *p) {
    token_t t = lexer_next(&p->lx);
    intrinsic_open(p);
    lexer_next(&p->lx);
    ast_node_t *node = parser_node(p, AST_ADDRESS, t.line);
    node->op         = t.type == TOK_SADD ? TOK_STRPTR : t.type;
    node->a          = rule_expression(p);
    if (t.type != TOK_PROCPTR) {
        lexer_match(&p->lx, TOK_PAREN_CLOSE);
        return node;
    }

    /* PROCPTR(f, type), and a call of the pointer after it, PROCPTR(f)(1),
     * as fbc reads it. */
    procedure_type_argument(p, node);
    lexer_match(&p->lx, TOK_PAREN_CLOSE);
    return rule_calls(p, node);
}

/**
 * Reads an operand that may have "@" or "*" before it, as fbc's
 * HighestPrecExpression: the address of what follows, or what it points
 * to; each binds tighter than "^", and looser than the fields and indexes
 * after a name (*p.x is *(p.x)).
 *
 * @param p  the parser
 * @return   its node
 */
ast_node_t *rule_prefixed(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (t.type == TOK_AT || t.type == TOK_STAR) {
        lexer_next(&p->lx);
        ast_node_t *node = parser_node(p, t.type == TOK_AT ? AST_ADDRESS : AST_DEREF, t.line);
        node->op         = t.type;
        node->a          = rule_prefixed(p);
        return node;
    }
    if (t.type == TOK_VARPTR || t.type == TOK_STRPTR || t.type == TOK_SADD
        || t.type == TOK_PROCPTR) {
        return address_of(p);
    }
    return rule_primary(p);
}

/**
 * Reads an operand of an expression.
 *
 * @param p  the parser
 * @return   its node; raises fbc's error if no operand is next
 */
ast_node_t *rule_primary(parser_t *p) {
    token_t t = lexer_peek(&p->lx);
    if (lexer_halted(&p->lx)) {
        return halted_operand(p);
    }
    if (at_word(p, t, "__FUNCTION__", 12)) {
        return function_name(p, AST_STRING);
    }

    /* A literal, or an expression in parentheses. */
    if (t.type == TOK_NUMBER || t.type == TOK_STRING_LITERAL) {
        return literal(p, lexer_next(&p->lx));
    }
    if (t.type == TOK_PAREN_OPEN) {
        lexer_next(&p->lx);
        ast_node_t *inner = rule_expression(p);
        if (lexer_halted(&p->lx)) {
            ast_node_t *halted = halted_operand(p); /* (1, 2) cut off at its "," */
            halted->a          = inner;
            return halted;
        }
        lexer_match(&p->lx, TOK_PAREN_CLOSE);
        /* (r).x, (s)[0], (*fp)(x), as in FreeBASIC. */
        return rule_calls(p, grouped_indexes(p, rule_members(p, inner)));
    }
    if (t.type == TOK_TYPE) {
        return rule_members(p, temporary(p));
    }
    if (t.type == TOK_BASE) {
        return rule_members(p, rule_base(p));
    }
    if (rule_conversion_type(t.type) != TOK_NONE || t.type == TOK_CAST || t.type == TOK_CPTR) {
        return rule_conversion(p);
    }
    if (t.type == TOK_IIF) {
        return rule_indexes(p, rule_iif(p));
    }
    if (t.type == TOK_NEW) {
        return rule_new(p);
    }
    if (t.type == TOK_RGB || t.type == TOK_RGBA) {
        return rule_colour_macro(p);
    }
    if (t.type == TOK_WIDTH) {
        return rule_width(p, true);
    }
    if (t.type == TOK_VIEW) {
        return rule_view_print_function(p);
    }
    if (t.type == TOK_GET || t.type == TOK_PUT) {
        if (lexer_lookahead(&p->lx) != TOK_PAREN_OPEN) {
            missing_operand(p); /* GET without its (#n, ...) */
        }
        return rule_get_put(p, true);
    }
    if (t.type == TOK_SIZEOF || (t.type == TOK_LEN && len_of_type(p))) {
        return size_of(p);
    }

    /* A function of the SixtyFour namespace; a name, with or without
     * arguments, and any fields after it. */
    if (rule_at_sixtyfour(p)) {
        return rule_sixtyfour_value(p);
    }
    if (t.type == TOK_IDENTIFIER || t.type == TOK_DOT || t.type == TOK_THIS
        || parser_own_field(p, t)) {
        return rule_named(p);
    }

    /* PEEK(type, address); then a built-in function. */
    ast_node_t *peek = t.type == TOK_PEEK ? rule_peek(p) : NULL;
    if (peek) {
        return peek;
    }
    const builtin_t *sig = builtin_function(t.type);
    if (!sig) {
        missing_operand(p);
    }
    lexer_next(&p->lx);
    if (p->prompt && t.type == TOK_DIR) { /* for programs only: @$ lists the directory */
        parser_raise(p, BASIC_ERR_SYNTAX, t.line);
    }
    if (sig->min > 0 && !token_runtime(t.type) && !token_declared(t.type)) {
        intrinsic_open(p); /* the headers' are declared functions: FILELEN() is a count */
    }
    ast_node_t *node = parser_node(p, AST_BUILTIN, t.line);
    node->op         = t.type;
    if (t.type == TOK_INSTR || t.type == TOK_INSTRREV) {
        node->a = lexer_peek(&p->lx).type == TOK_PAREN_OPEN ? instr_arguments(p, node) : NULL;
    } else if (t.type == TOK_SCREEN) {
        node->a = screen_arguments(p, node);
    } else {
        node->a = rule_arguments(p, &node->flags);
    }

    /* After one an OPERATOR may stand for, ABS(r).x, a field of the
     * record it makes (resolve_symbols); after any other fbc stops at the
     * ".". */
    if (token_operator_function(t.type) && lexer_peek(&p->lx).type == TOK_DOT) {
        return rule_members(p, node);
    }

    /* A character of a run-time function's value, LEFT(s, 2)[0], is a
     * SYNTAX ERROR in fbc; after the others it stops at the "[". */
    if (token_runtime(t.type) && lexer_peek(&p->lx).type == TOK_BRACKET_OPEN) {
        parser_unexpected(p);
    }
    return node;
}
