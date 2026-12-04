/*
 * The syntax tree's arena and lists (ast.h).
 */
#include "basic/ast/ast.h"

/**
 * Sets up an arena in the given memory.
 *
 * @param arena   the arena
 * @param base    the memory nodes are taken from
 * @param size    how many bytes it has
 * @param errors  where OUT OF MEMORY is raised to
 */
void ast_arena_init(ast_arena_t *arena, void *base, size_t size, basic_error_t *errors) {
    arena->base   = base;
    arena->size   = size;
    arena->used   = 0;
    arena->errors = errors;
}

/**
 * Makes a node, all of its values zero or NULL apart from its kind and line.
 *
 * @param arena  where it is taken from
 * @param kind   what it is
 * @param line   the line it starts on
 * @return       the node; raises OUT OF MEMORY if the arena is full
 */
ast_node_t *ast_new(ast_arena_t *arena, ast_kind_t kind, uint32_t line) {
    /* Nodes are taken in order, each at a multiple of 8 bytes. */
    size_t size = (sizeof(ast_node_t) + 7) & ~(size_t)7;
    if (arena->size - arena->used < size) {
        basic_raise(arena->errors, BASIC_ERR_OUT_OF_MEMORY, line);
    }
    ast_node_t *node = (ast_node_t *)(arena->base + arena->used);
    arena->used += size;

    *node      = (ast_node_t){ 0 };
    node->kind = kind;
    node->line = line;
    return node;
}

/**
 * Starts an empty list.
 *
 * @param list  the list
 */
void ast_list_init(ast_list_t *list) {
    list->first = NULL;
    list->tail  = &list->first;
}

/**
 * Adds a node at the end of a list.
 *
 * @param list  the list
 * @param node  the node, which must not be in a list already
 */
void ast_list_add(ast_list_t *list, ast_node_t *node) {
    *list->tail = node;
    list->tail  = &node->next;
}
