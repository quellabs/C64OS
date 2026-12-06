/*
 * Converting records by their TYPE's CAST operators, and how close one
 * numeric type is to another, for check_types and select_overload
 * (docs/basic.md, "Operator overloading").
 *
 * Where a record stands for a number or a string, FreeBASIC calls the
 * CAST of its TYPE that gives the type wanted (symb-proc.bas,
 * symbFindCastOvlProc): the one that gives exactly that type, else for a
 * number the one whose numeric type is closest to it, as closestType in
 * symb-data.bas ranks them; a STRING never stands for a number, nor a
 * number for a STRING. Where no type is wanted (a condition, a sign), the
 * most precise number is taken: the CAST whose type comes last in
 * FreeBASIC's order of types, DOUBLE last. The call becomes a MEMBER that
 * names the CAST, on the record, so the interpreter runs it as any member
 * FUNCTION.
 *
 * Scores are FreeBASIC's (symb.bi): FULL 1300 for the same type, HALF 780
 * less ten for every type ranked closer, for another numeric type.
 */
#include "basic/visitors/visitors.h"

/* FreeBASIC's numeric types, in its order (symb.bi, FB_DATATYPE), the
 * last its most precise. Those BASIC has no keyword for take part in the
 * ranking as in fbc. */
typedef enum {
    FB_BOOLEAN,
    FB_BYTE,
    FB_UBYTE,
    FB_CHAR,
    FB_SHORT,
    FB_USHORT,
    FB_WCHAR,
    FB_INTEGER,
    FB_UINT,
    FB_ENUM,
    FB_LONG,
    FB_ULONG,
    FB_LONGINT,
    FB_ULONGINT,
    FB_SINGLE,
    FB_DOUBLE,
    FB_TYPES,
    FB_NO_TYPE = FB_TYPES,
} fb_type_t;

/* What closestType looks at in a type, on 64 bits (symb-data.bas,
 * symb_dtypeTB; a WSTRING's character is a USHORT on Windows). */
typedef struct {
    uint8_t   size;
    bool      floating;
    bool      is_signed;
    fb_type_t as_signed; /* typeToSigned */
} fb_info_t;

static const fb_info_t fb_info[FB_TYPES] = {
    [FB_BOOLEAN] = { 1, false, true,  FB_BOOLEAN },
      [FB_BYTE] = { 1, false, true,  FB_BYTE    },
    [FB_UBYTE] = { 1, false, false, FB_BYTE    },
      [FB_CHAR] = { 1, false, false, FB_BYTE    },
    [FB_SHORT] = { 2, false, true,  FB_SHORT   },
      [FB_USHORT] = { 2, false, false, FB_SHORT   },
    [FB_WCHAR] = { 2, false, false, FB_SHORT   },
      [FB_INTEGER] = { 8, false, true,  FB_INTEGER },
    [FB_UINT] = { 8, false, false, FB_INTEGER },
      [FB_ENUM] = { 8, false, true,  FB_ENUM    },
    [FB_LONG] = { 4, false, true,  FB_LONG    },
      [FB_ULONG] = { 4, false, false, FB_LONG    },
    [FB_LONGINT] = { 8, false, true,  FB_LONGINT },
      [FB_ULONGINT] = { 8, false, false, FB_LONGINT },
    [FB_SINGLE] = { 4, true,  true,  FB_SINGLE  },
      [FB_DOUBLE] = { 8, true,  true,  FB_DOUBLE  },
};

/**
 * The FreeBASIC type of a numeric type's keyword.
 *
 * @param keyword  the keyword, such as TOK_INTEGER
 * @return         the type; FB_NO_TYPE for no numeric type
 */
static fb_type_t fb_type(token_type_t keyword) {
    switch (keyword) {
    case TOK_BOOLEAN:
        return FB_BOOLEAN;
    case TOK_BYTE:
        return FB_BYTE;
    case TOK_UBYTE:
        return FB_UBYTE;
    case TOK_SHORT:
        return FB_SHORT;
    case TOK_USHORT:
        return FB_USHORT;
    case TOK_INTEGER:
        return FB_INTEGER;
    case TOK_UINTEGER:
        return FB_UINT;
    case TOK_LONG:
        return FB_LONG;
    case TOK_ULONG:
        return FB_ULONG;
    case TOK_LONGINT:
        return FB_LONGINT;
    case TOK_ULONGINT:
        return FB_ULONGINT;
    case TOK_SINGLE:
        return FB_SINGLE;
    case TOK_DOUBLE:
        return FB_DOUBLE;
    default:
        return FB_NO_TYPE;
    }
}

