/*
 * The print_tree visitor (visitors.h): writes a syntax tree as text.
 */
#include "basic/visitors/visitors.h"

/* Text being written into a buffer; what does not fit is counted, not
 * written. */
typedef struct {
    char    *out;
    uint32_t size;
    uint32_t used;
} writer_t;

static void put_type_name(writer_t *w, const ast_node_t *node);
static void put_node(writer_t *w, const ast_node_t *node);

/**
 * Writes some characters.
 *
 * @param w       the writer
 * @param text    the characters
 * @param length  how many
 */
static void put_text(writer_t *w, const char *text, uint32_t length) {
    for (uint32_t i = 0; i < length; i++) {
        if (w->used + 1 < w->size) {
            w->out[w->used] = text[i];
        }
        w->used++;
    }
}

/**
 * Writes a NUL-terminated string.
 *
 * @param w  the writer
 * @param s  the string
 */
static void put(writer_t *w, const char *s) {
    while (*s) {
        put_text(w, s++, 1);
    }
}

/**
 * Writes a whole number of up to 19 digits.
 *
 * @param w  the writer
 * @param n  the number
 */
static void put_whole(writer_t *w, uint64_t n) {
    char     digits[20];
    uint32_t count = 0;
    do {
        digits[count++] = (char)('0' + n % 10);
        n /= 10;
    } while (n > 0);
    while (count > 0) {
        put_text(w, &digits[--count], 1);
    }
}

/**
 * Writes a number at or above 0 and below 10^15, with up to 9 decimals.
 *
 * @param w  the writer
 * @param x  the number
 */
static void put_fixed(writer_t *w, double x) {
    uint64_t whole = (uint64_t)x;
    uint64_t frac  = (uint64_t)((x - (double)whole) * 1e9 + 0.5);
    if (frac >= 1000000000u) {
        whole++;
        frac = 0;
    }
    put_whole(w, whole);
    if (frac == 0) {
        return;
    }

    /* The decimals, without the zeros at the end. */
    char digits[9];
    int  count = 9;
    for (int i = 8; i >= 0; i--, frac /= 10) {
        digits[i] = (char)('0' + frac % 10);
    }
    while (digits[count - 1] == '0') {
        count--;
    }
    put(w, ".");
    put_text(w, digits, (uint32_t)count);
}

/**
 * Writes a number: plainly if it is moderate, else as mantissa E exponent.
 * Good enough to show a tree; PRINT's own formatting is interpreter/number.c's.
 *
 * @param w  the writer
 * @param x  the number
 */
static void put_number(writer_t *w, double x) {
    if (x < 0) {
        put(w, "-");
        x = -x;
    }
    if (x - x != 0) {
        put(w, x == x ? "INF" : "NAN");
        return;
    }
    if (x == 0 || (x >= 1e-4 && x < 1e15)) {
        put_fixed(w, x);
        return;
    }

    /* Scale into 1 .. 10, counting the powers of ten. */
    int exponent = 0;
    while (x >= 10) {
        x /= 10;
        exponent++;
    }
    while (x < 1) {
        x *= 10;
        exponent--;
    }
    put_fixed(w, x);
    put(w, exponent < 0 ? "E-" : "E");
    put_whole(w, (uint64_t)(exponent < 0 ? -exponent : exponent));
}

/**
 * Writes the nodes of a list, separated by a string.
 *
 * @param w          the writer
 * @param list       the first node
 * @param separator  what goes between them
 */
static void put_list(writer_t *w, const ast_node_t *list, const char *separator) {
    for (const ast_node_t *n = list; n; n = n->next) {
        put_node(w, n);
        if (n->next) {
            put(w, separator);
        }
    }
}

/**
 * Writes a block of statements in braces.
 *
 * @param w     the writer
 * @param list  the statements
 */
static void put_block(writer_t *w, const ast_node_t *list) {
    put(w, " {");
    put_list(w, list, " ");
    put(w, "}");
}

/**
 * Writes " " and a node, if there is one.
 *
 * @param w     the writer
 * @param node  the node, or NULL
 */
static void put_part(writer_t *w, const ast_node_t *node) {
    if (node) {
        put(w, " ");
        put_node(w, node);
    }
}

/**
 * Writes a name with its arguments in parentheses, if it has any.
 *
 * @param w     the writer
 * @param name  the name
 * @param node  the node, whose a holds the arguments
 */
