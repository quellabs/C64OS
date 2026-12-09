/*
 * Statements: running blocks one statement after the other, the control
 * flow (IF, loops, SELECT, GOTO, EXIT, CONTINUE, RETURN, END), and
 * declarations and assignments.
 *
 * Every statement, and every round of a loop (an empty one runs no
 * statement), looks for STOP now and then.
 *
 * A statement tells its block how it ended (flow_t): most go on with the
 * next statement; EXIT, CONTINUE and RETURN pass up until the loop or call
 * they belong to; a GOTO passes up until the block that holds its label,
 * or, for one in a block the GOTO is not in (AST_INTO), the statement
 * that holds that block. The statement is then entered at the label, as
 * fbc does (interp_t.entering): each block on the way skips what starts
 * it (a FOR's start, a loop's first test, an IF's condition).
 */
#include "basic/interpreter/runtime.h"
#include "lib/lib.h"

static flow_t exec_statement(interp_t *in, const ast_node_t *node);

/**
 * Whether a list of statements holds a node.
 *
 * @param list  the list
 * @param node  the node
 * @return      true if it does
 */
static bool holds(const ast_node_t *list, const ast_node_t *node) {
    for (; list; list = list->next) {
        if (list == node) {
            return true;
        }
    }
    return false;
}

/**
 * Whether a statement's blocks hold a label, at any depth.
 *
 * @param node    the statement
 * @param target  the LABEL
 * @return        true if they do
 */
static bool encloses(const ast_node_t *node, const ast_node_t *target);

/**
 * Whether a list of statements holds a label, directly or in their blocks.
 *
 * @param list    the statements
 * @param target  the LABEL
 * @return        true if it does
 */
static bool within(const ast_node_t *list, const ast_node_t *target) {
    for (; list; list = list->next) {
        if (list == target || encloses(list, target)) {
            return true;
        }
    }
    return false;
}

/**
 * Whether a statement's blocks hold a label, at any depth.
 *
 * @param node    the statement
 * @param target  the LABEL
 * @return        true if they do
 */
static bool encloses(const ast_node_t *node, const ast_node_t *target) {
    switch (node->kind) {
    case AST_IF:
        return within(node->body, target) || within(node->b, target);
    case AST_FOR:
    case AST_DO:
    case AST_WHILE:
    case AST_WITH:
    case AST_SCOPE:
    case AST_SELECT:
    case AST_CASE:
        return within(node->body, target);
    default:
        return false;
    }
}

/**
 * Where a GOTO goes on in a list of statements: at its label, or for a
 * label in a block the GOTO is not in, at the statement that holds the
 * block, which is then entered (interp_t.entering).
 *
 * @param in    the interpreter
 * @param list  the statements
 * @return      the statement; NULL if the label is not in the list
 */
static const ast_node_t *toward(interp_t *in, const ast_node_t *list) {
    if (holds(list, in->target)) {
        in->entering = false;
        return in->target;
    }
    for (const ast_node_t *n = list; in->into && n; n = n->next) {
        if (encloses(n, in->target)) {
            in->entering = true;
            return n;
        }
    }
    return NULL;
}

/**
 * Runs a block's statements in order, or, entered on the way to a label,
 * from it (toward). A GOTO to a label in it goes on from there; anything
 * else that leaves the block passes up. The variables made in it are not
 * destroyed (exec_block does that).
 *
 * @param in    the interpreter
 * @param list  the statements
 * @return      how the block ended
 */
flow_t exec_statements(interp_t *in, const ast_node_t *list) {
    const ast_node_t *node = in->entering ? toward(in, list) : list;
    while (node) {
        flow_t flow = exec_statement(in, node);
        if (flow == FLOW_NEXT) {
            node = node->next;
            continue;
        }
        node = flow == FLOW_GOTO ? toward(in, list) : NULL;
        if (!node) {
            return flow;
        }
    }
    return FLOW_NEXT;
}

/**
 * Runs a block, then destroys the variables made in it, however it ended.
 *
 * @param in    the interpreter
 * @param list  the statements
 * @return      how the block ended
 */
flow_t exec_block(interp_t *in, const ast_node_t *list) {
    uint32_t mark = in->objects.count;
    flow_t   flow = exec_statements(in, list);
    objects_destroy(in, mark);
    return flow;
}

/**
 * Whether a condition holds: anything but 0 counts as true. Its
 * temporaries are destroyed before what it decides runs.
 *
 * @param in    the interpreter
 * @param cond  the condition
 * @return      true if it holds
 */
static bool truth(interp_t *in, const ast_node_t *cond) {
    uint32_t mark   = in->temporaries.count;
    bool     result = eval_number(in, cond) != 0;
    temporaries_destroy(in, mark, cond->line);
    return result;
}

/**
 * What a loop does with how its body ended: go round again, stop, or pass
 * it up.
 *
 * @param flow       how the body ended
 * @param exit       the EXIT that leaves this kind of loop
 * @param next       the CONTINUE that goes round this kind again
 * @param pass       receives how the loop itself ends, if it stops
 * @return           true to go round again
 */
static bool loop_goes_on(flow_t flow, flow_t exit, flow_t next, flow_t *pass) {
    if (flow == FLOW_NEXT || flow == next) {
        return true;
    }
    *pass = flow == exit ? FLOW_NEXT : flow;
    return false;
}

/**
 * Runs an IF: THEN's statements if the condition holds, else the ELSE
 * part (an ELSEIF is an IF there); entered at a label, the part that
 * holds it.
 *
 * @param in    the interpreter
 * @param node  the IF
 * @return      how the part run ended
 */
static flow_t exec_if(interp_t *in, const ast_node_t *node) {
    if (in->entering) {
        return exec_block(in, within(node->body, in->target) ? node->body : node->b);
    }
    return exec_block(in, truth(in, node->a) ? node->body : node->b);
}

/**
 * Runs a FOR loop whose variable is a record, by its TYPE's operators as
 * FreeBASIC does: the statements that start it and its end and step, and
 * call FOR; then, while NEXT gives anything but 0, the body and STEP. The
 * records the loop made are destroyed when it ends, the last made first.
 *
 * @param in    the interpreter
 * @param node  the FOR, with RECORD_FOR
 * @return      how it ended
 */
