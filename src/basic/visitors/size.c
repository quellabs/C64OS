/*
 * Sizes in bytes, as fbc's SIZEOF gives them on a 64-bit machine
 * (docs/basic.md, "SIZEOF"): what a value of a type takes in fbc's
 * memory, which a program can ask for but which nothing here depends on.
 *
 * A number takes its type's size (numeric.h), a BOOLEAN 1 byte; a STRING
 * 24, its descriptor; a STRING * n n + 1, for the NUL fbc keeps after it;
 * a ZSTRING * n n. A record lays out its fields in order, as fbc's
 * symb-struct.bas does: each at the next place its alignment allows, its
 * natural one (its size for a number, 8 for a STRING, 1 for STRING * n
 * and ZSTRING * n, the largest of its fields' for a record) or FIELD = n
 * if that is smaller, and the whole padded to its own alignment. A base
 * comes first, as a field; OBJECT is the address of a table of the
 * virtual procedures, 8 bytes. An array field takes as many elements as
 * its bounds hold, one sized later fbc's descriptor of it, 48 bytes and 24
 * for each dimension.
 */
#include "basic/interpreter/number.h"
#include "basic/numeric.h"
#include "basic/visitors/visitors.h"

/* What a type takes: its size, and its natural alignment. */
typedef struct {
    uint64_t size;
    uint32_t align;
} layout_t;

/* fbc's array descriptor: six 8-byte fields, and three for each dimension. */
#define DESCRIPTOR_SIZE      48
#define DESCRIPTOR_DIMENSION 24

static layout_t record_layout(semantic_t *s, const symbol_t *type);

/**
 * What a type takes, as a DECL, CONVERT or SIZEOF has it written: a
 * keyword's type, or a TYPE's.
 *
 * @param s       the analysis
 * @param typed   the node with the type, its aliases replaced
 * @param record  the TYPE, for a record; else NULL
 * @return        its layout
 */
static layout_t type_layout(semantic_t *s, const ast_node_t *typed, const symbol_t *record) {
    if (record) {
        return record_layout(s, record);
    }
    if (typed->op == TOK_ANY) {
        return (layout_t){ 0, 1 };
    }
    if (typed->op != TOK_STRING) {
        uint32_t size = numeric_bytes(typed->op);
        return (layout_t){ size, size };
    }

    /* A STRING's descriptor; a ZSTRING's character; STRING * n's n and its NUL. */
    bool zstring = typed->flags & AST_ZSTRING;
    if (!typed->c) {
        return zstring ? (layout_t){ 1, 1 } : (layout_t){ 24, 8 };
    }
    uint64_t n = fixed_length(s, typed);
    return (layout_t){ zstring ? n : n + 1, 1 };
}

/**
 * What a TYPE's name stands for takes: its records, or for an alias or an
 * ENUM, the type it names.
 *
 * @param s     the analysis
 * @param type  the TYPE
 * @return      its layout
 */
static layout_t named_layout(semantic_t *s, const symbol_t *type) {
    while (type->node->op == TOK_IDENTIFIER) {
        type = semantic_type(s, type->node->c); /* an alias of a TYPE */
    }
    if (type->node->op != TOK_NONE) {
        return type_layout(s, type->node, NULL); /* an alias of a keyword's type, or an ENUM */
    }
    return record_layout(s, type);
}

/**
 * How many elements an array's bounds hold, each known before the program
 * runs (a TYPE's field's are).
 *
 * @param dimensions  its RANGEs
 * @return            the count
 */
static uint64_t element_count(const ast_node_t *dimensions) {
    uint64_t count = 1;
    for (const ast_node_t *range = dimensions; range; range = range->next) {
        double lower = 0, upper = 0;
        if (range->a) {
            semantic_fold(range->a, &lower);
        }
        semantic_fold(range->b, &upper);
        double n = number_round(upper) - number_round(lower) + 1;
        count *= n > 0 ? (uint64_t)n : 0;
    }
    return count;
}

