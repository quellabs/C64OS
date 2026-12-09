/*
 * Sizes in bytes, as fbc's SIZEOF gives them on a 64-bit machine
 * (docs/basic.md, "SIZEOF"): what a value of a type takes in fbc's
 * memory, and so in the interpreter's (layout.c).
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
 * for each dimension. Laying out a TYPE notes the result on it and on its
 * fields: their offsets, sizes and alignments, and a fixed array field's
 * bounds.
 *
 * A bit field (x : 3 AS LONG) takes the bytes of its type, or of the
 * padding before them if its bits fit there; the bit fields after it go
 * into the same bytes, at the next bits, while they fit, then start bytes
 * of their own (symbAddField, as gcc lays them out).
 *
 * A UNION lays its fields on top of each other, each at its start: it
 * takes as much as the largest, padded to the largest alignment. Inside
 * a TYPE, a UNION without a name is laid out so, then placed as a field
 * would be; inside a UNION, a TYPE without a name is laid out as a record
 * (a DECL's body is the group it is in, the group's d the one around it).
 */
#include "basic/interpreter/number.h"
#include "basic/numeric.h"
#include "basic/visitors/visitors.h"
#include "lib/analyzer.h"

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
        uint32_t size = numeric_bytes(pointer_declared(typed->op)); /* a pointer: 8 */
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
 * The bounds of one dimension of an array, known before the program runs
 * (a TYPE's field's are): (10) is 0 to 10.
 *
 * @param range  the RANGE
 * @param lower  gets the lower bound
 * @param upper  gets the upper bound
 */
static void known_bounds(const ast_node_t *range, int64_t *lower, int64_t *upper) {
    double low = 0, high = 0;
    if (range->a) {
        semantic_fold(range->a, &low);
    }
    semantic_fold(range->b, &high);
    *lower = (int64_t)number_round(low);
    *upper = (int64_t)number_round(high);
}

/**
 * How many elements an array's bounds hold, each known before the program
 * runs.
 *
 * @param dimensions  its RANGEs
 * @return            the count
 */
static uint64_t element_count(const ast_node_t *dimensions) {
    uint64_t count = 1;
    for (const ast_node_t *range = dimensions; range; range = range->next) {
        int64_t lower, upper;
        known_bounds(range, &lower, &upper);
        count *= upper >= lower ? (uint64_t)(upper - lower + 1) : 0;
    }
    return count;
}

/**
 * Notes a fixed array field's bounds on it, for the interpreter, which
 * finds its elements in the record itself: lower and upper for each
 * dimension. The layout pass does it once, when every bound is known.
 *
 * @param s      the analysis
 * @param field  the field
 */
