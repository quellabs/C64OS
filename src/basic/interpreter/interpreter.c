/*
 * The interpreter (interpreter.h): running a program or a line, the
 * global variables, calls of SUBs and FUNCTIONs, and the keyboard.
 */
#include "basic/interpreter/runtime.h"
#include "lib/lib.h"
#include "shared/keys.h"

#define CALL_DEPTH_MAX 200 /* calls within calls; each takes C stack */
#define POLL_EVERY     256 /* statements between looks for STOP */

/**
 * Sets up an interpreter with no variables yet.
 *
 * @param in      the interpreter
 * @param heap    where strings, arrays and frames are taken from
 * @param io      the screen, keyboard, clock and memory
 * @param errors  where errors are raised to
 */
void interp_init(interp_t *in, heap_t *heap, basic_io_t *io, basic_error_t *errors) {
    *in        = (interp_t){ 0 };
    in->heap   = heap;
    in->io     = io;
    in->errors = errors;
    in->fg     = io->fg;
    in->bg     = io->bg;
    random_init(&in->random);
    in->countdown           = POLL_EVERY;
    in->graphics.draw_scale = 1;

    /* The palette as the kernel set it up, for PALETTE on its own. */
    for (uint32_t i = 0; i < 256; i++) {
        in->graphics.palette[i] = io->palette_get(io, i);
    }
    interp_silence(in);
}

/**
 * Raises an error found while running.
 *
 * @param in    the interpreter
 * @param code  what went wrong
 * @param line  the program line
 */
__attribute__((noreturn)) void interp_raise(interp_t *in, basic_error_code_t code, uint32_t line) {
    basic_raise(in->errors, code, line);
}

/**
 * Gives a global variable memory of its own, of zeros: one new at READY.,
 * or one a line declared again with a value of another size (what it held
 * is given up).
 *
 * @param in   the interpreter
 * @param sym  the variable, laid out
 */
static void make_global(interp_t *in, const symbol_t *sym) {
    global_t *g    = &in->globals[sym->slot];
    uint64_t  size = symbols_storage(sym);
    if (g->at && g->size == size) {
        g->sym = sym;
        return;
    }
    heap_free(in->heap, g->at);
    g->at   = heap_alloc_owned(in->heap, size ? size : 1, 0);
    g->sym  = sym;
    g->size = size;
}

/**
 * Makes room for more global variables, keeping the ones there are, and
 * gives the new ones memory. At READY. every line may declare new
 * variables.
 *
 * @param in       the interpreter
 * @param symbols  the main program's symbols: how many global slots, and
 *                 the variables with them
 */
static void reserve_globals(interp_t *in, const symbols_t *symbols) {
    uint32_t count = symbols->globals;
    if (count > in->global_count) {
        global_t *table = heap_alloc_zero(in->heap, count * sizeof(global_t), 0);
        for (uint32_t i = 0; i < in->global_count; i++) {
            table[i] = in->globals[i];
        }
        heap_free(in->heap, in->globals);
        in->globals      = table;
        in->global_count = count;
    }
    for (const symbol_t *v = symbols->slotted; v; v = v->slotted) {
        make_global(in, v);
    }
}

/**
 * Passes on an error that stopped a program to whoever runs it, once the
 * program's destructors (SUB name() DESTRUCTOR) have run, as fbc runs them
 * before it shows the error. One a destructor raises stands instead. STOP
 * (BREAK) stops the program without them.
 *
 * @param in     the interpreter
 * @param outer  where errors went before the program ran
 */
__attribute__((noreturn)) static void stopped(interp_t *in, const basic_jump_t *outer) {
    basic_error_t *e = in->errors;
    e->jump          = *outer;
    if (in->shutdown && e->code != BASIC_ERR_BREAK) {
        basic_error_code_t code   = e->code;
        uint32_t           line   = e->line;
        int32_t            number = e->number;
        interp_recover(in);
        interp_shutdown(in);
        e->code   = code;
        e->line   = line;
        e->number = number;
    }
    basic_longjmp(&e->jump, 1);
}