/**
 * What a field of a record takes.
 *
 * @param s     the analysis
 * @param decl  the field's DECL
 * @return      its layout
 */
static layout_t field_layout(semantic_t *s, const ast_node_t *decl) {
    layout_t one = type_layout(s, decl, decl->symbol->record);
    if (!(decl->flags & AST_ARRAY)) {
        return one;
    }
    if (decl->symbol->flags & SYM_DYNAMIC) {
        uint64_t dimensions = ast_list_count(decl->a);
        return (layout_t){ DESCRIPTOR_SIZE + DESCRIPTOR_DIMENSION * dimensions, 8 };
    }
    return (layout_t){ one.size * element_count(decl->a), one.align };
}

/**
 * fbc's FIELD = n of a TYPE (cFieldAlignmentAttribute): n made whole, 3
 * taken as 2; 0, which packs nothing, without one or for one below 0 or
 * past 8.
 *
 * @param type  the TYPE's node
 * @return      the alignment fields may not pass, or 0
 */
static uint32_t packing(const ast_node_t *type) {
    double n = 0;
    if (!type->body || !semantic_fold(type->body, &n)) {
        return 0;
    }
    n = number_round(n);
    if (n < 0 || n > 8) {
        return 0;
    }
    return n == 3 ? 2 : (uint32_t)n;
}

/**
 * The bytes to put before something of a natural alignment so that it is
 * aligned at an offset: to that alignment, or to FIELD = n if that is
 * smaller, as fbc's hCalcPadding works it out (bit by bit, as fbc does
 * for an n that is no power of 2).
 *
 * @param offset   the offset
 * @param natural  the natural alignment
 * @param pack     FIELD = n's n, or 0
 * @return         the padding
 */
static uint64_t padding(uint64_t offset, uint32_t natural, uint32_t pack) {
    uint64_t align = pack && pack < natural ? pack : natural;
    return (align - (offset & (align - 1))) & (align - 1);
}

/**
 * Adds a field to a record being laid out.
 *
 * @param record  the record so far: its size, its largest natural alignment
 * @param field   the field's layout
 * @param pack    FIELD = n's n, or 0
 */
static void place_field(layout_t *record, layout_t field, uint32_t pack) {
    record->size += padding(record->size, field.align, pack) + field.size;
    if (field.align > record->align) {
        record->align = field.align;
    }
}

/**
 * What a record of a TYPE takes: its base, its fields in order, then the
 * padding to its alignment. Its STATIC fields and CONSTs are the TYPE's.
 *
 * @param s     the analysis
 * @param type  the TYPE
 * @return      its layout
 */
static layout_t record_layout(semantic_t *s, const symbol_t *type) {
    if (!type->base && (type->flags & SYM_RTTI)) {
        return (layout_t){ 8, 8 }; /* OBJECT */
    }
    uint32_t pack   = packing(type->node);
    layout_t record = { 0, 1 };
    if (type->base) {
        place_field(&record, record_layout(s, type->base), pack);
    }
    for (const ast_node_t *decl = type->node->a; decl; decl = decl->next) {
        if (!(decl->flags & (AST_STATIC | AST_CONSTANT))) {
            place_field(&record, field_layout(s, decl), pack);
        }
    }
    record.size += padding(record.size, record.align, pack);
    return record;
}

/**
 * The size of a type as written, SIZEOF's: a keyword's, or a TYPE's
 * name's (an alias's, or an ENUM's).
 *
 * @param s      the analysis
 * @param typed  the node with the type, its aliases replaced
 * @return       the size
 */
uint64_t size_of_type(semantic_t *s, const ast_node_t *typed) {
    if (typed->op == TOK_IDENTIFIER) {
        return named_layout(s, semantic_type(s, typed->c)).size;
    }
    return type_layout(s, typed, NULL).size;
}

