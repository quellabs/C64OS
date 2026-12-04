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
 * Takes memory from an arena. Nodes, symbols and scopes all come from
 * arenas like this, taken in order and freed all together.
 *
 * @param arena  the arena
 * @param size   how many bytes
 * @param line   the line being worked on, for the error
 * @return       the memory, at a multiple of 8 bytes; raises OUT OF MEMORY
 *               if the arena is full
 */
void *ast_alloc(ast_arena_t *arena, size_t size, uint32_t line) {
    size = (size + 7) & ~(size_t)7;
    if (arena->size - arena->used < size) {
        basic_raise(arena->errors, BASIC_ERR_OUT_OF_MEMORY, line);
    }
    void *memory = arena->base + arena->used;
    arena->used += size;
    return memory;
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
    ast_node_t *node = ast_alloc(arena, sizeof(ast_node_t), line);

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
    while (*list->tail) {
        list->tail = &(*list->tail)->next;
    }
}

/**
 * Counts the nodes of a list.
 *
 * @param list  the first node; NULL for an empty list
 * @return      how many there are
 */
uint32_t ast_list_count(const ast_node_t *list) {
    uint32_t count = 0;
    for (; list; list = list->next) {
        count++;
    }
    return count;
}