static void put_call(writer_t *w, const char *name, const ast_node_t *node) {
    put(w, name);
    if (node->flags & AST_PARENS) {
        put(w, "(");
        put_list(w, node->a, ", ");
        put(w, ")");
    }
}

/**
 * Writes a string literal in quotes, a quote in it written twice.
 *
 * @param w     the writer
 * @param node  the STRING
 */
static void put_string(writer_t *w, const ast_node_t *node) {
    put(w, "\"");
    for (uint32_t i = 0; i < node->length; i++) {
        put_text(w, node->text + i, 1);
        if (node->text[i] == '"') {
            put_text(w, node->text + i, 1);
        }
    }
    put(w, "\"");
}

/**
 * Writes the node's own text: a name or a label.
 *
 * @param w     the writer
 * @param node  the node
 */
static void put_name(writer_t *w, const ast_node_t *node) {
    put_text(w, node->text, node->length);
}

/**
 * Writes a NAME with what it is inside, each before a ".": Space.Type.
 *
 * @param w     the writer
 * @param node  the NAME, with the NAME it is inside in b, if any
 */
static void put_qualified(writer_t *w, const ast_node_t *node) {
    if (node->b) {
        put_qualified(w, node->b);
        put(w, ".");
    }
    put_name(w, node);
}

/**
 * Writes NEW: (NEW (address) type value) or (NEW type[count] {ANY}).
 *
 * @param w     the writer
 * @param node  the NEW
 */
static void put_new(writer_t *w, const ast_node_t *node) {
    put(w, "(NEW");
    if (node->d) {
        put(w, " (");
        put_node(w, node->d);
        put(w, ")");
    }
    put(w, " ");
    put_type_name(w, node->c);
    if (node->flags & AST_ARRAY) {
        put(w, "[");
        put_node(w, node->b);
        put(w, (node->flags & AST_UNMADE) ? "] {ANY}" : "]");
    }
    put_part(w, node->a);
    put(w, ")");
}

/**
 * Writes a procedure pointer's type: SUB(parameters), or FUNCTION(
 * parameters) AS type.
 *
 * @param w        the writer
 * @param pointee  its POINTEE, of op TOK_SUB or TOK_FUNCTION
 */
static void put_procedure_type(writer_t *w, const ast_node_t *pointee) {
    const ast_node_t *signature = pointee->body;
    put(w, token_name(pointee->op));
    put(w, "(");
    put_list(w, signature->a, ", ");
    put(w, ")");
    if (pointee->op == TOK_FUNCTION) {
        put(w, " AS ");
        put_type_name(w, signature);
    }
}

/**
 * Writes an expression node.
 *
 * @param w     the writer
 * @param node  the node
 */
static void put_expression(writer_t *w, const ast_node_t *node) {
    switch (node->kind) {
    case AST_NUMBER:
        put_number(w, node->number);
        break;
    case AST_STRING:
        put_string(w, node);
        break;
    case AST_NAME:
        put_name(w, node);
        if (node->flags & AST_PARENS) {
            put_call(w, "", node);
        }
        break;
    case AST_BUILTIN:
        put_call(w, token_name(node->op), node);
        break;
    case AST_MEMBER:
        put_node(w, node->b);
        put(w, ".");
        put_name(w, node);
        put_call(w, "", node);
        break;
    case AST_LIST:
        put(w, "{");
        put_list(w, node->a, ", ");
        put(w, "}");
        break;
    case AST_RECORD:
        put(w, (node->flags & AST_INITIALIZER) ? "" : "TYPE");
        if (node->c) {
            put(w, "<");
            put_name(w, node->c);
            put(w, ">");
        }
        put_call(w, "", node);
        break;
    case AST_CONVERT:
    case AST_SIZEOF:
        put(w, node->kind == AST_SIZEOF ? "(SIZEOF " : "(");
        if (node->op == TOK_TYPEOF || node->op == TOK_PTR) {
            put_type_name(w, node);
        } else if (node->c) {
            put_name(w, node->c);
        } else {
            put(w, token_name(node->op));
        }
        put_part(w, node->a);
        put(w, ")");
        break;
    case AST_IIF:
        put(w, "(IIF");
        put_part(w, node->a);
        put_part(w, node->b);
        put_part(w, node->c);
        put(w, ")");
        break;
    case AST_INDEX:
        put(w, "(INDEX");
        put_part(w, node->a);
        put_part(w, node->b);
        put(w, ")");
        break;
    case AST_OMITTED:
        put(w, "_");
        break;
    case AST_NEW:
        put_new(w, node);
        break;
    case AST_INDIRECT:
        put_node(w, node->b); /* arr(0)(2): a call through a procedure pointer */
        put_call(w, "", node);
        break;
    case AST_BITS:
        put(w, "(BITS");
        put_part(w, node->a);
        put(w, ")");
        break;

    default: /* AST_UNARY, AST_BINARY */
        put(w, "(");
        put(w, token_name(node->op));
        put_part(w, node->a);
        put_part(w, node->b);
        put(w, ")");
        break;
    }
}