static flow_t exec_record_for(interp_t *in, const ast_node_t *node) {
    uint32_t mark  = in->objects.count;
    bool     enter = in->entering; /* at a label in it: no test before the first round */
    in->entering   = false;
    flow_t pass    = exec_statements(in, node->b);
    in->entering   = enter;
    while (pass == FLOW_NEXT) {
        interp_poll(in, node->line);
        if (!enter && !truth(in, node->c)) {
            break;
        }
        enter       = false;
        flow_t flow = exec_block(in, node->body);
        if (!loop_goes_on(flow, FLOW_EXIT_FOR, FLOW_CONTINUE_FOR, &pass)) {
            break;
        }
        exec_statement(in, node->d);
    }
    objects_destroy(in, mark);
    return pass;
}

/* A FOR loop's end and step, worked out once. */
typedef struct {
    cell_t end;
    cell_t step;
    bool   up; /* whether the step is not negative */
} for_range_t;

/**
 * Starts a FOR loop: works out its end and step, once, and puts its start
 * into the variable. As in fbc, the end is of the variable's type, and
 * the step too but signed or unsigned as written (so a UBYTE can count
 * down by -1). A loop entered at a label in it (interp_t.entering) keeps
 * the variable as it is, as fbc's does.
 *
 * @param in     the interpreter
 * @param node   the FOR
 * @param enter  true if the loop is entered at a label
 * @return       the end and step
 */
static for_range_t for_start(interp_t *in, const ast_node_t *node, bool enter) {
    const symbol_t *sym  = node->a->symbol;
    token_type_t    kind = sym->declared == TOK_NONE ? TOK_DOUBLE : sym->declared;
    uint32_t        mark = in->temporaries.count;
    cell_t          from = enter ? cell_number(0) : eval(in, node->b);
    for_range_t     r;
    r.end       = numeric_value(eval(in, node->c), kind);
    cell_t step = node->d ? eval(in, node->d) : cell_whole(TOK_INTEGER, 1);
    r.step      = numeric_value(step, numeric_signedness(kind, numeric_unsigned(step.kind)));
    r.up        = numeric_unsigned(r.step.kind) || numeric_double(&r.step) >= 0;
    temporaries_destroy(in, mark, node->line);
    if (!enter) {
        place_write(in, variable_place(in, sym), from, node->line);
    }
    return r;
}

/**
 * Runs a FOR loop. The end and step are worked out once; the variable is
 * read back every round, so the body may change it. Entered at a label,
 * the first round runs from it, without the test. The variable keeps
 * the bits its type holds, so a BYTE counting to 127 goes on for ever, as
 * in fbc.
 *
 * @param in    the interpreter
 * @param node  the FOR
 * @return      how it ended
 */
static flow_t exec_for(interp_t *in, const ast_node_t *node) {
    if (node->flags & AST_RECORD_FOR) {
        return exec_record_for(in, node);
    }
    const symbol_t *sym   = node->a->symbol;
    bool            enter = in->entering;
    in->entering          = false;
    for_range_t r         = for_start(in, node, enter);
    in->entering          = enter;

    flow_t pass = FLOW_NEXT;
    for (;;) {
        interp_poll(in, node->line);
        place_t at    = variable_place(in, sym);
        cell_t  value = place_read(in, at, node->line);
        cell_t  goes =
            operate(in, r.up ? TOK_LESS_EQUAL : TOK_GREATER_EQUAL, value, r.end, node->line);
        if (!enter && goes.whole == 0) {
            return FLOW_NEXT;
        }
        enter       = false;
        flow_t flow = exec_block(in, node->body);
        if (!loop_goes_on(flow, FLOW_EXIT_FOR, FLOW_CONTINUE_FOR, &pass)) {
            return pass;
        }
        at = variable_place(in, sym);
        place_write(in, at,
                    operate(in, TOK_PLUS, place_read(in, at, node->line), r.step, node->line),
                    node->line);
    }
}

/**
 * Whether a DO loop's condition lets it go on: DO WHILE while it holds,
 * DO UNTIL until it does, plain DO for ever.
 *
 * @param in    the interpreter
 * @param node  the DO
 * @return      true to go on
 */
static bool do_test(interp_t *in, const ast_node_t *node) {
    if (node->op == TOK_NONE) {
        return true;
    }
    return truth(in, node->a) == (node->op == TOK_WHILE);
}

/**
 * Runs a DO loop, testing before every round or, with LOOP WHILE or LOOP
 * UNTIL, after it. Entered at a label, the first round runs from it,
 * without a test before it.
 *
 * @param in    the interpreter
 * @param node  the DO
 * @return      how it ended
 */
static flow_t exec_do(interp_t *in, const ast_node_t *node) {
    bool   at_end = node->flags & AST_TEST_AT_END;
    bool   enter  = in->entering;
    flow_t pass   = FLOW_NEXT;
    for (;;) {
        interp_poll(in, node->line);
        if (!enter && !at_end && !do_test(in, node)) {
            return FLOW_NEXT;
        }
        enter       = false;
        flow_t flow = exec_block(in, node->body);
        if (!loop_goes_on(flow, FLOW_EXIT_DO, FLOW_CONTINUE_DO, &pass)) {
            return pass;
        }
        if (at_end && !do_test(in, node)) {
            return FLOW_NEXT;
        }
    }
}

/**
 * Runs a WHILE loop. Entered at a label, the first round runs from it,
 * without the test.
 *
 * @param in    the interpreter
 * @param node  the WHILE
 * @return      how it ended
 */
static flow_t exec_while(interp_t *in, const ast_node_t *node) {
    flow_t pass  = FLOW_NEXT;
    bool   enter = in->entering;
    while (enter || truth(in, node->a)) {
        enter = false;
        interp_poll(in, node->line);
        flow_t flow = exec_block(in, node->body);
        if (!loop_goes_on(flow, FLOW_EXIT_WHILE, FLOW_CONTINUE_WHILE, &pass)) {
            return pass;
        }
    }
    return FLOW_NEXT;
}