/**
 * The size of what a variable, array element, parameter or field holds,
 * one element for an array.
 *
 * @param s    the analysis
 * @param sym  the symbol
 * @return     the size
 */
uint64_t size_of_symbol(semantic_t *s, const symbol_t *sym) {
    const ast_node_t *decl = sym->node;
    if (sym->record) {
        return record_layout(s, sym->record).size;
    }
    if (sym->type == TYPE_STRING && !sym->width && decl && decl->kind == AST_DECL) {
        return type_layout(s, decl, NULL).size; /* a field whose TYPE is not checked yet */
    }
    if (sym->type == TYPE_STRING) {
        if (!sym->width) {
            return 24;
        }
        return (sym->flags & SYM_ZSTRING) ? sym->width : sym->width + 1;
    }
    return numeric_bytes(sym->declared);
}

/**
 * The length of a string fbc works out before the program runs: a
 * literal, a CONST's, CHR of numbers known then, STR of one, and "+" or
 * "&" of such strings (and & of such a number), as fbc's constant folding
 * makes them literals.
 *
 * @param node    the expression, checked
 * @param length  gets its length
 * @return        true if it is such a string
 */
static bool constant_length(const ast_node_t *node, uint64_t *length) {
    char   digits[40];
    double x;
    switch (node->kind) {
    case AST_STRING:
        *length = node->length;
        for (uint32_t i = 0; (node->flags & AST_QUOTES) && i + 1 < node->length; i++) {
            if (node->text[i] == '"' && node->text[i + 1] == '"') {
                (*length)--; /* a doubled quote is one */
                i++;
            }
        }
        return true;
    case AST_NAME:
        return node->symbol && node->symbol->kind == SYM_CONST && !node->a
               && constant_length(node->symbol->node->b, length);
    case AST_BUILTIN:
        if (node->op == TOK_CHR && semantic_constant(node)) {
            *length = ast_list_count(node->a);
            return true;
        }
        if (node->op == TOK_STR && semantic_fold(node->a, &x)) {
            *length = number_format(x, digits);
            return true;
        }
        return false;
    default:
        break;
    }

    /* "a" + "b", "a" & 1. */
    uint64_t a, b;
    if (node->kind != AST_BINARY || (node->op != TOK_PLUS && node->op != TOK_AMPERSAND)) {
        return false;
    }
    bool left  = node->a->type == TYPE_STRING
                     ? constant_length(node->a, &a)
                     : semantic_fold(node->a, &x) && (a = number_format(x, digits), true);
    bool right = node->b->type == TYPE_STRING
                     ? constant_length(node->b, &b)
                     : semantic_fold(node->b, &x) && (b = number_format(x, digits), true);
    *length    = left && right ? a + b : 0;
    return left && right;
}

/**
 * The size of an expression's value, SIZEOF's, without working it out: a
 * number's type's; a record's TYPE's; a STRING's descriptor, but for a
 * STRING * n or ZSTRING * n variable's and a string fbc knows beforehand,
 * a literal of its characters and a NUL. A whole array is one element's.
 *
 * @param s     the analysis
 * @param node  the expression, checked (a whole array need not be)
 * @return      the size
 */
uint64_t size_of_value(semantic_t *s, const ast_node_t *node) {
    const symbol_t *sym   = node->symbol;
    bool            place = node->kind == AST_NAME || node->kind == AST_MEMBER;
    if (place && sym && (sym->kind == SYM_ARRAY || sym->kind == SYM_VARIABLE)) {
        return size_of_symbol(s, sym); /* a whole array, an element, a variable */
    }
    if (node->type == TYPE_RECORD) {
        return record_layout(s, sym->record).size;
    }
    uint64_t length;
    if (node->type == TYPE_STRING) {
        return constant_length(node, &length) ? length + 1 : 24;
    }
    return numeric_bytes(numeric_keyword(node));
}