/**
 * Writes a type: its keyword, the name of a TYPE, or STRING * n and
 * ZSTRING * n with n's expression, after CONST if it was written; a
 * pointer's as the type it points to and PTR.
 *
 * @param w     the writer
 * @param node  the DECL or FUNCTION it belongs to
 */
static void put_type_name(writer_t *w, const ast_node_t *node) {
    if (node->flags & AST_READONLY) {
        put(w, "CONST ");
    }
    if (node->op == TOK_IDENTIFIER) {
        put_qualified(w, node->c); /* Type.Enum, Space.Type */
        return;
    }
    if (node->op == TOK_PTR && (node->c->op == TOK_SUB || node->c->op == TOK_FUNCTION)) {
        put_procedure_type(w, node->c);
        return;
    }
    if (node->op == TOK_PTR) {
        put_type_name(w, node->c);
        put(w, " PTR");
        return;
    }
    if (node->op == TOK_TYPEOF) {
        put(w, "TYPEOF(");
        put_node(w, node->c->a);
        put(w, ")");
        return;
    }
    put(w, (node->flags & AST_ZSTRING) ? "ZSTRING" : token_name(node->op));
    if (node->op == TOK_STRING && node->c) {
        put(w, " * ");
        put_node(w, node->c);
    }
}

/**
 * Writes a DECL: (name(dimensions) TYPE = value), with BYREF or BYVAL.
 *
 * @param w     the writer
 * @param node  the node
 */
static void put_decl(writer_t *w, const ast_node_t *node) {
    put(w, "(");
    put(w, (node->flags & AST_BYREF) ? "BYREF " : (node->flags & AST_BYVAL) ? "BYVAL " : "");
    if (node->d) {
        put_node(w, node->d);
    } else {
        put_name(w, node);
    }
    if (node->flags & AST_ARRAY) {
        put(w, "(");
        put_list(w, node->a, ", ");
        put(w, ")");
    }
    if (node->op != TOK_NONE) {
        put(w, " ");
        put_type_name(w, node);
    }
    if (node->b) {
        put(w, " = ");
        put_node(w, node->b);
    }
    put(w, ")");
}

/**
 * Writes the head of a statement: "(" and its keyword.
 *
 * @param w        the writer
 * @param keyword  the keyword
 */
static void put_head(writer_t *w, const char *keyword) {
    put(w, "(");
    put(w, keyword);
}

/**
 * Writes a statement's operands in a, as a list, after a space each.
 *
 * @param w     the writer
 * @param node  the statement
 */
static void put_operands(writer_t *w, const ast_node_t *node) {
    for (const ast_node_t *n = node->a; n; n = n->next) {
        put(w, " ");
        put_node(w, n);
    }
}

/**
 * Writes a declaration statement: DIM, STATIC, REDIM, VAR or CONST.
 *
 * @param w     the writer
 * @param node  the node
 */
static void put_declaration(writer_t *w, const ast_node_t *node) {
    static const char *const names[] = {
        [AST_DIM] = "DIM", [AST_REDIM] = "REDIM", [AST_VAR] = "VAR", [AST_CONST] = "CONST"
    };
    bool external = node->kind == AST_DIM && (node->flags & AST_EXTERN);
    put_head(w, external ? "EXTERN" : (node->flags & AST_STATIC) ? "STATIC" : names[node->kind]);
    put(w, (node->flags & AST_SHARED) && !external ? " SHARED" : "");
    put(w, (node->flags & AST_PRESERVE) ? " PRESERVE" : "");
    put_operands(w, node);
    put(w, ")");
}

/**
 * Writes a loop, FOR, DO or WHILE, or a WITH block.
 *
 * @param w     the writer
 * @param node  the node
 */