/**
 * Ends a program, or a line typed at READY, that ran to its end: a
 * program's variables are destroyed, those of a line live on; what files
 * have waiting goes to the drive now, failing being an error.
 *
 * @param in  the interpreter
 */
static void finish(interp_t *in) {
    if (in->in_program) {
        statics_destroy(in);
    } else {
        in->objects.count = 0;
    }
    lists_free(in);
    heap_free(in->heap, in->data);
    in->data       = NULL;
    in->data_count = 0;

    int64_t r = interp_flush_files(in);
    if (r < 0) {
        kernal_error(in, r, 0);
    }
}

/**
 * Runs a program, or a line typed at READY.
 *
 * @param in       the interpreter
 * @param program  its statements, checked by the semantic analysis
 * @param symbols  the main program's symbols, for its global variables
 */
void interp_run(interp_t *in, ast_node_t *program, const symbols_t *symbols) {
    reserve_globals(in, symbols);
    memory_tables(in, symbols);
    in->procedures = symbols->addressed;
    in->frame      = NULL;
    in->depth      = 0;
    in->request    = REQUEST_NONE;
    in->shutdown   = NULL;
    data_init(in, program);

    /* END may come from inside calls, leaving their frames behind; so may
     * an error. The destructors run after either. */
    basic_jump_t outer = in->errors->jump;
    if (basic_setjmp(&in->errors->jump) != 0) {
        stopped(in, &outer);
    }
    if (basic_setjmp(&in->end) != 0) {
        in->errors->jump = outer;
        interp_recover(in);
        interp_shutdown(in);
        return;
    }
    /* The static variables first, then the constructors (SUB name()
     * CONSTRUCTOR); the destructors after the last statement, before the
     * variables are destroyed. Its error handler (ON ERROR) goes with it. */
    interp_set_handler(in, (handler_t){ NULL, NULL });
    statics_define(in, program);
    interp_startup(in, program);
    interp_guard(in, &in->main_catch, program, in->in_program);
    interp_set_handler(in, (handler_t){ NULL, NULL });
    interp_shutdown(in);
    in->errors->jump = outer;
    finish(in);
}

/**
 * Marks a set of global variables, and what they hold, as still in use.
 *
 * @param heap     the heap
 * @param globals  the variables, or NULL
 * @param count    how many
 */
static void mark_globals(heap_t *heap, global_t *globals, uint32_t count) {
    if (!globals) {
        return;
    }
    heap_mark(globals);
    for (uint32_t i = 0; i < count; i++) {
        const global_t *g = &globals[i];
        if (!g->at) {
            continue;
        }
        heap_mark(g->at);
        if (!symbols_holds_address(g->sym)) {
            memory_mark(heap, g->at, g->sym, g->sym->kind == SYM_ARRAY);
        }
    }
}

/**
 * Frees what nothing uses any more: everything in the heap but what the
 * global variables hold (the program's and the prompt's) and the memory
 * the program took itself (ALLOCATE, NEW) and what that holds.
 *
 * @param in  the interpreter
 */
static void collect(interp_t *in) {
    mark_globals(in->heap, in->globals, in->global_count);
    mark_globals(in->heap, in->outer_globals, in->outer_count);
    heap_mark_kept(in->heap);
    heap_sweep(in->heap);
}

/**
 * Cleans up after an error or an END inside calls: keeps what the global
 * cells hold, and frees everything else in the heap (the frames of the
 * calls, the values being worked on, the list of DATA statements).
 *
 * @param in  the interpreter
 */
void interp_recover(interp_t *in) {
    interp_set_handler(in, (handler_t){ NULL, NULL });
    in->frame      = NULL;
    in->depth      = 0;
    in->data       = NULL;
    in->data_count = 0;

    /* Nothing more is destroyed: the lists go with the rest. */
    in->objects     = (place_list_t){ 0 };
    in->temporaries = (cell_list_t){ 0 };
    in->statics     = (place_list_t){ 0 };

    /* A reference or WITH in a global slot may hold the address of what
     * was in a call's frame: it is forgotten. */
    for (uint32_t i = 0; in->globals && i < in->global_count; i++) {
        global_t *g = &in->globals[i];
        if (g->at && symbols_holds_address(g->sym)) {
            memset(g->at, 0, g->size);
        }
    }
    collect(in);

    /* A directory or file DIR or TYPE was reading when stopped. */
    if (in->work_handle > 0) {
        in->io->close(in->io, in->work_handle);
        in->work_handle = 0;
    }

    /* What files have waiting is written; one error is told already. */
    (void)interp_flush_files(in);
}

