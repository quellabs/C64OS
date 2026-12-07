/*
 * Expressions: working out a value from a tree of operators, names and
 * literals; and the cells that names stand for, and putting values into
 * them.
 *
 * The semantic analysis has typed every expression, so an operator knows
 * from its operands' types whether it works on numbers or strings, and
 * every value has the type its place expects.
 */
#include "basic/interpreter/number.h"
#include "basic/interpreter/runtime.h"
#include "basic/numeric.h"
#include "basic/visitors/visitors.h"

/**
 * A number as text, as STR and & show it.
 *
 * @param in     the interpreter
 * @param value  the number
 * @param line   the program line, for the error
 * @return       a new string
 */
basic_string_t *number_text(interp_t *in, cell_t value, uint32_t line) {
    char     text[NUMBER_TEXT_MAX];
    uint32_t length = numeric_format(&value, text);
    return string_new(in->heap, text, length, line);
}

/**
 * A value read from where a symbol keeps it, of the symbol's type: a
 * number of the type it was declared with (a cell of zeros is the DOUBLE
 * 0, which becomes the type's 0).
 *
 * @param sym    the variable, field, CONST or FUNCTION
 * @param value  the value
 * @return       it, of the symbol's type
 */
cell_t typed(const symbol_t *sym, cell_t value) {
    return sym->type == TYPE_DOUBLE ? numeric_value(value, sym->declared) : value;
}

/**
 * The cell a variable's value is in: global, or in the frame of the call
 * being run, following a BYREF parameter to the cell it stands for.
 *
 * @param in   the interpreter
 * @param sym  the variable's (or array's, or CONST's) symbol
 * @return     its cell
 */
cell_t *variable_cell(interp_t *in, const symbol_t *sym) {
    cell_t *c = slot_cell(in, sym);
    while (c->tag == CELL_REF) {
        c = c->ref;
    }
    return c;
}

/**
 * A variable's own slot: in the current frame or a global one. It may
 * hold a reference to the cell the variable stands for (variable_cell).
 *
 * @param in   the interpreter
 * @param sym  the variable
 * @return     its slot
 */
cell_t *slot_cell(interp_t *in, const symbol_t *sym) {
    return (sym->flags & SYM_LOCAL) ? &in->frame->cells[sym->slot] : &in->globals[sym->slot];
}

/**
 * The cell of an array element.
 *
 * @param in    the interpreter
 * @param name  the NAME with its indexes
 * @return      the element's cell; raises the errors of index_array
 */
cell_t *element_cell(interp_t *in, const ast_node_t *name) {
    int64_t  index[ARRAY_DIMENSIONS_MAX];
    uint32_t count = eval_indexes(in, name->a, index, name->line);

    /* The array is looked up after the indexes, which may call a FUNCTION
     * that resizes it. */
    return index_array(in, variable_cell(in, name->symbol)->array, index, count, name->line);
}

/**
 * Works out the indexes of an array element.
 *
 * @param in     the interpreter
 * @param list   the index expressions
 * @param index  gets their values, room for ARRAY_DIMENSIONS_MAX
 * @param line   the program line, for the error
 * @return       how many there are; raises WRONG NUMBER OF DIMENSIONS for
 *               more than an array can have
 */
uint32_t eval_indexes(interp_t *in, const ast_node_t *list, int64_t *index, uint32_t line) {
    uint32_t count = 0;
    for (const ast_node_t *arg = list; arg; arg = arg->next) {
        if (count == ARRAY_DIMENSIONS_MAX) {
            interp_raise(in, BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, line);
        }
        index[count++] = eval_integer(in, arg);
    }
    return count;
}

/**
 * The cell of an array's element at the given indexes.
 *
 * @param in     the interpreter
 * @param a      the array; NULL if not sized yet
 * @param index  the indexes
 * @param count  how many
 * @param line   the program line, for the error
 * @return       the element's cell; raises OUT OF BOUNDS ARRAY ACCESS for
 *               an index outside the bounds or an array not sized yet,
 *               WRONG NUMBER OF DIMENSIONS for the wrong number of indexes
 */