/**
 * Compares a SELECT's value with a CASE's value.
 *
 * @param in     the interpreter
 * @param value  the SELECT's value
 * @param node   the CASE's expression, of the same type
 * @return       below 0, 0 or above 0 as value is below, equal to or above it
 */
static int case_compare(interp_t *in, const cell_t *value, const ast_node_t *node) {
    cell_t other = eval(in, node);
    int    order;
    if (node->type == TYPE_STRING) {
        order = string_compare(value->string, other.string);
        string_release(in->heap, other.string);
    } else {
        order = operate(in, TOK_LESS, *value, other, node->line).whole      ? -1
                : operate(in, TOK_GREATER, *value, other, node->line).whole ? 1
                                                                            : 0;
    }
    return order;
}

/**
 * Whether one test of a CASE matches: a value, a range (x TO y), or a
 * comparison (IS < x).
 *
 * @param in     the interpreter
 * @param value  the SELECT's value
 * @param test   the test
 * @return       true if it matches
 */
static bool case_matches(interp_t *in, const cell_t *value, const ast_node_t *test) {
    if (test->kind == AST_RANGE) {
        return case_compare(in, value, test->a) >= 0 && case_compare(in, value, test->b) <= 0;
    }
    if (test->kind != AST_CASE_IS) {
        return case_compare(in, value, test) == 0;
    }

    int order = case_compare(in, value, test->a);
    switch (test->op) {
    case TOK_EQUAL:
        return order == 0;
    case TOK_UNEQUAL:
        return order != 0;
    case TOK_LESS:
        return order < 0;
    case TOK_GREATER:
        return order > 0;
    case TOK_LESS_EQUAL:
        return order <= 0;
    default:
        return order >= 0;
    }
}

/**
 * Runs a SELECT CASE: the first CASE that matches, or CASE ELSE; entered
 * at a label, the CASE that holds it.
 *
 * @param in    the interpreter
 * @param node  the SELECT
 * @return      how the chosen CASE ended
 */
static flow_t exec_select(interp_t *in, const ast_node_t *node) {
    for (const ast_node_t *c = node->body; in->entering && c; c = c->next) {
        if (within(c->body, in->target)) {
            return exec_block(in, c->body);
        }
    }
    cell_t value = eval(in, node->a);

    /* Find the CASE; its body runs after the value is given back. */
    const ast_node_t *chosen = NULL;
    for (const ast_node_t *c = node->body; c && !chosen; c = c->next) {
        bool match = c->flags & AST_CASE_ELSE;
        for (const ast_node_t *test = c->a; test && !match; test = test->next) {
            match = case_matches(in, &value, test);
        }
        chosen = match ? c : NULL;
    }
    cell_clear(in->heap, &value);
    return chosen ? exec_block(in, chosen->body) : FLOW_NEXT;
}

/**
 * Works out an array's bounds from its RANGEs: (10) is 0 to 10, (1 TO 8)
 * is 1 to 8.
 *
 * @param in     the interpreter
 * @param range  the first RANGE
 * @param shape  receives the dimensions and bounds
 * @param line   the program line, for the error
 */
void array_shape(interp_t *in, const ast_node_t *range, array_shape_t *shape, uint32_t line) {
    shape->dimensions = 0;
    for (; range; range = range->next) {
        if (shape->dimensions == ARRAY_DIMENSIONS_MAX) {
            interp_raise(in, BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, line);
        }
        uint32_t d      = shape->dimensions++;
        shape->lower[d] = range->a ? eval_integer(in, range->a) : 0;
        shape->upper[d] = eval_integer(in, range->b);
    }
}

/**
 * Destroys the elements REDIM PRESERVE cuts off an array, the last first.
 *
 * @param in     the interpreter
 * @param whole  the whole array's place, its descriptor
 * @param shape  its new dimensions and bounds
 * @param line   the program line, for errors
 */
static void cut_elements(interp_t *in, place_t whole, const array_shape_t *shape, uint32_t line) {
    const fb_array_t *a     = (const fb_array_t *)whole.at;
    uint64_t          count = 1;
    for (uint32_t d = 0; d < shape->dimensions; d++) {
        count *= shape->upper[d] >= shape->lower[d] ? shape->upper[d] - shape->lower[d] + 1 : 0;
    }
    for (uint64_t i = array_count(a); i-- > count;) {
        destroy_place(in, place_at(a->ptr + i * (uint64_t)a->element_len, whole.sym), line);
    }
}

/**
 * The place of an array a REDIM sizes: a variable's, or a record's field's
 * (REDIM r.list(5)).
 *
 * @param in    the interpreter
 * @param decl  the REDIM's DECL
 * @return      the whole array's place
 */
static place_t redim_place(interp_t *in, const ast_node_t *decl) {
    bool field = decl->d && !(decl->symbol->flags & SYM_STATIC_MEMBER);
    return field ? target_place(in, decl->d) : variable_place(in, decl->symbol);
}

/**
 * Sizes an array anew (DIM with bounds, REDIM): its new elements are made,
 * records and all, before the array is looked up (making a record may run
 * a FUNCTION: a field's starting value), then they take the place of what
 * it held, which is given back (destroyed before by the caller).
 *
 * @param in    the interpreter
 * @param decl  the DECL, with its bounds
 * @param shape its dimensions and bounds
 */
static void new_array(interp_t *in, const ast_node_t *decl, const array_shape_t *shape) {
    const symbol_t     *sym                   = decl->symbol;
    _Alignas(8) uint8_t room[ARRAY_VIEW_ROOM] = { 0 };
    place_t             made                  = { room, sym, true };
    array_make(in, made, shape, !(sym->flags & (SYM_DYNAMIC | SYM_VAR_LENGTH)), decl->line);
    if (decl->b) {
        fill_array(in, made, decl->b);
    }

    place_t whole = redim_place(in, decl);
    memory_release(in->heap, whole.at, sym, true);
    memcpy(whole.at, room, sizeof(fb_array_t) + shape->dimensions * sizeof(fb_dimension_t));
}