static void note_bounds(semantic_t *s, symbol_t *field) {
    const ast_node_t *decl       = field->node;
    uint32_t          dimensions = ast_list_count(decl->a);
    int64_t *bounds = ast_alloc(s->symbols->arena, 2 * dimensions * sizeof(int64_t), decl->line);
    uint32_t d      = 0;
    for (const ast_node_t *range = decl->a; range; range = range->next, d++) {
        known_bounds(range, &bounds[2 * d], &bounds[2 * d + 1]);
    }
    field->bounds = bounds;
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
 * @return        the field's offset in the record
 */
static uint64_t place_field(layout_t *record, layout_t field, uint32_t pack) {
    uint64_t offset = record->size + padding(record->size, field.align, pack);
    record->size    = offset + field.size;
    if (field.align > record->align) {
        record->align = field.align;
    }
    return offset;
}

/**
 * Notes on a field where it is in its records and what one value of it
 * (an element, for an array) takes; a bit field starts at the first bit.
 *
 * @param s       the analysis
 * @param field   the field
 * @param offset  its offset
 */
static void note_field(semantic_t *s, symbol_t *field, uint64_t offset) {
    layout_t one  = type_layout(s, field->node, field->record);
    field->offset = offset;
    field->size   = one.size;
    field->align  = one.align;
    field->bitpos = 0;
}

/**
 * Whether a DECL among a TYPE's is a field its records hold, not a STATIC
 * field or a CONST.
 *
 * @param decl  the DECL
 * @return      true if it is
 */
static bool held(const ast_node_t *decl) {
    return !(decl->flags & (AST_STATIC | AST_CONSTANT));
}

/**
 * Whether a field is in a group of fields, or in one inside it.
 *
 * @param decl   the field's DECL
 * @param group  the group; NULL for the TYPE itself
 * @return       true if it is
 */
static bool in_group(const ast_node_t *decl, const ast_node_t *group) {
    for (const ast_node_t *g = decl->body; g; g = g->d) {
        if (g == group) {
            return true;
        }
    }
    return group == NULL;
}

/**
 * The group right inside another that a field is in, itself or in one
 * inside it.
 *
 * @param decl   the field's DECL, in the group
 * @param group  the group; NULL for the TYPE itself
 * @return       that group; NULL if the field is right in the group
 */
static const ast_node_t *inner_group(const ast_node_t *decl, const ast_node_t *group) {
    const ast_node_t *g = decl->body;
    if (g == group) {
        return NULL;
    }
    while (g->d != group) {
        g = g->d;
    }
    return g;
}

/* The bit field whose bytes later bit fields may join, as fbc keeps it
 * while laying out a record (udt.bitpos). */
typedef struct {
    symbol_t *tail;   /* the bit field that started the bytes; NULL for none */
    uint32_t  bitpos; /* how many of their bits are taken */
} bits_t;

/**
 * Puts a bit field into the bytes the bit fields before it took, as fbc's
 * symbAddField does when its bits still fit there: at their offset, as
 * many bytes, after their bits.
 *
 * @param bits   the bit field before it, if any
 * @param field  the bit field
 * @return       true if it went there
 */
static bool join_bits(bits_t *bits, symbol_t *field) {
    if (!field->bits || !bits->tail || bits->bitpos + field->bits > 8 * bits->tail->size) {
        return false;
    }
    field->offset = bits->tail->offset;
    field->size   = bits->tail->size;
    field->bitpos = (uint8_t)bits->bitpos;
    bits->bitpos += field->bits;
    return true;
}

/**
 * Places a bit field that starts bytes of its own after a record's
 * fields. If its bits fit in the padding its type would get before it,
 * fbc puts it there, as gcc does: the padding's bytes are its own, as a
 * BYTE or SHORT for one or two (symbAddField).
 *
 * @param record  the record so far
 * @param part    the field's layout, of its type
 * @param pack    FIELD = n's n, or 0
 * @param field   the bit field; its size is noted
 * @return        its offset
 */
static uint64_t place_bits(layout_t *record, layout_t part, uint32_t pack, symbol_t *field) {
    uint64_t pad = padding(record->size, part.align, pack);
    if (pad == 0 || field->bits > 8 * pad) {
        return place_field(record, part, pack);
    }
    part.size     = pad;
    part.align    = pad <= 2 ? (uint32_t)pad : part.align;
    field->size   = part.size;
    field->align  = part.align;
    uint64_t at   = record->size;
    record->size  = at + part.size;
    record->align = part.align > record->align ? part.align : record->align;
    return at;
}

/**
 * Places a field, or a group laid out already, among a group's: in a
 * UNION on top of the others, else after them; a bit field so that the
 * ones after it may join its bytes.
 *
 * @param whole   the group so far
 * @param part    the field's or group's layout
 * @param united  whether the group is a UNION
 * @param pack    FIELD = n's n, or 0
 * @param bits    the bit field later ones may join; noted
 * @param field   the field; NULL for a group
 * @return        its offset in the group
 */
static uint64_t place_part(layout_t *whole, layout_t part, bool united, uint32_t pack, bits_t *bits,
                           symbol_t *field) {
    if (united) {
        whole->size  = part.size > whole->size ? part.size : whole->size;
        whole->align = part.align > whole->align ? part.align : whole->align;
        return 0; /* bit fields of a UNION all start at its first bit */
    }
    *bits = (bits_t){ NULL, 0 };
    if (!field || !field->bits) {
        return place_field(whole, part, pack);
    }
    *bits = (bits_t){ field, field->bits };
    return place_bits(whole, part, pack, field);
}

/**
 * Lays out the fields of a group, from a DECL on while they are in it, as
 * a record its fields (a TYPE without a name) or as a UNION (each at 0),
 * after what is laid out already; each group inside it is laid out first,
 * then placed as a field. A bit field joins the bytes of the bit fields
 * before it while its bits fit there. The fields' offsets are noted from
 * the start of the group, which the whole is then padded to its
 * alignment.
 *
 * @param s       the analysis
 * @param cursor  the first DECL; moved past the group's
 * @param group   the group; NULL for the TYPE itself
 * @param united  whether the group is a UNION
 * @param whole   what is laid out already (a base)
 * @param pack    FIELD = n's n, or 0
 * @return        the group's layout
 */
static layout_t group_layout(semantic_t *s, ast_node_t **cursor, const ast_node_t *group,
                             bool united, layout_t whole, uint32_t pack) {
    bits_t bits = { NULL, 0 };
    while (*cursor && in_group(*cursor, group)) {
        ast_node_t *first = *cursor;
        if (!held(first)) {
            *cursor = first->next;
            continue;
        }

        /* A group inside it is laid out on its own; a field as its type. */
        const ast_node_t *inner = inner_group(first, group);
        symbol_t         *field = inner ? NULL : first->symbol;
        layout_t          part;
        if (inner) {
            bool joined = inner->flags & AST_UNION;
            part        = group_layout(s, cursor, inner, joined, (layout_t){ 0, 1 }, pack);
        } else {
            part = field_layout(s, first);
            note_field(s, field, 0);
            *cursor = first->next;
        }
        if (!united && field && join_bits(&bits, field)) {
            continue;
        }

        /* Placed as a field, or on top of the others; its fields move with it. */
        uint64_t at = place_part(&whole, part, united, pack, &bits, field);
        for (ast_node_t *d = first; d != *cursor; d = d->next) {
            d->symbol->offset += held(d) ? at : 0;
        }
    }
    whole.size += padding(whole.size, whole.align, pack);
    return whole;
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
    symbol_t *noted  = (symbol_t *)type; /* the layout is noted on it */
    layout_t  record = { 0, 1 };
    if (!type->base && (type->flags & SYM_RTTI)) {
        record = (layout_t){ 8, 8 }; /* OBJECT */
    } else {
        uint32_t pack = packing(type->node);
        if (type->base) {
            place_field(&record, record_layout(s, type->base), pack);
        }
        ast_node_t *decl = type->node->a;
        record = group_layout(s, &decl, NULL, type->node->flags & AST_UNION, record, pack);
    }
    noted->size  = record.size;
    noted->align = record.align;
    return record;
}

/**
 * Lays out the records of a TYPE (not an alias or an ENUM), noting the
 * result on it and its fields, and its fixed array fields' bounds.
 *
 * @param s     the analysis
 * @param type  the TYPE
 */
void size_lay_out_type(semantic_t *s, const symbol_t *type) {
    if (type->node->op != TOK_NONE) {
        return;
    }
    record_layout(s, type);
    for (symbol_t *f = type->fields; f; f = f->next) {
        if (f->kind == SYM_ARRAY && !(f->flags & SYM_DYNAMIC)) {
            note_bounds(s, f);
        }
    }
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
 * What a variable, array element, parameter or field holds takes, one
 * element for an array.
 *
 * @param s    the analysis
 * @param sym  the symbol
 * @return     its layout
 */
static layout_t symbol_layout(semantic_t *s, const symbol_t *sym) {
    const ast_node_t *decl = sym->node;
    if (sym->bits) {
        record_layout(s, sym->owner); /* a bit field takes the bytes it shares */
        return (layout_t){ sym->size, sym->align };
    }
    if (sym->record) {
        return record_layout(s, sym->record);
    }
    if (sym->type == TYPE_STRING && !sym->width && decl && decl->kind == AST_DECL
        && decl->op == TOK_STRING) {
        return type_layout(s, decl, NULL); /* a field whose TYPE is not checked yet */
    }
    if (sym->type == TYPE_STRING) {
        if (!sym->width) {
            bool zstring = sym->flags & SYM_ZSTRING; /* a ZSTRING PTR's: a character */
            return zstring ? (layout_t){ 1, 1 } : (layout_t){ 24, 8 };
        }
        return (layout_t){ (sym->flags & SYM_ZSTRING) ? sym->width : sym->width + 1, 1 };
    }
    uint32_t size = numeric_bytes(sym->declared);
    return (layout_t){ size, size };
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
    return symbol_layout(s, sym).size;
}

/**
 * The natural alignment of what a variable, array element, parameter or
 * field holds.
 *
 * @param s    the analysis
 * @param sym  the symbol
 * @return     the alignment
 */
uint32_t align_of_symbol(semantic_t *s, const symbol_t *sym) {
    return symbol_layout(s, sym).align;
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
 * a literal of its characters and a NUL; what a string pointer points to
 * (a ZSTRING's is 1). A whole array is one element's.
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
    if (node->kind == AST_DEREF && sym && sym->type == TYPE_STRING) {
        return size_of_symbol(s, sym); /* *z of a ZSTRING PTR: one character */
    }
    if (node->type == TYPE_RECORD) {
        ANALYZER_ASSUME(sym); /* check_types gives a record value its TYPE's symbol */
        return record_layout(s, sym->record).size;
    }
    uint64_t length;
    if (node->type == TYPE_STRING) {
        return constant_length(node, &length) ? length + 1 : 24;
    }
    return numeric_bytes(numeric_keyword(node));
}