cell_t *index_array(interp_t *in, basic_array_t *a, const int64_t *index, uint32_t count,
                    uint32_t line) {
    if (!a) {
        interp_raise(in, BASIC_ERR_OUT_OF_BOUNDS_ARRAY_ACCESS, line);
    }
    if (a->dimensions != count) {
        interp_raise(in, BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, line);
    }
    uint64_t at = 0;
    for (uint32_t d = 0; d < count; d++) {
        if (index[d] < a->lower[d] || index[d] > a->upper[d]) {
            interp_raise(in, BASIC_ERR_OUT_OF_BOUNDS_ARRAY_ACCESS, line);
        }
        at = at * (uint64_t)(a->upper[d] - a->lower[d] + 1) + (uint64_t)(index[d] - a->lower[d]);
    }
    return &a->cells[at];
}

/**
 * Puts a record where a record of a TYPE goes when either is of a TYPE
 * that extends that one, as FreeBASIC copies it: only the fields of the
 * TYPE wanted. Into a record already there they are copied, and it keeps its
 * TYPE (a BYREF parameter's record may extend that one too); else the
 * record is cut down to those fields and is of that TYPE.
 *
 * @param in     the interpreter
 * @param type   the TYPE wanted
 * @param dst    the cell
 * @param value  the record, which the cell takes over
 * @param line   the program line, for errors
 */
static void slice(interp_t *in, const symbol_t *type, cell_t *dst, cell_t value, uint32_t line) {
    basic_record_t *from = value.record;
    if (dst->tag == CELL_RECORD) {
        for (uint32_t i = 0; i < type->frame; i++) {
            fill_cell(in, &dst->record->cells[i], from->cells[i], line);
            from->cells[i] = cell_number(0);
        }
        cell_clear(in->heap, &value);
        return;
    }

    /* The fields of the TYPEs that extend it go, never made in the copy. */
    for (uint32_t i = type->frame; i < from->count; i++) {
        cell_clear(in->heap, &from->cells[i]);
    }
    from->count = type->frame;
    from->type  = type;
    cell_move(in->heap, dst, value);
}

/**
 * A string cut to the length of the string it holds up to a NUL, or to a
 * length, whichever is shorter; the string itself if it needs no cut.
 *
 * @param in      the interpreter
 * @param value   the string, which the result takes over
 * @param at_nul  true to cut at its first NUL
 * @param room    the most characters it may keep
 * @param line    the program line, for errors
 * @return        the string, cut
 */
static cell_t cut_string(interp_t *in, cell_t value, bool at_nul, uint32_t room, uint32_t line) {
    const char *text   = string_text(value.string);
    uint32_t    length = string_length(value.string);
    uint32_t    keep   = length < room ? length : room;
    for (uint32_t i = 0; at_nul && i < keep; i++) {
        if (text[i] == '\0') {
            keep = i;
        }
    }
    if (keep == length) {
        return value;
    }
    cell_t cut = cell_string(string_new(in->heap, text, keep, line));
    cell_clear(in->heap, &value);
    return cut;
}

/**
 * The value of a STRING * n or ZSTRING * n as read: up to its first NUL,
 * as fbc's string operators read it; or, for a STRING * n read whole
 * (AST_FULL), its n characters, the NULs that pad them included, as fbc
 * hands it to its run-time functions. Any other value is as it is.
 *
 * @param in     the interpreter
 * @param node   the NAME or MEMBER read
 * @param value  its value, which the result takes over
 * @return       the value as read
 */
cell_t fixed_view(interp_t *in, const ast_node_t *node, cell_t value) {
    const symbol_t *sym = node->symbol;
    if (sym->type != TYPE_STRING || !sym->width) {
        return value;
    }
    if (!(node->flags & AST_FULL)) {
        return cut_string(in, value, true, UINT32_MAX, node->line);
    }

    /* Whole: the characters it holds, padded with NULs to n. */
    uint32_t length = string_length(value.string);
    if (length == sym->width) {
        return value;
    }
    basic_string_t *whole = string_new(in->heap, NULL, sym->width, node->line);
    for (uint32_t i = 0; i < sym->width; i++) {
        whole->text[i] = i < length ? string_text(value.string)[i] : '\0';
    }
    cell_clear(in->heap, &value);
    return cell_string(whole);
}

