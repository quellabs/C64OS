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
#include "lib/lib.h"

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
 * Where a variable's slot is: in the frame of the call being run, or a
 * global one.
 *
 * @param in   the interpreter
 * @param sym  the variable or array
 * @return     its slot's address
 */
uint8_t *slot_address(interp_t *in, const symbol_t *sym) {
    if (sym->flags & SYM_LOCAL) {
        return in->frame->bytes + sym->offset;
    }
    return in->globals[sym->slot].at;
}

/**
 * How many bytes a reference reaches: its value's, or an array's
 * descriptor's.
 *
 * @param sym  the reference, laid out
 * @return     the bytes
 */
static uint64_t reached(const symbol_t *sym) {
    return sym->kind == SYM_ARRAY ? sizeof(fb_array_t) : sym->size;
}

/**
 * Where a variable's value lives: its slot, or what the address in it
 * stands for (a BYREF parameter's, a reference's, THIS, an array
 * parameter's, a WITH's: symbols_holds_address). An array's is the whole
 * array.
 *
 * @param in   the interpreter
 * @param sym  the variable's (or array's) symbol
 * @return     its place
 */
place_t variable_place(interp_t *in, const symbol_t *sym) {
    uint8_t *at = slot_address(in, sym);
    if (symbols_holds_address(sym)) {
        /* A reference whose memory was given back since (REDIM, ERASE). */
        at = address_read(at);
        pointer_check(in, (uint64_t)(uintptr_t)at, reached(sym), in->line);
    }
    return (place_t){ .at = at, .sym = sym, .array = sym->kind == SYM_ARRAY };
}

/**
 * The place of an array element.
 *
 * @param in    the interpreter
 * @param name  the NAME with its indexes
 * @return      the element's place; raises the errors of index_array
 */
place_t element_place(interp_t *in, const ast_node_t *name) {
    int64_t  index[ARRAY_DIMENSIONS_MAX];
    uint32_t count = eval_indexes(in, name->a, index, name->line);

    /* The array is looked up after the indexes, which may call a FUNCTION
     * that resizes it. */
    return index_array(in, variable_place(in, name->symbol), index, count, name->line);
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
 * The place of an array's element at the given indexes.
 *
 * @param in     the interpreter
 * @param whole  the whole array's place
 * @param index  the indexes
 * @param count  how many
 * @param line   the program line, for the error
 * @return       the element's place; raises OUT OF BOUNDS ARRAY ACCESS for
 *               an index outside the bounds or an array not sized yet,
 *               WRONG NUMBER OF DIMENSIONS for the wrong number of indexes
 */
place_t index_array(interp_t *in, place_t whole, const int64_t *index, uint32_t count,
                    uint32_t line) {
    _Alignas(8) uint8_t room[ARRAY_VIEW_ROOM];
    const fb_array_t   *a = array_view(in->heap, whole, (fb_array_t *)room);
    return place_at(array_element(in, a, index, count, line), whole.sym);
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
 * The value a place holds, as a name or member reads it: a STRING * n or
 * ZSTRING * n as fixed_view gives it.
 *
 * @param in    the interpreter
 * @param node  the NAME or MEMBER read
 * @param p     its place
 * @return      the value, which the caller owns
 */
cell_t read_place(interp_t *in, const ast_node_t *node, place_t p) {
    return fixed_view(in, node, place_read(in, p, node->line));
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
    place_write(in, target_place(in, target), value, target->line);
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
    if (target->kind == AST_INDEX || target->kind == AST_DEREF) {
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
 * A string literal's value: its characters, as the parser read them
 * (escape_string), up to a NUL in them (!"a\0b" is "a"): a literal is a
 * ZSTRING, as in fbc.
 *
 * @param in    the interpreter
 * @param node  the STRING
 * @return      a new string
 */
static basic_string_t *literal(interp_t *in, const ast_node_t *node) {
    uint32_t length = 0;
    while (length < node->length && node->text[length] != '\0') {
        length++;
    }
    return string_new(in->heap, node->text, length, node->line);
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
        cell_t value = eval(in, sym->node->b);
        if (sym->type != TYPE_DOUBLE) {
            return value;
        }
        return numeric_value(value, sym->declared == TOK_NONE ? TOK_DOUBLE : sym->declared);
    }
    place_t p = sym->kind == SYM_ARRAY ? element_place(in, node) : variable_place(in, sym);
    return read_place(in, node, p);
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
    if ((node->op == TOK_PLUS || node->op == TOK_MINUS) && (node->a->target || node->b->target)) {
        return pointer_arithmetic(in, node);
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
    const uint8_t  *bytes = record_address(in, node->a);
    const symbol_t *type  = record_type(bytes, node->a->symbol->record);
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
    return numeric_value(value, node->op == TOK_PTR ? TOK_UINTEGER : node->op);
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
    case AST_VIEW_PRINT:
        return eval_view_print(in, node);
    case AST_GET:
    case AST_PUT:
        return eval_get_put(in, node);
    case AST_BUILTIN:
        return call_builtin(in, node);
    case AST_UNARY:
        return operate_unary(node->op, eval(in, node->a));
    case AST_ADDRESS:
        return pointer_address(in, node);
    case AST_DEREF:
        return read_place(in, node, pointer_place(in, node));
    case AST_NEW:
        return eval_new(in, node);
    case AST_INDIRECT:
        return eval_indirect(in, node);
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