/**
 * Sizes an array (DIM with bounds, REDIM): a new one, or with PRESERVE
 * the old one reshaped, its records kept, those for new elements made and
 * those cut off destroyed.
 *
 * @param in        the interpreter
 * @param decl      the DECL, with its bounds
 * @param preserve  whether to keep the elements
 */
static void size_array(interp_t *in, const ast_node_t *decl, bool preserve) {
    array_shape_t shape;
    array_shape(in, decl->a, &shape, decl->line);
    if (!preserve) {
        new_array(in, decl, &shape);
        return;
    }

    place_t     whole = redim_place(in, decl);
    fb_array_t *a     = array_view(in->heap, whole, NULL); /* sized later: its own */
    if (!a->ptr) {
        array_make(in, whole, &shape, false, decl->line);
        return;
    }
    cut_elements(in, whole, &shape, decl->line);
    uint64_t kept = array_reshape(in, a, whole.sym, &shape, decl->line);
    make_elements(in, whole, kept, decl->line);
}

/**
 * Whether a VAR's or REDIM's name in a procedure written ... STATIC has
 * been declared before: such a variable starts only the first time, as a
 * STATIC one does. The first time marks it.
 *
 * @param sym   the variable
 * @param decl  its DECL here
 * @return      true if it ran before
 */
static bool first_time_only(const symbol_t *sym, ast_node_t *decl) {
    if (!(sym->flags & SYM_STATIC) || sym->node != decl) {
        return false;
    }
    bool before = decl->flags & AST_DONE;
    decl->flags |= AST_DONE;
    return before;
}

/**
 * Notes a variable a VAR or REDIM declared for destroying: a STATIC one's
 * when the program ends (where it is declared), another's when its block
 * ends.
 *
 * @param in    the interpreter
 * @param decl  its DECL
 */
static void keep_declared(interp_t *in, const ast_node_t *decl) {
    place_t p = variable_place(in, decl->symbol);
    if ((decl->symbol->flags & SYM_STATIC) && decl->symbol->node == decl) {
        statics_add(in, p, decl->line);
    } else {
        objects_add(in, p, decl->line);
    }
}

/**
 * Runs REDIM: the old records of an array are destroyed before the new
 * ones are made, unless PRESERVE keeps them. An array REDIM declares is
 * destroyed when its block ends.
 *
 * @param in    the interpreter
 * @param node  the REDIM
 */
static void exec_redim(interp_t *in, const ast_node_t *node) {
    bool preserve = node->flags & AST_PRESERVE;
    for (ast_node_t *decl = node->a; decl; decl = decl->next) {
        if (first_time_only(decl->symbol, decl)) {
            continue;
        }
        if (!preserve) {
            destroy_place(in, redim_place(in, decl), decl->line);
        }
        size_array(in, decl, preserve);
        if (!decl->d) {
            keep_declared(in, decl);
        }
    }
}

/**
 * Gives a fixed array's elements back as they started, in place, as
 * FreeBASIC clears its memory: numbers 0, strings "", and records made
 * again where they are, so that what refers into them still does.
 *
 * @param in     the interpreter
 * @param a      the array's descriptor, its records destroyed
 * @param sym    the array, for its elements' type
 * @param line   the program line, for errors
 */
static void clear_elements(interp_t *in, const fb_array_t *a, const symbol_t *sym, uint32_t line) {
    const symbol_t *record = place_record(sym);
    uint64_t        count  = array_count(a);
    for (uint64_t i = 0; i < count; i++) {
        uint8_t *element = a->ptr + i * (uint64_t)a->element_len;
        memory_release(in->heap, element, sym, false);
        memset(element, 0, (size_t)a->element_len);
        if (record) {
            record_build(in, element, record, line);
        }
    }
}

/**
 * Runs ERASE, as FreeBASIC's fb_ArrayClear and fb_ArrayErase do: an array
 * whose bounds are fixed gets its elements back as they started, its
 * records destroyed and made again where they are; any other is freed,
 * its records destroyed, and has no elements until REDIM sizes it again.
 *
 * @param in    the interpreter
 * @param node  the ERASE
 */
static void exec_erase(interp_t *in, const ast_node_t *node) {
    for (const ast_node_t *target = node->a; target; target = target->next) {
        place_t             whole = array_place(in, target);
        _Alignas(8) uint8_t room[ARRAY_VIEW_ROOM];
        const fb_array_t   *a = array_view(in->heap, whole, (fb_array_t *)room);
        if (!a->ptr) {
            continue;
        }
        destroy_place(in, whole, node->line);
        if (a->flags & FB_ARRAY_FIXED) {
            clear_elements(in, a, whole.sym, node->line);
        } else {
            memory_release(in->heap, whole.at, whole.sym, true);
        }
    }
}

/**
 * Makes a reference (DIM BYREF, VAR BYREF) refer to the place its starting
 * value names, as it is when the declaration runs: its slot holds the
 * address, which variable_place follows. What it refers to is not its
 * own: nothing is destroyed with it.
 *
 * @param in    the interpreter
 * @param decl  the reference's DECL
 */
static void bind_reference(interp_t *in, const ast_node_t *decl) {
    place_t target = { 0 };
    reference(in, decl->b, &target);
    address_write(slot_address(in, decl->symbol), target.at);
}

/**
 * Gives one name of a DIM its starting value: 0, "", a new record, the
 * value written, or a new array.
 *
 * @param in    the interpreter
 * @param decl  the DECL
 */
static void dim_start(interp_t *in, const ast_node_t *decl) {
    const symbol_t *sym = decl->symbol;
    if (sym->kind == SYM_ARRAY && !(sym->flags & SYM_DYNAMIC)) {
        size_array(in, decl, false);
    } else if (sym->kind == SYM_ARRAY) {
        memory_release(in->heap, variable_place(in, sym).at, sym, true);
    } else {
        cell_t value = decl->b                    ? settle_start(in, decl->b, eval(in, decl->b))
                       : sym->record              ? record_make(in, sym->record, decl->line)
                       : sym->type == TYPE_STRING ? cell_string(NULL)
                                                  : cell_number(0);
        place_write(in, variable_place(in, sym), value, decl->line);
    }
}