static void put_loop(writer_t *w, const ast_node_t *node) {
    put_head(w, node->kind == AST_FOR     ? "FOR"
                : node->kind == AST_DO    ? "DO"
                : node->kind == AST_WHILE ? "WHILE"
                                          : "WITH");
    if (node->kind == AST_FOR) {
        put_part(w, node->a);
        put_part(w, node->b);
        put_part(w, node->c);
        if (node->d) {
            put(w, " STEP");
            put_part(w, node->d);
        }
    } else if (node->a && !(node->flags & AST_TEST_AT_END)) {
        put(w, node->op == TOK_UNTIL ? " UNTIL" : node->kind == AST_DO ? " WHILE" : "");
        put_part(w, node->a);
    }
    put_block(w, node->body);

    /* DO ... LOOP WHILE: the test after the block. */
    if (node->flags & AST_TEST_AT_END) {
        put(w, node->op == TOK_UNTIL ? " LOOP UNTIL" : " LOOP WHILE");
        put_part(w, node->a);
    }
    put(w, ")");
}

/**
 * Writes an IF: (IF condition {then} {else}).
 *
 * @param w     the writer
 * @param node  the node
 */
static void put_if(writer_t *w, const ast_node_t *node) {
    put_head(w, (node->flags & AST_ELSEIF) ? "ELSEIF" : "IF");
    put_part(w, node->a);
    put_block(w, node->body);
    if (node->b) {
        put_block(w, node->b);
    }
    put(w, ")");
}

/**
 * Writes a SELECT or one of its CASEs.
 *
 * @param w     the writer
 * @param node  the node
 */
static void put_select(writer_t *w, const ast_node_t *node) {
    if (node->kind == AST_SELECT) {
        put_head(w, "SELECT");
        put_part(w, node->a);
    } else {
        put_head(w, (node->flags & AST_CASE_ELSE) ? "CASE ELSE" : "CASE");
        put_operands(w, node);
    }
    put_block(w, node->body);
    put(w, ")");
}

/**
 * Writes the head of a SUB, FUNCTION, CONSTRUCTOR, DESTRUCTOR, PROPERTY or
 * OPERATOR, or of its DECLARE: (SUB Type.name, (DECLARE CONSTRUCTOR,
 * (DESTRUCTOR Type, (PROPERTY Type.name, (OPERATOR Type.+=.
 *
 * @param w     the writer
 * @param node  the node
 * @param sub   true for a SUB
 */
static void put_procedure_head(writer_t *w, const ast_node_t *node, bool sub) {
    bool special = node->flags & (AST_CONSTRUCTOR | AST_DESTRUCTOR);
    put_head(w, node->kind == AST_DECLARE ? "DECLARE " : "");
    put(w, (node->flags & AST_CONST_SELF) ? "CONST " : "");
    put(w, (node->flags & AST_CONSTRUCTOR)  ? "CONSTRUCTOR"
           : (node->flags & AST_DESTRUCTOR) ? "DESTRUCTOR"
           : (node->flags & AST_PROPERTY)   ? "PROPERTY "
           : (node->flags & AST_OPERATOR)   ? "OPERATOR "
           : sub                            ? "SUB "
                                            : "FUNCTION ");
    if (special) {
        put(w, node->kind == AST_DECLARE ? "" : " ");
    } else if (node->d) {
        put_qualified(w, node->d);
        put(w, ".");
    }
    if (!special || node->kind != AST_DECLARE) {
        put_name(w, node);
    }
}

/**
 * Writes a SUB or FUNCTION: (SUB name (parameters) TYPE {body}).
 *
 * @param w     the writer
 * @param node  the node
 */
static void put_procedure(writer_t *w, const ast_node_t *node) {
    bool sub = node->kind == AST_SUB || (node->kind == AST_DECLARE && node->op == TOK_NONE);
    put_procedure_head(w, node, sub);
    put(w, " (");
    put_list(w, node->a, " ");
    put(w, ")");
    if (!sub) {
        put(w, " ");
        put_type_name(w, node);
    }
    if (node->kind != AST_DECLARE) {
        put_block(w, node->body);
    }
    put(w, ")");
}

/**
 * Writes an ENUM: (ENUM name {elements}), (ENUM EXPLICIT name {elements}).
 *
 * @param w     the writer
 * @param node  the node
 */
static void put_enum(writer_t *w, const ast_node_t *node) {
    put_head(w, (node->flags & AST_EXPLICIT) ? "ENUM EXPLICIT " : "ENUM ");
    put_name(w, node);
    put_block(w, node->a);
    put(w, ")");
}

