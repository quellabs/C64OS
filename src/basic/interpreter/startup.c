/*
 * The SUBs that run before a program and after it (interpreter.h): those
 * written SUB name() CONSTRUCTOR [priority] and SUB name() DESTRUCTOR
 * [priority], in fbc's order.
 *
 * The constructors run once the namespaces' variables are made, before
 * the program's first statement: those with a priority from the lowest
 * up, then those without; of those with the same priority, or without,
 * the last written first. The destructors run in the opposite order once
 * the program ends, at its last statement, at END, or at an error: those
 * without a priority as written, then the others from the highest
 * priority down. A constructor that stops the program (END, or an error)
 * stops the rest, and no destructor runs; a destructor that does stops
 * the destructors after it.
 */
#include "basic/interpreter/runtime.h"

/* The search for the next SUB to run (pick). */
typedef struct {
    uint32_t          flag;  /* AST_STARTUP or AST_SHUTDOWN */
    bool              down;  /* the highest rank first */
    uint64_t          after; /* the rank of the one run last */
    uint32_t          index; /* how many SUBs of the flag came before, as written */
    const ast_node_t *best;  /* the one to run next, NULL for none yet */
    uint64_t          best_rank;
} pick_t;

/**
 * Where a constructor comes in the order they run, as a number: the lower
 * runs first. The priority counts first, none after the highest; then the
 * place it is written, the last first. The destructors run the other way.
 *
 * @param node   the SUB
 * @param index  how many SUBs of its kind are written before it
 * @return       its rank
 */
static uint64_t rank(const ast_node_t *node, uint32_t index) {
    uint64_t priority = node->whole ? (uint64_t)node->whole : 65536;
    return (priority << 32) | (UINT32_MAX - index);
}

/**
 * Looks through statements, and the namespaces among them, for the SUB of
 * the flag that runs next: past the one run last, the first of the rest.
 *
 * @param k     the search
 * @param list  the statements
 */
static void pick(pick_t *k, const ast_node_t *list) {
    for (const ast_node_t *node = list; node; node = node->next) {
        if (node->kind == AST_NAMESPACE) {
            pick(k, node->body);
            continue;
        }
        if (node->kind != AST_SUB || !(node->flags & k->flag)) {
            continue;
        }

        uint64_t r      = rank(node, k->index++);
        bool     beyond = k->down ? r < k->after : r > k->after;
        bool     better = !k->best || (k->down ? r > k->best_rank : r < k->best_rank);
        if (beyond && better) {
            k->best      = node;
            k->best_rank = r;
        }
    }
}

/**
 * Runs a program's SUBs of a flag, each once, in their order.
 *
 * @param in       the interpreter
 * @param program  the program's statements
 * @param flag     AST_STARTUP for the constructors, AST_SHUTDOWN for the
 *                 destructors
 */
static void run_all(interp_t *in, const ast_node_t *program, uint32_t flag) {
    bool     down  = flag == AST_SHUTDOWN;
    uint64_t after = down ? UINT64_MAX : 0;
    for (;;) {
        pick_t k = { .flag = flag, .down = down, .after = after };
        pick(&k, program);
        if (!k.best) {
            return;
        }
        cell_t result = call_procedure(in, k.best->symbol, NULL, NULL, k.best->line);
        cell_clear(in->heap, &result);
        after = k.best_rank;
    }
}

/**
 * Runs a program's constructors, before its first statement; its
 * destructors are then to run when it ends (interp_shutdown).
 *
 * @param in       the interpreter
 * @param program  the program's statements
 */
void interp_startup(interp_t *in, const ast_node_t *program) {
    in->shutdown = NULL;
    run_all(in, program, AST_STARTUP);
    in->shutdown = program;
}

/**
 * Runs the destructors of the program that ended, if they are still to
 * run: once, whether it ended at its last statement, at END or at an
 * error. END in one ends them all.
 *
 * @param in  the interpreter
 */
void interp_shutdown(interp_t *in) {
    const ast_node_t *program = in->shutdown;
    if (!program) {
        return;
    }
    in->shutdown = NULL;
    if (basic_setjmp(&in->end) != 0) {
        interp_recover(in);
        return;
    }
    run_all(in, program, AST_SHUTDOWN);
}