/**
 * Whether a name of a DIM is made as the program starts (statics_define),
 * not where the DIM stands: a TYPE's STATIC field (DIM Type.name), or a
 * SHARED variable of a program, which fbc makes before the program runs
 * (its starting value is known by then: check_types), unless it is an
 * array whose bounds are known only where it stands. An EXTERN's is made
 * so only if nothing defines it, for LBOUND and UBOUND, which alone may
 * use it then (check_types).
 *
 * @param in    the interpreter
 * @param node  the DIM
 * @param decl  the name's DECL
 * @return      true if it is made as the program starts
 */
static bool made_at_start(const interp_t *in, const ast_node_t *node, const ast_node_t *decl) {
    const symbol_t *sym = decl->symbol;
    if (node->flags & AST_EXTERN) {
        return in->in_program && (sym->flags & SYM_EXTERN) && sym->node == decl
               && !(decl->flags & AST_BYREF);
    }
    if (sym->flags & SYM_STATIC_MEMBER) {
        return true;
    }
    return in->in_program && (node->flags & AST_SHARED) && !(sym->flags & SYM_VAR_LENGTH);
}

/**
 * Runs DIM or STATIC: every name starts again at its starting value, 0,
 * "", a new record, or as a new array. A STATIC variable starts only the
 * first time. A DIM's records are destroyed when its block ends.
 *
 * @param in    the interpreter
 * @param node  the DIM
 */
static void exec_dim(interp_t *in, ast_node_t *node) {
    if (node->flags & (AST_DONE | AST_EXTERN)) {
        return; /* a STATIC that has run; an EXTERN, which only declares */
    }
    if (node->flags & AST_STATIC) {
        node->flags |= AST_DONE;
    }

    for (const ast_node_t *decl = node->a; decl; decl = decl->next) {
        const symbol_t *sym = decl->symbol;
        if (made_at_start(in, node, decl)) {
            continue;
        }
        if (decl->flags & AST_BYREF) {
            bind_reference(in, decl);
            continue;
        }
        dim_start(in, decl);
        if (node->flags & AST_STATIC) {
            statics_add(in, variable_place(in, sym), decl->line);
        } else {
            objects_add(in, variable_place(in, sym), decl->line);
        }
    }
}

/**
 * Gives a variable VAR declares its starting value, or binds a reference
 * VAR declares to what it refers to.
 *
 * @param in    the interpreter
 * @param decl  the DECL, its value in b
 * @return      true for a variable, false for a reference
 */
static bool start_valued(interp_t *in, const ast_node_t *decl) {
    if (decl->flags & AST_BYREF) {
        bind_reference(in, decl);
        return false;
    }
    cell_t value = settle_start(in, decl->b, eval(in, decl->b));
    place_write(in, variable_place(in, decl->symbol), value, decl->line);
    return true;
}

/**
 * Makes a variable DIM declares that is there before the program runs:
 * binds a reference, or gives a variable its starting value, destroyed
 * when the program ends.
 *
 * @param in    the interpreter
 * @param decl  its DECL
 */
static void static_dim(interp_t *in, const ast_node_t *decl) {
    if (decl->flags & AST_BYREF) {
        bind_reference(in, decl);
        return;
    }
    dim_start(in, decl);
    statics_add(in, variable_place(in, decl->symbol), decl->line);
}

/**
 * Makes the variables a VAR declares that are there before the program
 * runs: a namespace's, or VAR SHARED's.
 *
 * @param in    the interpreter
 * @param node  the VAR
 */
static void static_var(interp_t *in, const ast_node_t *node) {
    for (const ast_node_t *decl = node->a; decl; decl = decl->next) {
        if (start_valued(in, decl)) {
            statics_add(in, variable_place(in, decl->symbol), decl->line);
        }
    }
}

/**
 * Makes the variables a NAMESPACE declares, and those of the namespaces
 * in it, in order (namespaces_define).
 *
 * @param in    the interpreter
 * @param node  the NAMESPACE
 */
static void namespace_define(interp_t *in, const ast_node_t *node) {
    for (const ast_node_t *stmt = node->body; stmt; stmt = stmt->next) {
        if (stmt->kind == AST_NAMESPACE) {
            namespace_define(in, stmt);
        }
        bool dim = stmt->kind == AST_DIM && !(stmt->flags & AST_EXTERN);
        for (const ast_node_t *decl = stmt->a; dim && decl; decl = decl->next) {
            static_dim(in, decl);
        }
        if (stmt->kind == AST_VAR) {
            static_var(in, stmt);
        }
    }
}

/**
 * Makes the TYPEs' STATIC fields that DIM Type.name defines, the SHARED
 * variables (DIM, STATIC or VAR SHARED) and the variables of the namespaces, before the program's
 * first statement runs, as FreeBASIC makes them (their starting values
 * are known by then); they are destroyed when it ends, with the STATIC
 * variables. Where a NAMESPACE or such a DIM stands, nothing is left to
 * run.
 *
 * @param in       the interpreter
 * @param program  the program's statements
 */
void statics_define(interp_t *in, const ast_node_t *program) {
    for (const ast_node_t *node = program; node; node = node->next) {
        if (node->kind == AST_NAMESPACE) {
            namespace_define(in, node);
        }
        if (node->kind == AST_VAR && (node->flags & AST_SHARED) && in->in_program) {
            static_var(in, node);
        }
        for (const ast_node_t *decl = node->a; node->kind == AST_DIM && decl; decl = decl->next) {
            if (made_at_start(in, node, decl)) {
                static_dim(in, decl);
            }
        }
    }
}

/**
 * Runs VAR or CONST: every name gets its value.
 *
 * @param in    the interpreter
 * @param node  the VAR or CONST
 */