/**
 * Writes a NAMESPACE: (NAMESPACE name {statements}), or USING:
 * (USING names).
 *
 * @param w     the writer
 * @param node  the node
 */
static void put_namespace(writer_t *w, const ast_node_t *node) {
    if (node->kind == AST_USING) {
        put_head(w, "USING");
        for (const ast_node_t *name = node->a; name; name = name->next) {
            put(w, " ");
            put_qualified(w, name);
        }
        put(w, ")");
        return;
    }
    put_head(w, "NAMESPACE ");
    put_name(w, node);
    put_block(w, node->body);
    put(w, ")");
}

/**
 * Writes a TYPE: (TYPE name {fields} {member procedures} ENUMs); a UNION
 * alike, (UNION name ...), its groups' fields among the others.
 *
 * @param w     the writer
 * @param node  the node
 */
static void put_type(writer_t *w, const ast_node_t *node) {
    put_head(w, (node->flags & AST_UNION) ? "UNION " : "TYPE ");
    put_name(w, node);
    if (!node->a) {
        put(w, " AS ");
        put_type_name(w, node);
    } else {
        put_block(w, node->a);
    }
    if (node->b) {
        put_block(w, node->b);
    }
    for (const ast_node_t *inner = node->op == TOK_NONE ? node->c : NULL; inner;
         inner                   = inner->next) {
        put(w, " ");
        put_enum(w, inner);
    }
    put(w, ")");
}

/**
 * Writes an INPUT: (INPUT #file "prompt" ; variables), LINE INPUT alike;
 * (INPUT; ...) for one that keeps the cursor on the line.
 *
 * @param w     the writer
 * @param node  the node
 */
static void put_input(writer_t *w, const ast_node_t *node) {
    put_head(w, (node->flags & AST_LINE_INPUT) ? "LINE INPUT" : "INPUT");
    put(w, (node->flags & AST_STAY) ? ";" : "");
    if (node->c) {
        put(w, " #");
        put_node(w, node->c);
    }
    if (node->a) {
        put_part(w, node->a);
    }
    if (node->op && !node->c) {
        put(w, " ");
        put(w, token_name(node->op));
    }
    for (const ast_node_t *n = node->b; n; n = n->next) {
        put_part(w, n);
    }
    put(w, ")");
}

/**
 * Writes the image a graphics statement draws on, if any: " [image]".
 *
 * @param w      the writer
 * @param image  the image's expression, or NULL
 */
static void put_image(writer_t *w, const ast_node_t *image) {
    if (image) {
        put(w, " [");
        put_node(w, image);
        put(w, "]");
    }
}

/**
 * Writes a point, or PSET or LINE: (PSET [image] point colour), (LINE
 * [image] point point colour B style), a part left out before one that
 * is there as "_".
 *
 * @param w     the writer
 * @param node  the node
 */
static void put_graphics(writer_t *w, const ast_node_t *node) {
    if (node->kind == AST_POINT) {
        put(w, (node->flags & AST_STEP) ? "STEP (" : "(");
        put_node(w, node->a);
        put(w, ", ");
        put_node(w, node->b);
        put(w, ")");
        return;
    }

    bool box = node->kind == AST_LINE && (node->flags & AST_BOX);
    put_head(w, node->kind == AST_LINE ? "LINE" : (node->flags & AST_PRESET) ? "PRESET" : "PSET");
    put_image(w, node->body);
    put(w, node->kind == AST_LINE && !node->a ? " _" : "");
    put_part(w, node->a);
    put_part(w, node->b);
    put(w, !node->c && (box || node->d) ? " _" : "");
    put_part(w, node->c);
    put(w, (node->flags & AST_FILLED) ? " BF" : box ? " B" : node->d ? " _" : "");
    put_part(w, node->d);
    put(w, ")");
}

/**
 * Writes a PUT_MODE, as written: its word, and its value, or CUSTOM's
 * FUNCTION and parameter.
 *
 * @param w     the writer
 * @param mode  the PUT_MODE
 */
static void put_mode(writer_t *w, const ast_node_t *mode) {
    static const char *const words[] = { "PSET",  "PRESET", "AND",   "OR",  "XOR",
                                         "TRANS", "ALPHA",  "ALPHA", "ADD", "CUSTOM" };
    put(w, " ");
    put(w, words[mode->whole]);
    put_part(w, mode->b);
    put_part(w, mode->c);
}

