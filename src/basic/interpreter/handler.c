/*
 * Error handling as FreeBASIC has it (rtlib error.c): ON ERROR GOTO label
 * makes label the handler, which an error then jumps to, from wherever it
 * happens, ON ERROR GOTO 0 takes it away, ERROR n raises error n, ERR and
 * ERL give the error's number and line. A handler stays the handler while
 * it runs: an error in it jumps to it again. Without a handler an error
 * ends the program. ON LOCAL ERROR GOTO is a procedure's own: the handler
 * before it comes back when the procedure returns.
 *
 * The jump goes to the call that set the handler (its catch_t): the calls
 * the error leaves on the way are given up, their variables freed and
 * their objects forgotten, with no destructor run, as fbc's jump does;
 * then the call's statements are entered at the label, as a GOTO into a
 * block enters them (interp_t.entering). Every error the program can
 * cause goes to the handler, as with fbc's -e and -exx, but STOP.
 */
#include "basic/interpreter/number.h"
#include "basic/interpreter/runtime.h"

/**
 * A number as FreeBASIC puts it into ERR, a 32-bit integer: rounded, half
 * to even, and the lowest one when it does not fit (the FPU's "integer
 * indefinite").
 *
 * @param x  the number
 * @return   the integer
 */
static int32_t to_err(double x) {
    double r = number_round(x);
    if (!(r >= -2147483648.0 && r <= 2147483647.0)) {
        return INT32_MIN;
    }
    return (int32_t)r;
}

/**
 * Gives up the calls an error leaves on its way to the handler's catch:
 * their variables are freed and their objects forgotten, with no
 * destructor run, and the temporaries of the statements it stops are let
 * go. It runs before the jump, while the calls' frames are still there.
 *
 * @param in  the interpreter
 * @param c   the catch the error goes to
 */
static void unwind(interp_t *in, const catch_t *c) {
    uint32_t objects = in->objects.count;
    for (frame_t *f = in->frame; f && f != c->frame; f = f->caller) {
        objects = f->objects;
        frame_free(in, f->cells, f->procedure->frame);
        cell_clear(in->heap, &f->result);
    }
    in->objects.count = objects;

    while (in->temporaries.count > c->temporaries) {
        cell_t *box = in->temporaries.cells[--in->temporaries.count];
        cell_clear(in->heap, box);
        heap_free(in->heap, box);
    }
    in->frame = c->frame;
    in->depth = c->depth;
}

/**
 * Raises an error by its number: to the handler, if there is one, else
 * ending the program with the error of that number.
 *
 * @param in      the interpreter
 * @param number  the error's number, as ERR gives it
 * @param line    the program line
 */
__attribute__((noreturn)) void interp_throw(interp_t *in, int32_t number, uint32_t line) {
    catch_t *c = in->handler.catch;
    if (in->handler.label && c) {
        in->err    = number;
        in->erl    = BASIC_LINE_NUMBER(line);
        in->target = in->handler.label;
        in->into   = true;
        unwind(in, c);
        basic_longjmp(&c->jump, 1);
    }
    in->errors->number = number;
    basic_raise(in->errors, basic_error_code(number), line);
}

/**
 * Hands an error basic_raise is raising to the handler (basic_error_t's
 * trap), but STOP, which always stops the program.
 *
 * @param owner  the interpreter
 * @param code   the error
 * @param line   the program line
 */
static void trap(void *owner, basic_error_code_t code, uint32_t line) {
    interp_t *in = owner;
    if (code != BASIC_ERR_BREAK && in->handler.label) {
        interp_throw(in, (int32_t)basic_error_number(code), line);
    }
}

/**
 * Makes a handler the handler; basic_raise hands errors to it while there
 * is one.
 *
 * @param in  the interpreter
 * @param h   the handler; its label NULL for none
 */
void interp_set_handler(interp_t *in, handler_t h) {
    in->handler            = h;
    in->errors->trap       = h.label ? trap : NULL;
    in->errors->trap_owner = in;
}

/**
 * Runs a call's statements, or the main program's, where its handler
 * takes errors: each one taken comes back here, and the statements are
 * entered at the handler's label.
 *
 * @param in     the interpreter
 * @param c      the call's catch, filled in here
 * @param body   the statements
 * @param block  true to run them as a block (exec_block)
 * @return       how they ended
 */
flow_t interp_guard(interp_t *in, catch_t *c, const ast_node_t *body, bool block) {
    c->frame       = in->frame;
    c->depth       = in->depth;
    c->temporaries = in->temporaries.count;
    if (basic_setjmp(&c->jump) != 0) {
        in->entering = true;
    }
    return block ? exec_block(in, body) : exec_statements(in, body);
}

/**
 * Ends a call's part in error handling as it returns: the handler before
 * its ON LOCAL ERROR comes back; one its ON ERROR set, whose label is in
 * the call, is no more (fbc's would jump into a call that has ended).
 *
 * @param in  the interpreter
 * @param f   the call
 */
void interp_leave_handler(interp_t *in, const frame_t *f) {
    if (f->local) {
        interp_set_handler(in, f->saved);
    } else if (in->handler.catch == f->catch) {
        interp_set_handler(in, (handler_t){ NULL, NULL });
    }
}

/**
 * Runs ON ERROR GOTO: the handler for errors from now on. ON LOCAL ERROR
 * keeps the one before it, the first time in a call, for when the call
 * returns.
 *
 * @param in    the interpreter
 * @param node  the ON
 */
static void on_error(interp_t *in, const ast_node_t *node) {
    frame_t  *f = in->frame;
    handler_t h = { node->b ? node->b->symbol->node : NULL, f ? f->catch : &in->main_catch };
    if ((node->flags & AST_LOCAL) && f && !f->local) {
        f->saved = in->handler;
        f->local = true;
    }
    interp_set_handler(in, h);
}

/**
 * Runs ON ERROR GOTO, or ON n GOTO: to the n-th label, n rounded as fbc
 * makes it a whole number; for none (n below 1 or past the last) on with
 * the next statement.
 *
 * @param in    the interpreter
 * @param node  the ON
 * @return      how it ended: GOTO, or on with the next
 */
flow_t exec_on(interp_t *in, const ast_node_t *node) {
    if (!node->a) {
        on_error(in, node);
        return FLOW_NEXT;
    }
    double n = number_round(eval_number(in, node->a));
    double i = 1;
    for (const ast_node_t *g = node->b; g; g = g->next, i++) {
        if (i == n) {
            in->target = g->symbol->node;
            in->into   = (g->flags & AST_INTO) != 0;
            return FLOW_GOTO;
        }
    }
    return FLOW_NEXT;
}

/**
 * Runs ERROR n, which raises error n, or ERR = n, which sets ERR.
 *
 * @param in    the interpreter
 * @param node  the ERROR
 */
void exec_error(interp_t *in, const ast_node_t *node) {
    int32_t n = to_err(eval_number(in, node->a));
    if (node->op == TOK_ERR) {
        in->err = n;
        return;
    }
    interp_throw(in, n, node->line);
}