/**
 * Puts a value into a variable's or element's cell, converted to the type
 * it was declared with (a record of a TYPE that extends the one declared is
 * cut down to it: slice). A STRING * n keeps n characters of a string, a
 * ZSTRING * n n - 1 and none from its first NUL on, as fbc's
 * fb_StrAssign copies them (a STRING * n is padded when read whole:
 * fixed_view). The cell takes over the value.
 *
 * @param in     the interpreter
 * @param sym    the variable's symbol, for its type
 * @param dst    the cell
 * @param value  the value, of the variable's type (a number of any)
 * @param line   the program line, for errors
 */
void store(interp_t *in, const symbol_t *sym, cell_t *dst, cell_t value, uint32_t line) {
    if (sym->type == TYPE_DOUBLE) {
        value = numeric_value(value, sym->declared);
    }
    if (sym->type == TYPE_STRING && sym->width) {
        bool zstring = sym->flags & SYM_ZSTRING;
        value        = cut_string(in, value, zstring, sym->width - zstring, line);
    }
    bool other = value.tag == CELL_RECORD
                 && (value.record->type != sym->record
                     || (dst->tag == CELL_RECORD && dst->record->type != sym->record));
    if (sym->type == TYPE_RECORD && sym->record && other) {
        slice(in, sym->record, dst, value, line);
        return;
    }
    if (sym->type == TYPE_RECORD) {
        fill_cell(in, dst, value, line); /* in place: what refers into it still does */
        return;
    }

    /* A string whose ending NUL s[LEN(s)] wrote over is copied, as fbc
     * copies every string it assigns: the copy ends in a NUL of its own. */
    if (value.tag == CELL_STRING && value.string && value.string->text[value.string->length]) {
        basic_string_t *was = value.string;
        value               = cell_string(string_new(in->heap, was->text, was->length, line));
        string_release(in->heap, was);
    }
    cell_move(in->heap, dst, value);
}

/**
 * Puts a value into what a target names: a variable, an array element or
 * a record's field.
 *
 * @param in      the interpreter
 * @param target  the NAME or MEMBER
 * @param value   the value, worked out before (it may resize the array)
 */
void assign(interp_t *in, const ast_node_t *target, cell_t value) {
    if (target->kind == AST_INDEX) {
        char_place_t at = char_place(in, target);
        char_write(in, &at, value);
        return;
    }
    store(in, target->symbol, target_cell(in, target), value, target->line);
}

/**
 * Whether INPUT, LINE INPUT or READ puts what it takes into what it fills:
 * a variable, an element or a field. Anything else fbc lets them fill (a
 * FUNCTION's value) is only worked out (unfilled), the value let go.
 *
 * @param target  what is filled
 * @return        true for a variable, element or field
 */
static bool fillable(const ast_node_t *target) {
    const symbol_t *sym = target->symbol;
    if (target->kind == AST_INDEX) {
        return true;
    }
    if (target->kind == AST_NAME) {
        return sym && (sym->kind == SYM_VARIABLE || sym->kind == SYM_ARRAY);
    }
    return target->kind == AST_MEMBER && sym && !symbols_is_method(sym);
}

/**
 * Works out what INPUT, LINE INPUT or READ fills if it is no variable,
 * element or field, as fbc does before it reads, and lets the value go.
 *
 * @param in      the interpreter
 * @param target  what is filled
 */
void unfilled(interp_t *in, const ast_node_t *target) {
    if (!fillable(target)) {
        cell_t value = eval(in, target);
        cell_clear(in->heap, &value);
    }
}

/**
 * Puts a value INPUT, LINE INPUT or READ took into what it fills, or, for
 * what is no variable, element or field, lets it go.
 *
 * @param in      the interpreter
 * @param target  what is filled
 * @param value   the value, of the target's type
 */
void fill(interp_t *in, const ast_node_t *target, cell_t value) {
    if (fillable(target)) {
        assign(in, target, value);
        return;
    }
    cell_clear(in->heap, &value);
}

