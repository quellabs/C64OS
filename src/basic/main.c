/*
 * BASIC.PRG, for now: shows BASIC's parser and semantic analysis at work.
 * Each line typed is parsed and analyzed as a line at READY., and its
 * syntax tree printed (print_tree's form), or the error that stops it;
 * variables declared on one line are known on the next. An empty line
 * ends it. This is a stepping stone: the READY. loop takes its place once
 * the code generator and the virtual machine exist.
 */
#include "sdk/c64os.h"
#include "basic/parser.h"
#include "basic/semantic.h"
#include "basic/visitors/visitors.h"

#define LINE_MAX 256

static uint8_t     nodes[64 * 1024];   /* the syntax tree of one line */
static uint8_t     globals[64 * 1024]; /* the prompt's variables, kept between lines */
static char        tree[4096];         /* the tree as text */
static ast_arena_t global_arena;
static symbols_t   symbols;

/**
 * Parses and analyzes one line, and prints its tree or the error that
 * stops it. A line with an error declares nothing.
 *
 * @param line    the line
 * @param length  its length
 */
static void show_tree(const char *line, uint32_t length) {
    basic_error_t  errors = { .code = BASIC_OK };
    symbols_mark_t mark   = symbols_mark(&symbols);
    ast_arena_t    arena;
    parser_t       p;
    semantic_t     s;

    global_arena.errors = &errors;
    if (basic_setjmp(&errors.jump) != 0) {
        symbols_rollback(&symbols, mark);
        k_puts("?");
        k_puts(basic_error_message(errors.code));
        k_puts(" ERROR\n");
        return;
    }

    ast_arena_init(&arena, nodes, sizeof nodes, &errors);
    parser_init(&p, line, length, true, &arena, &errors);
    semantic_init(&s, &symbols, &arena, true, &errors);
    ast_node_t *program = parser_parse(&p);
    semantic_analyze(&s, program);
    print_tree(program, tree, sizeof tree);
    k_puts(tree);
    k_puts("\n");
}

/**
 * Reads lines and prints their trees until an empty line.
 *
 * @return  0
 */
int main(void) {
    char line[LINE_MAX];

    ast_arena_init(&global_arena, globals, sizeof globals, NULL);
    symbols_init(&symbols, &global_arena);
    k_puts("BASIC ANALYSIS TEST. TYPE A LINE; AN EMPTY LINE ENDS.\n");
    for (;;) {
        int length = k_readline(line, LINE_MAX);
        if (length <= 0) {
            return 0;
        }
        show_tree(line, (uint32_t)length);
    }
}