/**
 * Prefers the type of two that has a property the other lacks.
 *
 * @param a       the one type
 * @param b       the other
 * @param has_a   whether a has it
 * @param has_b   whether b has it
 * @param chosen  gets the one preferred
 * @return        true if they differ in it
 */
static bool prefer(fb_type_t a, fb_type_t b, bool has_a, bool has_b, fb_type_t *chosen) {
    if (has_a == has_b) {
        return false;
    }
    *chosen = has_a ? a : b;
    return true;
}

/**
 * Of two types, the one closer to a wanted type (symb-data.bas,
 * closestType): no enum or character type, no BOOLEAN for anything else,
 * the same class (whole or floating), at least as large, the closer size,
 * the same sign, the same kind, and INTEGER on a tie.
 *
 * @param want  the wanted type
 * @param a     the one type
 * @param b     the other
 * @return      the closer one
 */
static fb_type_t closest(fb_type_t want, fb_type_t a, fb_type_t b) {
    const fb_info_t *w = &fb_info[want], *x = &fb_info[a], *y = &fb_info[b];
    int              dx = x->size - w->size, dy = y->size - w->size;
    dx = dx < 0 ? -dx : dx;
    dy = dy < 0 ? -dy : dy;

    /* The first property they differ in decides; on none, a. */
    fb_type_t chosen = a;
    if (prefer(a, b, a != FB_ENUM, b != FB_ENUM, &chosen)
        || prefer(a, b, a != FB_CHAR, b != FB_CHAR, &chosen)
        || prefer(a, b, a != FB_WCHAR, b != FB_WCHAR, &chosen)
        || (want != FB_BOOLEAN && prefer(a, b, a != FB_BOOLEAN, b != FB_BOOLEAN, &chosen))
        || prefer(a, b, x->floating == w->floating, y->floating == w->floating, &chosen)
        || prefer(a, b, x->size >= w->size, y->size >= w->size, &chosen)
        || prefer(a, b, dx < dy, dy < dx, &chosen)
        || prefer(a, b, x->is_signed == w->is_signed, y->is_signed == w->is_signed, &chosen)
        || prefer(a, b, x->as_signed == w->as_signed, y->as_signed == w->as_signed, &chosen)) {
        return chosen;
    }
    prefer(a, b, x->as_signed == FB_INTEGER, y->as_signed == FB_INTEGER, &chosen);
    return chosen;
}

/**
 * How many numeric types FreeBASIC ranks closer to a wanted one than a
 * type, sorting them as symbDataInit does.
 *
 * @param want  the wanted type's keyword
 * @param type  the type's keyword
 * @return      its rank: 0 for the type itself
 */
int convert_rank(token_type_t want, token_type_t type) {
    fb_type_t w = fb_type(want), t = fb_type(type);
    fb_type_t rank[FB_TYPES];
    for (int i = 0; i < FB_TYPES; i++) {
        rank[i] = (fb_type_t)i;
    }

    /* symbDataInit's sort, swap for swap. */
    for (int i = 0; i < FB_TYPES - 1; i++) {
        for (int j = i + 1; j < FB_TYPES; j++) {
            if (closest(w, rank[i], rank[j]) == rank[j]) {
                fb_type_t swap = rank[i];
                rank[i]        = rank[j];
                rank[j]        = swap;
            }
        }
    }
    int n = 0;
    while (rank[n] != t) {
        n++;
    }
    return n;
}

/**
 * The type as written of a number's or string's expression, for a
 * conversion to it.
 *
 * @param node  the expression, checked
 * @return      TOK_STRING, or a number's keyword (numeric_keyword)
 */