static void exec_valued(interp_t *in, const ast_node_t *node) {
    if (in->in_program && (node->flags & AST_SHARED)) {
        return; /* VAR SHARED: made as the program starts (statics_define) */
    }
    for (ast_node_t *decl = node->a; decl; decl = decl->next) {
        if (first_time_only(decl->symbol, decl)) {
            continue;
        }
        if (start_valued(in, decl)) {
            keep_declared(in, decl);
        }
    }
}

/**
 * Works out a compound assignment's new value from the target's value:
 * x += 1 is x = x + 1.
 *
 * @param in    the interpreter
 * @param node  the ASSIGN
 * @param old   the target's value, given back here
 * @param add   the value on the right, given back here
 * @return      the new value
 */
static cell_t compound(interp_t *in, const ast_node_t *node, cell_t old, cell_t add) {
    if (node->a->type == TYPE_STRING) {
        basic_string_t *right =
            add.tag == CELL_STRING ? add.string : number_text(in, add, node->line);
        cell_t result = cell_string(string_join(in->heap, old.string, right, node->line));
        string_release(in->heap, old.string);
        string_release(in->heap, right);
        return result;
    }
    if (node->a->target) {
        uint64_t count = (uint64_t)numeric_value(add, TOK_INTEGER).whole; /* p += n */
        add            = cell_whole(TOK_INTEGER, (int64_t)(count * node->a->target->size));
    }
    return operate(in, node->op, old, add, node->line);
}

/**
 * Runs an assignment, plain or compound. One without a value is a call's
 * value standing alone (IIF(1, f(), 2), check_types' converted_assign):
 * it is worked out and let go.
 *
 * @param in    the interpreter
 * @param node  the ASSIGN
 */
static void exec_assign(interp_t *in, const ast_node_t *node) {
    if (!node->b) {
        cell_t result = eval(in, node->a);
        if (result.tag == CELL_RECORD) {
            temporary(in, result, node->line); /* destroyed when the statement ends */
        } else {
            cell_clear(in->heap, &result);
        }
        return;
    }

    /* A character of a string, s[i] += 1, is found once. */
    cell_t value = settle(in, node->b, eval(in, node->b));
    if (node->a->kind == AST_INDEX) {
        char_place_t at = char_place(in, node->a);
        if (node->op != TOK_EQUAL) {
            value = compound(in, node, char_read(in, &at), value);
        }
        char_write(in, &at, value);
        return;
    }
    if (node->op != TOK_EQUAL) {
        cell_t old = read_place(in, node->a, target_place(in, node->a));
        value      = compound(in, node, old, value);
    }
    assign(in, node->a, value);
}

/**
 * One side of a SWAP: a character of a string, s[i], or a place.
 */
typedef struct {
    bool         character;
    char_place_t at;
    place_t      place;
} swapped_t;

/**
 * Finds one side of a SWAP of characters.
 *
 * @param in    the interpreter
 * @param node  the INDEX, or the NAME or MEMBER
 * @return      the side
 */
static swapped_t swap_side(interp_t *in, const ast_node_t *node) {
    swapped_t side = { .character = node->kind == AST_INDEX };
    if (side.character) {
        side.at = char_place(in, node);
    } else {
        side.place = target_place(in, node);
    }
    return side;
}

/**
 * Reads one side of a SWAP of characters.
 *
 * @param in    the interpreter
 * @param side  the side
 * @param line  the program line, for errors
 * @return      its number
 */
static cell_t swap_read(interp_t *in, const swapped_t *side, uint32_t line) {
    return side->character ? char_read(in, &side->at) : place_read(in, side->place, line);
}

/**
 * Writes one side of a SWAP of characters.
 *
 * @param in     the interpreter
 * @param side   the side
 * @param value  the number, fitted to its type
 * @param line   the program line, for errors
 */
static void swap_write(interp_t *in, const swapped_t *side, cell_t value, uint32_t line) {
    if (side->character) {
        char_write(in, &side->at, value);
    } else {
        place_write(in, side->place, value, line);
    }
}

/**
 * Runs SWAP a, b where one or both are a character of a string, s[i]:
 * each gets the other's number, fitted to its type.
 *
 * @param in    the interpreter
 * @param node  the SWAP
 */
static void swap_characters(interp_t *in, const ast_node_t *node) {
    swapped_t a     = swap_side(in, node->a);
    swapped_t b     = swap_side(in, node->b);
    cell_t    was_a = swap_read(in, &a, node->line);
    cell_t    was_b = swap_read(in, &b, node->line);
    swap_write(in, &a, was_b, node->line);
    swap_write(in, &b, was_a, node->line);
}

/**
 * Runs SWAP a, b. A number goes into the other variable fitted to its
 * type, as an assignment does, and so does a string into a STRING * n
 * or ZSTRING * n, or what a ZSTRING PTR points to, read up to its first
 * NUL from one (fbc's fb_StrSwap); other strings and records change
 * places, byte by byte.
 *
 * @param in    the interpreter
 * @param node  the SWAP
 */
static void exec_swap(interp_t *in, const ast_node_t *node) {
    if (node->a->kind == AST_INDEX || node->b->kind == AST_INDEX) {
        swap_characters(in, node);
        return;
    }
    place_t a     = target_place(in, node->a);
    place_t b     = target_place(in, node->b);
    bool    fixed = node->a->symbol->width || node->b->symbol->width
                    || ((node->a->symbol->flags | node->b->symbol->flags) & SYM_ZSTRING);
    if (node->a->type == TYPE_DOUBLE || (node->a->type == TYPE_STRING && fixed)) {
        cell_t was_a = read_place(in, node->a, a);
        cell_t was_b = read_place(in, node->b, b);
        place_write(in, a, was_b, node->line);
        place_write(in, b, was_a, node->line);
        return;
    }
    place_swap(a, b);
}

/**
 * Puts the string MID, LSET or RSET changed back where it came from, or
 * lets it go if it is no place's (a FUNCTION's value).
 *
 * @param in      the interpreter
 * @param target  the NAME or MEMBER it came from
 * @param dst     its place, or NULL for no place
 * @param value   the string, which this takes over
 */