/**
 * A string literal's value: its text, with doubled quotes made single.
 *
 * @param in    the interpreter
 * @param node  the STRING
 * @return      a new string
 */
static basic_string_t *literal(interp_t *in, const ast_node_t *node) {
    basic_string_t *s = string_new(in->heap, node->text, node->length, node->line);
    if (!(node->flags & AST_QUOTES)) {
        return s;
    }
    uint32_t to = 0;
    for (uint32_t from = 0; from < s->length; from++, to++) {
        s->text[to] = s->text[from];
        from += s->text[from] == '"';
    }
    s->length = to;
    return s;
}

/**
 * The value of a name: a variable, an array element, a CONST, or a
 * FUNCTION's result. A record is copied whole.
 *
 * @param in    the interpreter
 * @param node  the NAME
 * @return      its value, which the caller owns
 */
static cell_t eval_name(interp_t *in, const ast_node_t *node) {
    const symbol_t *sym = node->symbol;
    if (sym->kind == SYM_FUNCTION) {
        return call_procedure(in, sym, NULL, node->a, node->line);
    }

    /* A CONST is its value, of its type, wherever it is used: fbc knows
     * it before the program runs, even where a GOTO skipped the CONST. */
    if (sym->kind == SYM_CONST) {
        cell_t value = cell_number(0);
        store(in, sym, &value, eval(in, sym->node->b), node->line);
        return value;
    }
    const cell_t *cell = sym->kind == SYM_ARRAY ? element_cell(in, node) : variable_cell(in, sym);
    return fixed_view(in, node, typed(sym, cell_clone(in->heap, cell, node->line)));
}

/**
 * Works out an operator on two strings: + joins them, the comparisons
 * compare them.
 *
 * @param in    the interpreter
 * @param node  the BINARY
 * @return      its value
 */
static cell_t string_binary(interp_t *in, const ast_node_t *node) {
    basic_string_t *a = eval_string(in, node->a);
    basic_string_t *b = eval_string(in, node->b);
    cell_t          result;
    if (node->op == TOK_PLUS) {
        result = cell_string(string_join(in->heap, a, b, node->line));
    } else {
        cell_t order = cell_whole(TOK_INTEGER, string_compare(a, b));
        result       = operate(in, node->op, order, cell_whole(TOK_INTEGER, 0), node->line);
    }

    string_release(in->heap, a);
    string_release(in->heap, b);
    return result;
}

/**
 * An operand of &, as text: a string as it is, a number as STR shows it.
 *
 * @param in    the interpreter
 * @param node  the operand
 * @return      a string, which the caller owns
 */
static basic_string_t *eval_text(interp_t *in, const ast_node_t *node) {
    if (node->type == TYPE_STRING) {
        return eval_string(in, node);
    }
    return number_text(in, eval(in, node), node->line);
}

/**
 * The value of an operator with two operands.
 *
 * @param in    the interpreter
 * @param node  the BINARY
 * @return      its value, which the caller owns
 */
static cell_t binary(interp_t *in, const ast_node_t *node) {
    if (node->op == TOK_AMPERSAND) {
        basic_string_t *a = eval_text(in, node->a);
        basic_string_t *b = eval_text(in, node->b);
        cell_t          r = cell_string(string_join(in->heap, a, b, node->line));
        string_release(in->heap, a);
        string_release(in->heap, b);
        return r;
    }
    if (node->a->type == TYPE_STRING) {
        return string_binary(in, node);
    }

    /* ANDALSO and ORELSE work out their right operand only if needed, and
     * give an INTEGER, -1 or 0, or a BOOLEAN of two (numeric_keyword). */
    cell_t a = eval(in, node->a);
    if (node->op == TOK_ANDALSO || node->op == TOK_ORELSE) {
        bool truth = numeric_double(&a) != 0;
        if (truth == (node->op == TOK_ANDALSO)) {
            cell_t b = eval(in, node->b);
            truth    = numeric_double(&b) != 0;
        }
        return cell_whole(numeric_keyword(node), truth ? -1 : 0);
    }
    return operate(in, node->op, a, eval(in, node->b), node->line);
}

