/*
 * The interpreter (interpreter.h): running a program or a line, the
 * global cells, calls of SUBs and FUNCTIONs, and the keyboard.
 */
#include "basic/interpreter/runtime.h"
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
    in->countdown = POLL_EVERY;

    /* The palette as the kernel set it up, for PALETTE on its own. */
    for (uint32_t i = 0; i < 256; i++) {
        in->graphics.palette[i] = io->palette_get(io, i);
    }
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
 * Makes room for more global cells, keeping the ones there are. At
 * READY. every line may declare new variables.
 *
 * @param in     the interpreter
 * @param count  how many are needed
 */
static void reserve_globals(interp_t *in, uint32_t count) {
    if (count <= in->global_count) {
        return;
    }
    cell_t *cells = heap_alloc_zero(in->heap, count * sizeof(cell_t), 0);
    for (uint32_t i = 0; i < in->global_count; i++) {
        cells[i] = in->globals[i];
    }
    heap_free(in->heap, in->globals);
    in->globals      = cells;
    in->global_count = count;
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
 * @param globals  how many global cells it uses (symbols_t.globals)
 */
void interp_run(interp_t *in, ast_node_t *program, uint32_t globals) {
    reserve_globals(in, globals);
    in->frame    = NULL;
    in->depth    = 0;
    in->request  = REQUEST_NONE;
    in->shutdown = NULL;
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
 * Marks a cell's string or array as still in use, and recounts the
 * string's users.
 *
 * @param cell  the cell
 */
static void mark_cell(cell_t *cell) {
    if (cell->tag == CELL_STRING && cell->string) {
        basic_string_t *s = cell->string;
        s->refs           = heap_mark(s) ? s->refs + 1 : 1;
    } else if (cell->tag == CELL_ARRAY && cell->array) {
        heap_mark(cell->array);
        for (uint64_t i = 0; i < cell->array->count; i++) {
            mark_cell(&cell->array->cells[i]);
        }
    } else if (cell->tag == CELL_RECORD) {
        heap_mark(cell->record);
        for (uint32_t i = 0; i < cell->record->count; i++) {
            mark_cell(&cell->record->cells[i]);
        }
    }
}

/**
 * Marks a set of global cells, and what they hold, as still in use.
 *
 * @param cells  the cells, or NULL
 * @param count  how many
 */
static void mark_globals(cell_t *cells, uint32_t count) {
    if (!cells) {
        return;
    }
    heap_mark(cells);
    for (uint32_t i = 0; i < count; i++) {
        mark_cell(&cells[i]);
    }
}

/**
 * Marks the orphans references were moved to (references.c), and the
 * list of them, as still in use.
 *
 * @param list  the orphans
 */
static void mark_orphans(cell_list_t *list) {
    if (!list->cells) {
        return;
    }
    heap_mark(list->cells);
    for (uint32_t i = 0; i < list->count; i++) {
        heap_mark(list->cells[i]);
        mark_cell(list->cells[i]);
    }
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
    in->objects     = (cell_list_t){ 0 };
    in->temporaries = (cell_list_t){ 0 };
    in->statics     = (cell_list_t){ 0 };

    /* A reference in a global slot (a WITH's the error left too) goes if
     * what it refers to was in a call's frame; the orphans stay. */
    for (uint32_t i = 0; in->globals && i < in->global_count; i++) {
        if (in->globals[i].tag == CELL_REF && !references_alive(in, in->globals[i].ref)) {
            in->globals[i] = cell_number(0);
        }
    }
    mark_globals(in->globals, in->global_count);
    mark_globals(in->outer_globals, in->outer_count);
    mark_orphans(&in->orphans);
    mark_orphans(&in->outer_orphans);
    heap_sweep(in->heap);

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
        cell_clear(in->heap, &in->globals[i]);
    }
    orphans_free(in);
    heap_free(in->heap, in->globals);
    in->globals      = NULL;
    in->global_count = 0;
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
    in->outer_orphans = in->orphans;
    in->globals       = NULL;
    in->global_count  = 0;
    in->orphans       = (cell_list_t){ 0 };
    in->in_program    = true;
    in->key_count     = 0;
    in->err           = 0;
    in->erl           = 0;
    random_init(&in->random); /* as a FreeBASIC program starts */
    interp_close_files(in);
    width_forget(in);
}

/**
 * Cleans up after a program: its variables, files and the keys it left
 * (the one that ended a SLEEP) go, the prompt's variables come back, and
 * the screen goes back to text.
 *
 * @param in  the interpreter
 */
void interp_leave_program(interp_t *in) {
    interp_clear(in);
    in->globals       = in->outer_globals;
    in->global_count  = in->outer_count;
    in->orphans       = in->outer_orphans;
    in->outer_globals = NULL;
    in->outer_count   = 0;
    in->outer_orphans = (cell_list_t){ 0 };
    in->in_program    = false;
    in->key_count     = 0;
    interp_close_files(in);
    graphics_text(in);
    graphics_reset_palette(in);
}

/**
 * The cell a BYREF argument or a reference refers to: a variable, an
 * array element or a field of one of them.
 *
 * @param in   the interpreter
 * @param arg  the argument
 * @return     its cell, or NULL if it is some other expression, which is
 *             then passed by value
 */
cell_t *reference(interp_t *in, const ast_node_t *arg) {
    if (arg->kind == AST_MEMBER) {
        return symbols_is_place(arg) ? target_cell(in, arg) : NULL;
    }
    if (arg->kind != AST_NAME) {
        return NULL;
    }
    if (arg->symbol->kind == SYM_VARIABLE) {
        return variable_cell(in, arg->symbol);
    }
    if (arg->symbol->kind == SYM_ARRAY && arg->a) {
        return element_cell(in, arg);
    }
    return NULL;
}

/**
 * The cell a BYREF STRING parameter refers to when given a STRING * n or
 * ZSTRING * n, as fbc passes them (hCheckArgForStringParam): a STRING of
 * its own with the text up to the first NUL. A STRING * n gets it back
 * when the call ends (copy_back); what the procedure does to a ZSTRING *
 * n's is lost, as in fbc.
 *
 * @param in     the interpreter
 * @param f      the new frame
 * @param arg    the argument, a variable, element or field
 * @param place  its cell
 * @return       the cell to refer to
 */
static cell_t *copy_in(interp_t *in, frame_t *f, const ast_node_t *arg, cell_t *place) {
    copy_back_t *copy = heap_alloc(in->heap, sizeof(copy_back_t), arg->line);
    copy->box         = fixed_view(in, arg, cell_clone(in->heap, place, arg->line));
    copy->place       = place;
    copy->sym         = arg->symbol;
    copy->next        = f->copies;
    f->copies         = copy;
    return &copy->box;
}

/**
 * The cell a BYREF number parameter refers to when given a character of a
 * string, s[i]: a number of its own, of the parameter's type, put back in
 * the string when the call ends (copy_back), as fbc's reference to the
 * character changes it.
 *
 * @param in   the interpreter
 * @param f    the new frame
 * @param arg  the argument, an INDEX
 * @param sym  the parameter
 * @return     the cell to refer to
 */
static cell_t *char_copy_in(interp_t *in, frame_t *f, const ast_node_t *arg, const symbol_t *sym) {
    copy_back_t *copy = heap_alloc(in->heap, sizeof(copy_back_t), arg->line);
    *copy             = (copy_back_t){ .at = char_place(in, arg), .next = f->copies };
    copy->box         = numeric_value(char_read(in, &copy->at), sym->declared);
    f->copies         = copy;
    return &copy->box;
}

/**
 * Copies back what a call's procedure made of the STRING * n passed to it
 * BYREF (copy_in), fitted to them, and lets the copies go.
 *
 * @param in    the interpreter
 * @param f     the frame of the call that ended
 * @param line  the line of the call, for errors
 */
static void copy_back(interp_t *in, frame_t *f, uint32_t line) {
    while (f->copies) {
        copy_back_t *copy = f->copies;
        f->copies         = copy->next;
        if (!copy->sym) {
            char_write(in, &copy->at, copy->box);
        } else if (copy->sym->flags & SYM_ZSTRING) {
            cell_clear(in->heap, &copy->box);
        } else {
            store(in, copy->sym, copy->place, copy->box, line);
        }
        heap_free(in->heap, copy);
    }
}

/**
 * Fills in the parameters of a new frame from the arguments, worked out
 * while the caller's cells are still the ones seen, the last first, as
 * FreeBASIC does. A BYVAL record is destroyed when the call ends. For an
 * argument left out, or past the last given, the parameter's value is
 * worked out instead, as an argument would be (symbols_parameter_default).
 *
 * @param in      the interpreter
 * @param proc    the SUB or FUNCTION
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
    cell_t         *cell = &f->cells[sym->slot];

    /* Arrays, and variables passed BYREF, are referred to; a record
     * passed BYREF that is no variable's is a temporary, a STRING * n a
     * STRING of its own (copy_in). */
    cell_t *target = NULL;
    if (sym->kind == SYM_ARRAY) {
        target = array_cell(in, args);
    } else if ((sym->flags & SYM_BYREF) && args->kind == AST_INDEX) {
        target = char_copy_in(in, f, args, sym);
    } else if (sym->flags & SYM_BYREF) {
        target = reference(in, args);
        if (target && sym->type == TYPE_STRING && args->symbol->width) {
            target = copy_in(in, f, args, target);
        }
        if (!target && sym->record) {
            target = temporary(in, eval(in, args), args->line);
        }
    }
    if (target) {
        cell->tag = CELL_REF;
        cell->ref = target;
        return;
    }
    store(in, sym, cell, settle_start(in, args, eval(in, args)), args->line);
    objects_add(in, cell, sym, args->line);
}