/**
 * Forgets all global variables (CLR, NEW).
 *
 * @param in  the interpreter
 */
void interp_clear(interp_t *in) {
    for (uint32_t i = 0; i < in->global_count; i++) {
        global_t *g = &in->globals[i];
        if (g->at && !symbols_holds_address(g->sym)) {
            memory_release(in->heap, g->at, g->sym, g->sym->kind == SYM_ARRAY);
        }
        heap_free(in->heap, g->at);
    }
    heap_free(in->heap, in->globals);
    in->globals      = NULL;
    in->global_count = 0;
    heap_free_kept(in->heap, allocate_taker(in));
    interp_forget_names(in);
    width_forget(in);
}

/**
 * Sets up for a program run from READY.: global cells of its own, with
 * the prompt's put aside, no files open and no keys waiting.
 *
 * @param in  the interpreter
 */
void interp_enter_program(interp_t *in) {
    in->outer_globals = in->globals;
    in->outer_count   = in->global_count;
    in->globals       = NULL;
    in->global_count  = 0;
    in->in_program    = true;
    in->key_count     = 0;
    in->err           = 0;
    in->erl           = 0;
    random_init(&in->random); /* as a FreeBASIC program starts */
    in->graphics.draw_scale = 1;
    in->graphics.draw_angle = 0;
    view_print_reset(in);
    interp_close_files(in);
    width_forget(in);
}

/**
 * Cleans up after a program: its variables, files and the keys it left
 * (the one that ended a SLEEP) go, the prompt's variables come back, the
 * mouse pointer goes, and the screen goes back to text.
 *
 * @param in  the interpreter
 */
void interp_leave_program(interp_t *in) {
    interp_clear(in);
    in->globals       = in->outer_globals;
    in->global_count  = in->outer_count;
    in->outer_globals = NULL;
    in->outer_count   = 0;
    in->in_program    = false;
    in->key_count     = 0;
    interp_close_files(in);
    view_print_reset(in);
    graphics_text(in);
    graphics_reset_palette(in);
    in->io->mouse_end(in->io);

    /* The text of strings in what it took itself (ALLOCATE, NEW) is not
     * freed with it: it goes now. */
    collect(in);
}

/**
 * The place a BYREF argument or a reference refers to: a variable, an
 * array element or a field of one of them.
 *
 * @param in     the interpreter
 * @param arg    the argument
 * @param place  gets the place
 * @return       true if it is one; false for some other expression, which
 *               is then passed by value
 */
bool reference(interp_t *in, const ast_node_t *arg, place_t *place) {
    if (arg->kind == AST_MEMBER) {
        if (!symbols_is_place(arg)) {
            return false;
        }
        *place = target_place(in, arg);
        return true;
    }
    if (arg->kind != AST_NAME) {
        return false;
    }
    if (arg->symbol->kind == SYM_VARIABLE) {
        *place = variable_place(in, arg->symbol);
        return true;
    }
    if (arg->symbol->kind == SYM_ARRAY && arg->a) {
        *place = element_place(in, arg);
        return true;
    }
    return false;
}

/**
 * Notes a copy a call's parameter refers to, to put back or let go when
 * the call ends (copy_back): a box of zeros of the parameter's type.
 *
 * @param in     the interpreter
 * @param f      the new frame
 * @param kind   what it is a copy of
 * @param param  the parameter
 * @param size   the box's bytes
 * @param line   the program line, for OUT OF MEMORY
 * @return       the note, its box made
 */