/**
 * Works out IS: whether a record is of a TYPE, or of one that extends it.
 *
 * @param in    the interpreter
 * @param node  the IS
 * @return      true if it is
 */
static bool eval_is(interp_t *in, const ast_node_t *node) {
    const cell_t   *cell = symbols_is_place(node->a) ? target_cell(in, node->a)
                                                     : temporary(in, eval(in, node->a), node->line);
    const symbol_t *type = cell->tag == CELL_RECORD ? cell->record->type : node->a->symbol->record;
    return type == node->symbol || symbols_base_level(type, node->symbol) > 0;
}

/**
 * Works out a conversion: a number to its type as a variable of it takes
 * it, a string read into it as READ reads one (text_number); a string to
 * a string stays itself.
 *
 * @param in    the interpreter
 * @param node  the CONVERT
 * @return      the value, of the type
 */
static cell_t eval_convert(interp_t *in, const ast_node_t *node) {
    cell_t value = eval(in, node->a);
    if (node->op == TOK_STRING) {
        return value;
    }
    if (value.tag == CELL_STRING) {
        basic_string_t *s = value.string;
        cell_t          n = text_number(node->op, string_text(s), string_length(s));
        string_release(in->heap, s);
        value = n;
    }
    return numeric_value(value, node->op);
}

/**
 * Works out IIF: only the value the condition picks; a number of the type
 * of both (numeric_keyword).
 *
 * @param in    the interpreter
 * @param node  the IIF
 * @return      the value
 */
static cell_t eval_iif(interp_t *in, const ast_node_t *node) {
    cell_t condition = eval(in, node->a);
    cell_t value     = eval(in, numeric_double(&condition) != 0 ? node->b : node->c);
    if (node->type != TYPE_DOUBLE) {
        return value;
    }
    return numeric_value(value, numeric_keyword(node));
}

/**
 * Works out an expression.
 *
 * @param in    the interpreter
 * @param node  the expression
 * @return      its value, which the caller owns
 */
cell_t eval(interp_t *in, const ast_node_t *node) {
    switch (node->kind) {
    case AST_NUMBER:
        if (numeric_whole(node->numeric)) {
            return cell_whole(node->numeric, node->whole);
        }
        return numeric_value(cell_number(node->number), node->numeric);
    case AST_STRING:
        return cell_string(literal(in, node));
    case AST_NAME:
        return eval_name(in, node);
    case AST_MEMBER:
        return eval_member(in, node);
    case AST_RECORD:
        return eval_record(in, node);
    case AST_CONSTRUCT:
        return eval_construct(in, node);
    case AST_IS:
        return cell_whole(TOK_INTEGER, eval_is(in, node) ? -1 : 0);
    case AST_CONVERT:
        return eval_convert(in, node);
    case AST_IIF:
        return eval_iif(in, node);
    case AST_INDEX:
        return eval_index(in, node);
    case AST_WIDTH:
        return eval_width(in, node);
    case AST_BUILTIN:
        return call_builtin(in, node);
    case AST_UNARY:
        return operate_unary(node->op, eval(in, node->a));
    default:
        return binary(in, node);
    }
}

/**
 * Works out a numeric expression.
 *
 * @param in    the interpreter
 * @param node  the expression, of type DOUBLE
 * @return      its value
 */
double eval_number(interp_t *in, const ast_node_t *node) {
    cell_t value = eval(in, node);
    return numeric_double(&value);
}

/**
 * Works out a numeric expression as a whole number.
 *
 * @param in    the interpreter
 * @param node  the expression, of type DOUBLE
 * @return      its value, rounded; raises OVERFLOW past 64 bits
 */
int64_t eval_integer(interp_t *in, const ast_node_t *node) {
    cell_t value = eval(in, node);
    if (numeric_whole(value.kind)) {
        return value.whole;
    }
    return to_integer(in, value.number, node->line);
}

/**
 * Works out a string expression.
 *
 * @param in    the interpreter
 * @param node  the expression, of type STRING
 * @return      its value (NULL for ""), which the caller owns
 */
basic_string_t *eval_string(interp_t *in, const ast_node_t *node) {
    return eval(in, node).string;
}