/**
 * Writes GET, PUT or DRAW STRING: (GET [image] point - point image),
 * (PUT [image] point image [point - point] mode), (DRAW STRING [image]
 * point text colour font mode), a part left out before one that is there
 * as "_".
 *
 * @param w     the writer
 * @param node  the IMAGE_GET, IMAGE_PUT or DRAW_STRING
 */
static void put_image_statement(writer_t *w, const ast_node_t *node) {
    const ast_node_t *mode = node->d;
    put_head(w, node->kind == AST_IMAGE_GET   ? "GET"
                : node->kind == AST_IMAGE_PUT ? "PUT"
                                              : "DRAW STRING");
    put_image(w, node->a);
    put_part(w, node->b);
    if (node->kind == AST_IMAGE_GET && node->b) {
        put(w, " -");
        put_part(w, node->b->next);
    }
    put_part(w, node->c);
    if (mode && node->kind == AST_IMAGE_PUT && mode->a) {
        put_part(w, mode->a);
        put(w, " -");
        put_part(w, mode->a->next);
    }
    if (mode && node->kind == AST_DRAW_STRING) {
        put(w, !mode->a && mode->d ? " _" : "");
        put_part(w, mode->a);
        put_part(w, mode->d);
    }
    if (mode) {
        put_mode(w, mode);
    }
    put(w, ")");
}

/**
 * Writes CIRCLE: (CIRCLE [image] centre colour radius start end aspect F), a
 * part left out before one that is there as "_".
 *
 * @param w     the writer
 * @param node  the CIRCLE
 */
static void put_circle(writer_t *w, const ast_node_t *node) {
    put_head(w, "CIRCLE");
    put_image(w, node->body);
    put_part(w, node->a);
    put(w, node->c ? "" : " _");
    put_part(w, node->c);
    for (const ast_node_t *v = node->b; v; v = v->next) {
        put(w, v->kind == AST_OMITTED ? " _" : "");
        put_part(w, v->kind == AST_OMITTED ? NULL : v);
    }
    put(w, (node->flags & AST_FILLED) ? " F)" : ")");
}

/**
 * Writes VIEW or WINDOW: (VIEW [SCREEN] point - point fill border), a
 * fill left out before a border as "_".
 *
 * @param w     the writer
 * @param node  the VIEW or WINDOW
 */
static void put_view(writer_t *w, const ast_node_t *node) {
    put_head(w, node->kind == AST_VIEW ? "VIEW" : "WINDOW");
    put(w, (node->flags & AST_SCREEN) ? " SCREEN" : "");
    if (node->a) {
        put_part(w, node->a);
        put(w, " -");
        put_part(w, node->a->next);
    }
    put(w, !node->c && node->d ? " _" : "");
    put_part(w, node->c);
    put_part(w, node->d);
    put(w, ")");
}

/**
 * Writes VIEW PRINT: (VIEW PRINT [top TO bottom]).
 *
 * @param w     the writer
 * @param node  the VIEW_PRINT
 */
static void put_view_print(writer_t *w, const ast_node_t *node) {
    put_head(w, "VIEW PRINT");
    if (node->a) {
        put_part(w, node->a);
        put(w, " TO");
        put_part(w, node->b);
    }
    put(w, ")");
}

/**
 * Writes OPEN: (OPEN name MODE [ACCESS READ WRITE] #number [LEN n]).
 *
 * @param w     the writer
 * @param node  the node
 */
static void put_open(writer_t *w, const ast_node_t *node) {
    uint32_t access = (uint32_t)node->number;
    put_head(w, "OPEN");
    put_part(w, node->a);
    put(w, " ");
    put(w, token_name(node->op));
    put(w, access ? " ACCESS" : "");
    put(w, (access & OPEN_READ) ? " READ" : "");
    put(w, (access & OPEN_WRITE) ? " WRITE" : "");
    put(w, " #");
    put_node(w, node->b);
    if (node->c) {
        put(w, " LEN ");
        put_node(w, node->c);
    }
    put(w, ")");
}

/**
 * Writes a part of a statement, or _ where it is left out.
 *
 * @param w     the writer
 * @param node  the part, or NULL
 */
static void put_node_or(writer_t *w, const ast_node_t *node) {
    if (node) {
        put_node(w, node);
    } else {
        put(w, "_");
    }
}

/**
 * Writes GET or PUT: (GET #number place data count bytes), a part left
 * out as _; GET(...) for the function. SEEK: (SEEK #number place).
 *
 * @param w     the writer
 * @param node  the node
 */