static copy_back_t *copy_note(interp_t *in, frame_t *f, copy_kind_t kind, const symbol_t *param,
                              uint64_t size, uint32_t line) {
    copy_back_t *copy = heap_alloc_zero(in->heap, sizeof(copy_back_t), line);
    copy->kind        = kind;
    copy->param       = param;
    copy->box         = heap_alloc_owned(in->heap, size, line);
    copy->next        = f->copies;
    f->copies         = copy;
    return copy;
}

/**
 * What a BYREF STRING parameter refers to when given a STRING * n or
 * ZSTRING * n, as fbc passes them (hCheckArgForStringParam): a STRING of
 * its own with the text up to the first NUL. A STRING * n gets it back
 * when the call ends (copy_back); what the procedure does to a ZSTRING *
 * n's is lost, as in fbc.
 *
 * @param in     the interpreter
 * @param f      the new frame
 * @param arg    the argument, a variable, element or field
 * @param param  the parameter
 * @param place  the argument's place
 * @return       the address to refer to
 */
static uint8_t *copy_in(interp_t *in, frame_t *f, const ast_node_t *arg, const symbol_t *param,
                        place_t place) {
    copy_back_t *copy = copy_note(in, f, COPY_STRING, param, sizeof(fb_string_t), arg->line);
    copy->place       = place;
    place_write(in, place_at(copy->box, param), read_place(in, arg, place), arg->line);
    return copy->box;
}

/**
 * What a BYREF number parameter refers to when given a character of a
 * string, s[i]: a number of its own, of the parameter's type, put back in
 * the string when the call ends (copy_back), as fbc's reference to the
 * character changes it.
 *
 * @param in     the interpreter
 * @param f      the new frame
 * @param arg    the argument, an INDEX
 * @param param  the parameter
 * @return       the address to refer to
 */
static uint8_t *char_copy_in(interp_t *in, frame_t *f, const ast_node_t *arg,
                             const symbol_t *param) {
    copy_back_t *copy = copy_note(in, f, COPY_CHARACTER, param, 8, arg->line);
    copy->at          = char_place(in, arg);
    place_write(in, place_at(copy->box, param), char_read(in, &copy->at), arg->line);
    return copy->box;
}

/**
 * What an array parameter refers to when given a fixed array field, whose
 * elements are in its record: a descriptor of them, as fbc makes one.
 *
 * @param in     the interpreter
 * @param f      the new frame
 * @param whole  the field's place
 * @param line   the program line, for OUT OF MEMORY
 * @return       the address to refer to
 */
static uint8_t *view_in(interp_t *in, frame_t *f, place_t whole, uint32_t line) {
    copy_back_t *copy = copy_note(in, f, COPY_ARRAY, whole.sym, ARRAY_VIEW_ROOM, line);
    array_view(in->heap, whole, (fb_array_t *)copy->box);
    return copy->box;
}

/**
 * Copies back what a call's procedure made of the STRING * n and
 * characters passed to it BYREF (copy_in, char_copy_in), fitted to them,
 * and lets the copies go.
 *
 * @param in    the interpreter
 * @param f     the frame of the call that ended
 * @param line  the line of the call, for errors
 */
static void copy_back(interp_t *in, frame_t *f, uint32_t line) {
    while (f->copies) {
        copy_back_t *copy = f->copies;
        place_t      box  = place_at(copy->box, copy->param);
        f->copies         = copy->next;
        if (copy->kind == COPY_CHARACTER) {
            char_write(in, &copy->at, place_read(in, box, line));
        } else if (copy->kind == COPY_STRING && !(copy->place.sym->flags & SYM_ZSTRING)) {
            place_write(in, copy->place, place_read(in, box, line), line);
        }
        if (copy->kind == COPY_STRING || copy->kind == COPY_VALUE) {
            memory_release(in->heap, copy->box, copy->param, false);
        }
        heap_free(in->heap, copy->box);
        heap_free(in->heap, copy);
    }
}

/**
 * What a BYREF parameter refers to when given a value that is no place's
 * (n + 1): a place of its own, given back when the call ends.
 *
 * @param in     the interpreter
 * @param f      the new frame
 * @param arg    the argument
 * @param param  the parameter
 * @return       the address to refer to
 */