/**
 * Gives back a frame's cells once its call is over; the references in it
 * (BYREF parameters, THIS) are not its own, but an orphan one refers to
 * goes if nothing else refers to it.
 *
 * @param in     the interpreter
 * @param cells  the cells
 * @param count  how many
 */
void frame_free(interp_t *in, cell_t *cells, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        if (cells[i].tag != CELL_REF) {
            cell_clear(in->heap, &cells[i]);
        } else if (in->orphans.count > 0) {
            orphans_release(in, cells[i].ref, cells);
        }
    }
    heap_free(in->heap, cells);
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
 * Calls a SUB or FUNCTION: a new frame for its own cells, the arguments
 * in its parameters, a FUNCTION's result made if it is a record, then the
 * body. A member procedure's first cell, THIS, refers to the record it is
 * called for.
 *
 * @param in    the interpreter
 * @param proc  its symbol
 * @param self  the record, for a member procedure; else NULL
 * @param args  the arguments
 * @param line  the line of the call, for errors
 * @return      a FUNCTION's result (a SUB's is 0), which the caller owns
 */
cell_t call_procedure(interp_t *in, const symbol_t *proc, cell_t *self, const ast_node_t *args,
                      uint32_t line) {
    if (in->depth >= CALL_DEPTH_MAX) {
        interp_raise(in, BASIC_ERR_OUT_OF_MEMORY, line);
    }
    catch_t  c;
    uint32_t mark = in->objects.count;
    frame_t  f    = {
        NULL, cell_number(0), proc, in->frame, &c, mark, { NULL, NULL },
              false, NULL
    };
    if (proc->frame > 0) {
        f.cells = heap_alloc_zero(in->heap, proc->frame * sizeof(cell_t), line);
    }
    if (self) {
        f.cells[0] = (cell_t){ .tag = CELL_REF, .ref = self }; /* THIS: resolve_symbols */
    }
    pass_arguments(in, proc, proc->node->a, 0, args, &f);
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

    frame_free(in, f.cells, proc->frame);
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