token_type_t value_keyword(const ast_node_t *node) {
    return node->type == TYPE_STRING ? TOK_STRING : numeric_keyword(node);
}

/**
 * How well a value of one type goes where another is wanted, as fbc
 * scores it (hCalcTypesDiff): the same type fully, another number by its
 * rank; a string and a number, or a record and anything else, not at all.
 *
 * @param want    the wanted type's keyword (TOK_IDENTIFIER for a record)
 * @param record  the wanted TYPE, for a record
 * @param type    the value's type's keyword
 * @param of      the value's TYPE, for a record
 * @return        the score; 0 for none
 */
int convert_score(token_type_t want, const symbol_t *record, token_type_t type,
                  const symbol_t *of) {
    if (want == type && record == of) {
        return CONVERT_FULL;
    }
    if (fb_type(want) == FB_NO_TYPE || fb_type(type) == FB_NO_TYPE) {
        return 0;
    }
    return CONVERT_HALF - 10 * convert_rank(type, want);
}

/**
 * The CAST of a record's TYPE that converts it to a wanted type: the one
 * that scores best for it; for no type wanted, the most precise number.
 *
 * @param type    the record's TYPE
 * @param want    the wanted type's keyword: TOK_STRING, a number's,
 *                TOK_IDENTIFIER for a record, TOK_NONE for none
 * @param record  the wanted TYPE, for a record
 * @return        the CAST, or NULL if none converts it so
 */
symbol_t *cast_find(const symbol_t *type, token_type_t want, const symbol_t *record) {
    symbol_t *best  = NULL;
    int       score = 0;
    for (symbol_t *m = type->methods; m; m = m->next) {
        if (!(m->flags & SYM_OPERATOR) || m->node->oper != TOK_CAST) {
            continue;
        }

        /* The most precise number is the type that comes last. */
        if (want == TOK_NONE) {
            fb_type_t t = fb_type(m->declared);
            if (t != FB_NO_TYPE && (!best || t > fb_type(best->declared))) {
                best = m;
            }
            continue;
        }
        int fit = convert_score(m->declared, m->record, want, record);
        if (fit > score) {
            best  = m;
            score = fit;
        }
    }
    return best;
}

/**
 * A MEMBER that calls a record's CAST, on the record. A PRIVATE one is
 * ILLEGAL MEMBER ACCESS outside its TYPE's member procedures; one declared
 * and never defined cannot be called (UNDEFINED REFERENCE); a CONST record
 * only takes a CONST one (semantic_expect_const_self).
 *
 * @param s     the analysis
 * @param node  the record, checked; left as it is
 * @param cast  the CAST
 * @return      the MEMBER, its type noted
 */
ast_node_t *cast_wrap(semantic_t *s, ast_node_t *node, symbol_t *cast) {
    semantic_access(s, cast, BASIC_ERR_ILLEGAL_MEMBER_ACCESS, node->line);
    if (cast->node->kind == AST_DECLARE) {
        semantic_raise(s, BASIC_ERR_UNDEFINED_REFERENCE, node->line);
    }
    semantic_expect_const_self(s, cast, node, node->line);
    ast_node_t *member = ast_new(s->arena, AST_MEMBER, node->line);
    member->text       = cast->name;
    member->length     = cast->length;
    member->symbol     = cast;
    member->b          = node;
    member->type       = cast->type;
    return member;
}

/**
 * Converts a record in place by its TYPE's CAST to a wanted type: the
 * node becomes the CAST's call, its old self the record.
 *
 * @param s       the analysis
 * @param node    the record, checked
 * @param want    the wanted type, as for cast_find
 * @param record  the wanted TYPE, for a record
 * @return        false if no CAST converts it so
 */
bool cast_to(semantic_t *s, ast_node_t *node, token_type_t want, const symbol_t *record) {
    symbol_t *cast = cast_find(node->symbol->record, want, record);
    if (!cast) {
        return false;
    }
    ast_node_t *inner = ast_new(s->arena, AST_NAME, node->line);
    *inner            = *node;
    inner->next       = NULL;

    ast_node_t *next = node->next;
    *node            = *cast_wrap(s, inner, cast);
    node->next       = next;
    return true;
}