static uint8_t *value_in(interp_t *in, frame_t *f, const ast_node_t *arg, const symbol_t *param) {
    copy_back_t *copy = copy_note(in, f, COPY_VALUE, param, param->size, arg->line);
    place_write(in, place_at(copy->box, param), eval(in, arg), arg->line);
    return copy->box;
}

/**
 * The address a parameter that holds one is given (symbols_holds_address):
 * of the array or the place an argument names; of a copy for a STRING *
 * n, a character or a fixed array field (copy_in); of a temporary for a
 * record passed BYREF that is no variable's, of a place of its own for
 * any other value (value_in).
 *
 * @param in    the interpreter
 * @param sym   the parameter
 * @param args  the argument
 * @param f     the new frame
 * @return      the address
 */
static uint8_t *passed_address(interp_t *in, const symbol_t *sym, const ast_node_t *args,
                               frame_t *f) {
    place_t target;
    if (sym->kind == SYM_ARRAY) {
        target = array_place(in, args);
        return target.sym->bounds ? view_in(in, f, target, args->line) : target.at;
    }
    if (args->kind == AST_INDEX) {
        return char_copy_in(in, f, args, sym);
    }
    if (reference(in, args, &target)) {
        bool fixed = sym->type == TYPE_STRING && args->symbol->width;
        return fixed ? copy_in(in, f, args, sym, target) : target.at;
    }
    if (sym->record) {
        return temporary(in, eval(in, args), args->line)->record->bytes;
    }
    return value_in(in, f, args, sym);
}

/**
 * Fills in the parameters of a new frame from the arguments, worked out
 * while the caller's variables are still the ones seen, the last first,
 * as FreeBASIC does. A BYVAL record is destroyed when the call ends. For
 * an argument left out, or past the last given, the parameter's value is
 * worked out instead, as an argument would be (symbols_parameter_default).
 *
 * @param in      the interpreter
 * @param proc    the SUB or FUNCTION, or the procedure type it is called
 *                as: whose parameters' values are passed
 * @param params  its parameters (DECLs) from the one at index on
 * @param index   the first one's place, from 0
 * @param given   the arguments for them, OMITTED for those left out; may
 *                end early
 * @param f       the new frame
 */
static void pass_arguments(interp_t *in, const symbol_t *proc, const ast_node_t *params,
                           uint32_t index, const ast_node_t *given, frame_t *f) {
    if (!params) {
        return;
    }
    pass_arguments(in, proc, params->next, index + 1, given ? given->next : NULL, f);
    const ast_node_t *args =
        given && given->kind != AST_OMITTED ? given : symbols_parameter_default(proc, index);
    const symbol_t *sym  = params->symbol;
    uint8_t        *slot = f->bytes + sym->offset;

    /* Arrays, and what is passed BYREF, are referred to. */
    if (symbols_holds_address(sym)) {
        const uint8_t *target = passed_address(in, sym, args, f);
        address_write(slot, target);
        return;
    }
    place_t p = place_at(slot, sym);
    place_write(in, p, settle_start(in, args, eval(in, args)), args->line);
    objects_add(in, p, args->line);
}

/**
 * Gives back a frame's memory once its call is over, with what its
 * variables hold; the addresses in it (BYREF parameters, THIS) are not
 * its own.
 *
 * @param in  the interpreter
 * @param f   the frame
 */
void frame_free(interp_t *in, frame_t *f) {
    for (const symbol_t *v = f->procedure->locals; v && f->bytes; v = v->slotted) {
        if (!symbols_holds_address(v)) {
            memory_release(in->heap, f->bytes + v->offset, v, v->kind == SYM_ARRAY);
        }
    }
    heap_free(in->heap, f->bytes);
    f->bytes = NULL;
}

/**
 * Puts a value into the result of the FUNCTION being run (FUNCTION =
 * value, RETURN value): converted to its type, a record filled in place.
 *
 * @param in     the interpreter
 * @param value  the value, which the result takes over
 * @param line   the program line, for errors
 */