static void put_get_put(writer_t *w, const ast_node_t *node) {
    put_head(w, node->kind == AST_GET ? "GET" : node->kind == AST_PUT ? "PUT" : "SEEK");
    put(w, (node->flags & AST_PARENS) ? "() #" : " #");
    put_node(w, node->a);
    put(w, " ");
    put_node_or(w, node->b);
    if (node->kind != AST_SEEK) {
        put(w, " ");
        put_node(w, node->c);
    }
    for (const ast_node_t *n = node->d; n; n = n->next) {
        put(w, " ");
        put_node_or(w, n->kind == AST_OMITTED ? NULL : n);
    }
    put(w, ")");
}

/**
 * Writes the head of a statement that names something: (GOTO label),
 * (SHOW DRIVES) or (SHOW "PCI"), (INCLUDE "FILE"); RESTORE may name
 * nothing.
 *
 * @param w     the writer
 * @param node  the node
 */
static void put_named(writer_t *w, const ast_node_t *node) {
    static const char *const heads[] = {
        [AST_GOTO]    = "GOTO",
        [AST_LABEL]   = "LABEL",
        [AST_RESTORE] = "RESTORE",
        [AST_SHOW]    = "SHOW",
    };
    put_head(w, heads[node->kind]);
    if (node->length > 0) {
        put(w, " ");
        put_name(w, node);
    }
    if (node->kind == AST_SHOW && node->a) {
        put(w, " ");
        put_expression(w, node->a); /* SixtyFour.Show's word */
    }
    if (node->kind == AST_SHOW && node->b) {
        put(w, " ");
        put_expression(w, node->b); /* SHOW DISPLAY's ID */
    }
}

/**
 * Writes a statement whose parts are a keyword or name and its operands:
 * PRINT, CALL, COMMAND, RESULT, RETURN, EXIT, CONTINUE, GOTO, LABEL, ON,
 * ERROR, END.
 *
 * @param w     the writer
 * @param node  the node
 */
static void put_simple(writer_t *w, const ast_node_t *node) {
    switch (node->kind) {
    case AST_PRINT:
        put_head(w, (node->flags & AST_WRITE) ? "WRITE" : "PRINT");
        if (node->c) {
            put(w, " #");
            put_node(w, node->c);
        }
        break;
    case AST_CLOSE:
    case AST_DATA:
    case AST_READ:
        put_head(w, node->kind == AST_CLOSE ? "CLOSE" : node->kind == AST_DATA ? "DATA" : "READ");
        break;
    case AST_CALL:
        put_head(w, "CALL ");
        if (node->b) {
            put_node(w, node->b);
        } else {
            put_name(w, node);
        }
        break;
    case AST_COMMAND:
        put_head(w, token_name(node->op));
        break;
    case AST_RESULT:
        put_head(w, "RESULT");
        break;
    case AST_RETURN:
        put_head(w, "RETURN");
        break;
    case AST_ON:
        put_head(w, (node->flags & AST_LOCAL) ? "ON LOCAL" : "ON");
        put(w, node->a ? "" : " ERROR");
        break;
    case AST_ERROR:
        put_head(w, token_name(node->op));
        break;
    case AST_EXIT:
    case AST_CONTINUE:
        put_head(w, node->kind == AST_EXIT ? "EXIT " : "CONTINUE ");
        put(w, token_name(node->op));
        break;
    case AST_GOTO:
    case AST_LABEL:
    case AST_RESTORE:
    case AST_SHOW:
        put_named(w, node);
        break;
    default:
        put_head(w, "END");
        break;
    }
    put_operands(w, node);
    put(w, ")");
}

/**
 * Writes any node, choosing by its kind.
 *
 * @param w     the writer
 * @param node  the node
 */