static void put_back(interp_t *in, const ast_node_t *target, const place_t *dst, cell_t value) {
    if (dst) {
        place_write(in, *dst, value, target->line);
    } else {
        cell_clear(in->heap, &value);
    }
}

/**
 * The MID statement: puts text's characters over the string's from start
 * on, as fbc's fb_StrAssignMid does: at most length of them (all of them
 * for a length below 0), never past the string's end, which stays where
 * it is; nothing if start is outside the string or length is 0. A
 * STRING * n is changed in all its n characters, padding included; a
 * string that is no place (s & "x") is changed and let go. The parts are
 * worked out from the last to the first, as fbc passes them.
 *
 * @param in    the interpreter
 * @param node  the MID
 */
static void exec_mid(interp_t *in, const ast_node_t *node) {
    cell_t  text   = eval(in, node->d);
    int64_t length = node->c ? eval_integer(in, node->c) : -1;
    int64_t start  = eval_integer(in, node->b);
    place_t place;
    bool    is = symbols_is_place(node->a);
    if (is) {
        place = target_place(in, node->a);
    }
    cell_t was = eval(in, node->a);

    /* How many characters go in, as fb_StrAssignMid counts them. */
    int64_t size = string_length(was.string);
    int64_t have = string_length(text.string);
    if (length < 0 || length > have) {
        length = have;
    }
    if (start >= 1 && start <= size && start - 1 + length > size) {
        length = size - start + 1;
    }

    /* Put them over a copy of the string, and the copy in its place. */
    if (start >= 1 && start <= size && length > 0) {
        basic_string_t *out = string_new(in->heap, string_text(was.string), size, node->line);
        for (int64_t i = 0; i < length; i++) {
            out->text[start - 1 + i] = string_text(text.string)[i];
        }
        cell_clear(in->heap, &was);
        was = cell_string(out);
    }
    put_back(in, node->a, is ? &place : NULL, was);
    cell_clear(in->heap, &text);
}

/**
 * A string as LSET or RSET leaves it, as fbc's fb_StrLset and fb_StrRset
 * make it: as long as it was, the text at its left (LSET) or right (RSET)
 * end, cut to fit, and spaces in the rest. An empty string stays empty.
 *
 * @param in    the interpreter
 * @param was   the string set, which the result takes over
 * @param text  the text
 * @param right true for RSET
 * @param line  the program line, for errors
 * @return      the string set
 */
static cell_t lset_text(interp_t *in, cell_t was, const cell_t *text, bool right, uint32_t line) {
    uint32_t size = string_length(was.string);
    uint32_t have = string_length(text->string);
    if (size == 0) {
        return was;
    }

    /* Spaces first, then the text where it goes. */
    uint32_t        keep = have < size ? have : size;
    uint32_t        from = right ? size - keep : 0;
    basic_string_t *out  = string_new(in->heap, NULL, size, line);
    for (uint32_t i = 0; i < size; i++) {
        out->text[i] = ' ';
    }
    for (uint32_t i = 0; i < keep; i++) {
        out->text[from + i] = string_text(text->string)[i];
    }
    cell_clear(in->heap, &was);
    return cell_string(out);
}

/**
 * A record of one TYPE as LSET puts it into a record of another, as fbc's
 * fb_MemCopyClear does: as many bytes as the smaller TYPE takes copied,
 * the rest zeros. What the copy's STRINGs and arrays hold is copied too,
 * so it is its own; a descriptor the bytes do not make sound is made
 * empty (descriptor_at). A record that knows its TYPE goes on naming the
 * target's, so its VIRTUAL procedures are found.
 *
 * @param in     the interpreter
 * @param value  the record, which this gives back
 * @param from   the TYPE of the value as written
 * @param type   the target's TYPE
 * @param line   the program line, for errors
 * @return       the record of the target's TYPE, which the caller owns
 */
static cell_t lset_record(interp_t *in, cell_t *value, const symbol_t *from, const symbol_t *type,
                          uint32_t line) {
    cell_t   out   = record_value(in->heap, type, line);
    uint64_t bytes = from->size < type->size ? from->size : type->size;
    memcpy(out.record->bytes, value->record->bytes, (size_t)bytes);
    record_name_type(out.record->bytes, type);
    memory_deepen(in->heap, out.record->bytes, type, false, line);
    cell_clear(in->heap, value);
    return out;
}

/**
 * Runs LSET or RSET. A string target is set by lset_text; a STRING * n
 * in all its n characters. A record of the same TYPE is copied field by
 * field, as fbc copies its bytes: no LET operator runs; one of another
 * TYPE byte by byte (lset_record). A target that is no place (a
 * FUNCTION's value) is worked out and let go. The value is worked out
 * first, as fbc passes it last.
 *
 * @param in    the interpreter
 * @param node  the LSET
 */
static void exec_lset(interp_t *in, const ast_node_t *node) {
    cell_t  value = settle(in, node->b, eval(in, node->b));
    place_t place;
    bool    is = symbols_is_place(node->a);
    if (is) {
        place = target_place(in, node->a);
    }
    if (value.tag == CELL_RECORD) {
        const symbol_t *type = node->a->symbol->record;
        const symbol_t *from = node->b->symbol->record;
        if (type != from) {
            value = lset_record(in, &value, from, type, node->line);
        }
        if (is) {
            place_write(in, place, value, node->line);
            return;
        }
        temporary(in, value, node->line);
        temporary(in, eval(in, node->a), node->line);
        return;
    }

    cell_t was = lset_text(in, eval(in, node->a), &value, node->op == TOK_RSET, node->line);
    put_back(in, node->a, is ? &place : NULL, was);
    cell_clear(in->heap, &value);
}

/**
 * Runs a statement that always goes on with the next one.
 *
 * @param in    the interpreter
 * @param node  the statement (DIM marks a STATIC done on it)
 */