void result_store(interp_t *in, cell_t value, uint32_t line) {
    const symbol_t *proc   = in->frame->procedure;
    cell_t         *result = &in->frame->result;
    if (proc->type == TYPE_RECORD) {
        place_write(in, place_at(result->record->bytes, proc->record), value, line);
        return;
    }
    if (proc->type == TYPE_DOUBLE) {
        value = numeric_value(value, proc->declared == TOK_NONE ? TOK_DOUBLE : proc->declared);
    }
    cell_move(in->heap, result, value);
}

/**
 * Makes a FUNCTION's record result before its body runs. One that
 * FUNCTION = value sets is made whole, constructor and all; one that only
 * RETURN sets gets its fields, as RETURN makes the record itself.
 *
 * @param in    the interpreter
 * @param proc  the FUNCTION
 * @param line  the line of the call, for errors
 * @return      the result
 */
static cell_t new_result(interp_t *in, const symbol_t *proc, uint32_t line) {
    if (proc->flags & SYM_RESULT_SET) {
        return record_make(in, proc->record, line);
    }
    return record_fields(in, proc->record, line);
}

/**
 * Calls a SUB or FUNCTION (call_typed), the values of its own parameters
 * passed for arguments left out.
 *
 * @param in    the interpreter
 * @param proc  its symbol
 * @param self  the record, for a member procedure; else NULL
 * @param args  the arguments
 * @param line  the line of the call, for errors
 * @return      a FUNCTION's result (a SUB's is 0), which the caller owns
 */
cell_t call_procedure(interp_t *in, const symbol_t *proc, uint8_t *self, const ast_node_t *args,
                      uint32_t line) {
    return call_typed(in, proc, proc, self, args, line);
}

/**
 * Calls a SUB or FUNCTION: a new frame for its own variables, the
 * arguments in its parameters, a FUNCTION's result made if it is a
 * record, then the body. A member procedure's first slot, THIS, holds the
 * address of the record it is called for. An argument left out passes
 * the value the type called by gives its parameter: the procedure's own,
 * or a procedure pointer's type's, as in fbc.
 *
 * @param in    the interpreter
 * @param proc  its symbol
 * @param type  the procedure, or the procedure type it is called as
 * @param self  the record, for a member procedure; else NULL
 * @param args  the arguments
 * @param line  the line of the call, for errors
 * @return      a FUNCTION's result (a SUB's is 0), which the caller owns
 */
cell_t call_typed(interp_t *in, const symbol_t *proc, const symbol_t *type, uint8_t *self,
                  const ast_node_t *args, uint32_t line) {
    if (in->depth >= CALL_DEPTH_MAX) {
        interp_raise(in, BASIC_ERR_OUT_OF_MEMORY, line);
    }
    catch_t  c;
    uint32_t mark = in->objects.count;
    frame_t  f    = {
        NULL, cell_number(0), proc, in->frame, &c, mark, { NULL, NULL },
              false, NULL
    };
    f.bytes = heap_alloc_owned(in->heap, proc->size ? proc->size : 1, line);
    if (self) {
        address_write(f.bytes, self); /* THIS: the first slot (resolve_symbols) */
    }
    /* Through a pointer, a member procedure's parameters follow THIS's. */
    bool pointed = type != proc && symbols_is_method(proc) && !(proc->flags & SYM_STATIC_MEMBER);
    pass_arguments(in, type, proc->node->a, pointed ? 1 : 0, args, &f);
    if (proc->type == TYPE_RECORD) {
        f.result = new_result(in, proc, line);
    }

    in->frame = &f;
    in->depth++;
    if (proc->flags & SYM_CONSTRUCTOR) {
        record_prologue(in, self, proc, line);
    }
    interp_guard(in, &c, proc->node->body, true);
    objects_destroy(in, mark);
    interp_leave_handler(in, &f);
    in->frame = f.caller;
    in->depth--;

    frame_free(in, &f);
    copy_back(in, &f, line);
    return f.result;
}

/**
 * Takes a key read from the keyboard: STOP (CTRL+ESC) stops the program,
 * others wait in the queue for INKEY.
 *
 * @param in    the interpreter
 * @param key   the key, or KEY_NONE
 * @param line  the program line, for BREAK
 */