static void put_node(writer_t *w, const ast_node_t *node) {
    switch (node->kind) {
    case AST_SEPARATOR:
        put(w, token_name(node->op));
        if (node->a) {
            put(w, node->op == TOK_USING ? " " : "(");
            put_node(w, node->a);
            put(w, node->op == TOK_USING ? "" : ")");
        }
        break;
    case AST_WIDTH:
        put_head(w, "WIDTH");
        put(w, node->op == TOK_LPRINT ? " LPRINT" : "");
        if (node->a) {
            put(w, node->op == TOK_HASH ? " #" : " ");
            put_node(w, node->a);
        }
        put_part(w, node->b);
        put(w, ")");
        break;
    case AST_ASSIGN:
        put_head(w, token_name(node->op));
        put(w, node->op != TOK_EQUAL ? "=" : "");
        put_part(w, node->a);
        put_part(w, node->b);
        put(w, ")");
        break;
    case AST_ERASE:
        put_head(w, "ERASE");
        put_operands(w, node);
        put(w, ")");
        break;
    case AST_DELETE:
        put_head(w, (node->flags & AST_ARRAY) ? "DELETE[]" : "DELETE");
        put_part(w, node->a);
        put(w, ")");
        break;
    case AST_SWAP:
        put_head(w, "SWAP");
        put_part(w, node->a);
        put_part(w, node->b);
        put(w, ")");
        break;
    case AST_LSET:
        put_head(w, node->op == TOK_RSET ? "RSET" : "LSET");
        put_part(w, node->a);
        put_part(w, node->b);
        put(w, ")");
        break;
    case AST_MID:
        put_head(w, "MID");
        put_part(w, node->a);
        put_part(w, node->b);
        put_part(w, node->c);
        put_part(w, node->d);
        put(w, ")");
        break;
    case AST_RANGE:
        if (!node->b) {
            put(w, "ANY");
            break;
        }
        if (node->a) {
            put_node(w, node->a);
            put(w, " TO ");
        }
        put_node(w, node->b);
        break;
    case AST_CASE_IS:
        put_head(w, "IS ");
        put(w, token_name(node->op));
        put_part(w, node->a);
        put(w, ")");
        break;
    case AST_DECL:
        put_decl(w, node);
        break;
    case AST_DIM:
    case AST_REDIM:
    case AST_VAR:
    case AST_CONST:
        put_declaration(w, node);
        break;
    case AST_FOR:
    case AST_DO:
    case AST_WHILE:
    case AST_WITH:
        put_loop(w, node);
        break;
    case AST_IF:
        put_if(w, node);
        break;
    case AST_INPUT:
        put_input(w, node);
        break;
    case AST_POINT:
    case AST_PSET:
    case AST_LINE:
        put_graphics(w, node);
        break;
    case AST_CIRCLE:
        put_circle(w, node);
        break;
    case AST_PAINT:
        put_head(w, "PAINT");
        put_image(w, node->body);
        put_part(w, node->a);
        put(w, !node->c && node->d ? " _" : "");
        put_part(w, node->c);
        put_part(w, node->d);
        put(w, ")");
        break;
    case AST_DRAW_STRING:
    case AST_IMAGE_GET:
    case AST_IMAGE_PUT:
        put_image_statement(w, node);
        break;
    case AST_DRAW:
        put_head(w, "DRAW");
        put_image(w, node->body);
        put_part(w, node->a);
        put(w, ")");
        break;
    case AST_VIEW:
    case AST_WINDOW:
        put_view(w, node);
        break;
    case AST_VIEW_PRINT:
        put_view_print(w, node);
        break;
    case AST_OPEN:
        put_open(w, node);
        break;
    case AST_GET:
    case AST_PUT:
    case AST_SEEK:
        put_get_put(w, node);
        break;
    case AST_SELECT:
    case AST_CASE:
        put_select(w, node);
        break;
    case AST_SCOPE:
        put_head(w, "SCOPE");
        put_block(w, node->body);
        put(w, ")");
        break;
    case AST_SUB:
    case AST_FUNCTION:
    case AST_DECLARE:
        put_procedure(w, node);
        break;
    case AST_TYPE:
        put_type(w, node);
        break;
    case AST_ENUM:
        put_enum(w, node);
        break;
    case AST_NAMESPACE:
    case AST_USING:
        put_namespace(w, node);
        break;
    default:
        if (node->kind <= AST_OMITTED) {
            put_expression(w, node);
        } else {
            put_simple(w, node);
        }
        break;
    }
}

/**
 * Writes a list of statements as text, separated by spaces.
 *
 * @param list  the statements
 * @param out   where the text goes, ended by a NUL; cut short if too small
 * @param size  the size of out
 * @return      the length of the whole text, which may exceed size - 1
 */
uint32_t print_tree(const ast_node_t *list, char *out, uint32_t size) {
    writer_t w = { out, size, 0 };
    put_list(&w, list, " ");
    if (size > 0) {
        out[w.used < size ? w.used : size - 1] = '\0';
    }
    return w.used;
}