static void exec_simple(interp_t *in, ast_node_t *node) {
    switch (node->kind) {
    case AST_ASSIGN:
        exec_assign(in, node);
        break;
    case AST_SWAP:
        exec_swap(in, node);
        break;
    case AST_MID:
        exec_mid(in, node);
        break;
    case AST_LSET:
        exec_lset(in, node);
        break;
    case AST_ERASE:
        exec_erase(in, node);
        break;
    case AST_DELETE:
        exec_delete(in, node);
        break;
    case AST_PRINT:
        exec_print(in, node);
        break;
    case AST_WIDTH:
        exec_width(in, node);
        break;
    case AST_INPUT:
        exec_input(in, node);
        in->err = 0;
        break;
    case AST_COMMAND:
        exec_command(in, node);
        break;
    case AST_DIM:
        exec_dim(in, node);
        break;
    case AST_VAR:
    case AST_CONST:
        exec_valued(in, node);
        break;
    case AST_READ:
        exec_read(in, node);
        break;
    case AST_RESTORE:
        exec_restore(in, node);
        break;
    case AST_REDIM:
        exec_redim(in, node);
        in->err = 0; /* as fbc's run-time library sets it */
        break;
    case AST_CALL:
    case AST_INDIRECT: {
        cell_t result = node->kind == AST_INDIRECT ? eval_indirect(in, node)
                        : node->b ? call_member(in, node->b, node->a)
                                  : call_procedure(in, node->symbol, NULL, node->a, node->line);
        if (result.tag == CELL_RECORD) {
            temporary(in, result, node->line); /* destroyed when the statement ends */
        } else {
            cell_clear(in->heap, &result);
        }
        break;
    }
    case AST_RESULT:
        result_store(in, settle(in, node->a, eval(in, node->a)), node->line);
        break;
    case AST_PSET:
        exec_pset(in, node);
        break;
    case AST_LINE:
        exec_line(in, node);
        break;
    case AST_CIRCLE:
        exec_circle(in, node);
        break;
    case AST_IMAGE_GET:
        exec_image_get(in, node);
        break;
    case AST_IMAGE_PUT:
        exec_image_put(in, node);
        break;
    case AST_DRAW_STRING:
        exec_draw_string(in, node);
        break;
    case AST_PAINT:
        exec_paint(in, node);
        break;
    case AST_DRAW:
        exec_draw(in, node);
        break;
    case AST_VIEW:
        exec_view(in, node);
        break;
    case AST_WINDOW:
        exec_window(in, node);
        break;
    case AST_VIEW_PRINT:
        exec_view_print(in, node);
        break;
    case AST_OPEN:
        exec_open(in, node);
        in->err = 0;
        break;
    case AST_CLOSE:
        exec_close(in, node);
        in->err = 0;
        break;
    case AST_GET:
    case AST_PUT:
        exec_get_put(in, node);
        in->err = 0;
        break;
    case AST_SEEK:
        exec_seek(in, node);
        break;
    case AST_SHOW:
        exec_show(in, node);
        break;
    case AST_BASE_INIT:
        break; /* the constructor made the base's part first (record_prologue) */
    case AST_REMAKE:
        exec_remake(in, node);
        break;
    default: /* LABEL, DATA, SUB, FUNCTION: nothing to do here */
        break;
    }
}

/**
 * Runs a statement that leaves its block: EXIT, CONTINUE, RETURN, GOTO,
 * END.
 *
 * @param in    the interpreter
 * @param node  the statement
 * @return      how it leaves
 */
static flow_t exec_jump(interp_t *in, const ast_node_t *node) {
    switch (node->kind) {
    case AST_EXIT:
        return node->op == TOK_FOR     ? FLOW_EXIT_FOR
               : node->op == TOK_DO    ? FLOW_EXIT_DO
               : node->op == TOK_WHILE ? FLOW_EXIT_WHILE
                                       : FLOW_RETURN;
    case AST_CONTINUE:
        return node->op == TOK_FOR  ? FLOW_CONTINUE_FOR
               : node->op == TOK_DO ? FLOW_CONTINUE_DO
                                    : FLOW_CONTINUE_WHILE;
    case AST_RETURN:
        if (node->a) {
            result_store(in, settle_start(in, node->a, eval(in, node->a)), node->line);
        }
        return FLOW_RETURN;
    case AST_GOTO:
        in->target = node->symbol->node;
        in->into   = (node->flags & AST_INTO) != 0;
        return FLOW_GOTO;
    default: /* END: its exit code is worked out, of no use here */
        if (node->a) {
            cell_t code = eval(in, node->a);
            cell_clear(in->heap, &code);
        }
        basic_longjmp(&in->end, 1);
    }
}

/**
 * Runs one statement, its temporaries not yet destroyed.
 *
 * @param in    the interpreter
 * @param node  the statement
 * @return      how it ended
 */
static flow_t run_statement(interp_t *in, const ast_node_t *node) {
    interp_poll(in, node->line);
    switch (node->kind) {
    case AST_IF:
        return exec_if(in, node);
    case AST_FOR:
        return exec_for(in, node);
    case AST_DO:
        return exec_do(in, node);
    case AST_WHILE:
        return exec_while(in, node);
    case AST_WITH:
        return exec_with(in, node);
    case AST_SCOPE:
        return exec_block(in, node->body);
    case AST_SELECT:
        return exec_select(in, node);
    case AST_ON:
        return exec_on(in, node);
    case AST_ERROR:
        exec_error(in, node);
        return FLOW_NEXT;
    case AST_EXIT:
    case AST_CONTINUE:
    case AST_RETURN:
    case AST_GOTO:
    case AST_END:
        return exec_jump(in, node);
    default:
        exec_simple(in, (ast_node_t *)node);
        return FLOW_NEXT;
    }
}

/**
 * Runs one statement, then destroys the temporaries made in it.
 *
 * @param in    the interpreter
 * @param node  the statement
 * @return      how it ended
 */
static flow_t exec_statement(interp_t *in, const ast_node_t *node) {
    uint32_t outer = in->line;
    uint32_t mark  = in->temporaries.count;
    in->line       = node->line;
    flow_t flow    = run_statement(in, node);
    temporaries_destroy(in, mark, node->line);
    in->line = outer;
    return flow;
}