static void take_key(interp_t *in, int key, uint32_t line) {
    if (key == KEY_STOP) {
        in->key_count = 0;
        interp_raise(in, BASIC_ERR_BREAK, line);
    }
    if (key != KEY_NONE && in->key_count < KEY_QUEUE) {
        in->keys[in->key_count++] = key;
    }
}

/**
 * Looks for STOP now and then, as statements run.
 *
 * @param in    the interpreter
 * @param line  the statement's line, for BREAK
 */
void interp_poll(interp_t *in, uint32_t line) {
    if (--in->countdown > 0) {
        return;
    }
    in->countdown = POLL_EVERY;
    take_key(in, in->io->try_key(in->io), line);
}

/**
 * Looks for STOP at once, as a listing prints each line.
 *
 * @param in    the interpreter
 * @param line  the statement's line, for BREAK
 */
void interp_check_break(interp_t *in, uint32_t line) {
    take_key(in, in->io->try_key(in->io), line);
}

/**
 * The next key: one in the queue, or from the keyboard.
 *
 * @param in    the interpreter
 * @param wait  whether to wait for one
 * @param line  the program line, for BREAK
 * @return      the key, or KEY_NONE if not waiting and none was pressed
 */
int interp_key(interp_t *in, bool wait, uint32_t line) {
    if (in->key_count == 0) {
        take_key(in, wait ? in->io->get_key(in->io) : in->io->try_key(in->io), line);
    }
    if (in->key_count == 0) {
        return KEY_NONE;
    }

    int key = in->keys[0];
    in->key_count--;
    for (uint32_t i = 0; i < in->key_count; i++) {
        in->keys[i] = in->keys[i + 1];
    }
    return key;
}

/**
 * Waits a while, or until a key is pressed (SLEEP). The key stays for
 * INKEY, as in FreeBASIC.
 *
 * @param in    the interpreter
 * @param ms    how many milliseconds; below 0: until a key
 * @param line  the program line, for BREAK
 */
void interp_sleep(interp_t *in, int64_t ms, uint32_t line) {
    if (in->io->waiting) {
        in->io->waiting(in->io);
    }
    uint64_t start = in->io->ticks(in->io);
    uint64_t wait  = (uint64_t)(ms < 0 ? 0 : ms) * 60 / 1000;
    while (in->key_count == 0) {
        if (ms >= 0 && in->io->ticks(in->io) - start >= wait) {
            return;
        }
        take_key(in, in->io->try_key(in->io), line);
    }
}

/**
 * Waits a while, whatever keys are pressed but STOP.
 *
 * @param in     the interpreter
 * @param ticks  how long, in timer ticks
 * @param line   the program line, for BREAK
 */
void interp_wait(interp_t *in, uint64_t ticks, uint32_t line) {
    if (in->io->waiting) {
        in->io->waiting(in->io);
    }
    uint64_t start = in->io->ticks(in->io);
    while (in->io->ticks(in->io) - start < ticks) {
        take_key(in, in->io->try_key(in->io), line);
    }
}

/**
 * An argument of a built-in function or command statement.
 *
 * @param node  the BUILTIN or COMMAND
 * @param i     which one, from 0
 * @return      the argument, or NULL if there are fewer or it was left
 *              out (COLOR , 2)
 */
const ast_node_t *argument(const ast_node_t *node, uint32_t i) {
    const ast_node_t *a = node->a;
    while (a && i--) {
        a = a->next;
    }
    return a && a->kind != AST_OMITTED ? a : NULL;
}

/**
 * An argument that must be there (the semantic analysis made sure).
 *
 * @param in    the interpreter
 * @param node  the BUILTIN or COMMAND
 * @param i     which one, from 0
 * @return      the argument; raises SYNTAX if it is missing
 */
const ast_node_t *required(interp_t *in, const ast_node_t *node, uint32_t i) {
    const ast_node_t *a = argument(node, i);
    if (!a) {
        interp_raise(in, BASIC_ERR_SYNTAX, node->line);
    }
    return a;
}
