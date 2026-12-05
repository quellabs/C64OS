/*
 * Finding the OPERATOR an operation on records calls, for check_types
 * (docs/basic.md, "Operator overloading"). As FreeBASIC does, an operator
 * with a record among its operands calls the OPERATOR of its name that
 * fits them best (select_overload), if there is one: a + b becomes the
 * call +(a, b). An assignment to a record calls its TYPE's LET that fits
 * the value; a += b its TYPE's +=. The call takes the operation's node:
 * a NAME naming a FUNCTION for an operator, a CALL of a MEMBER for an
 * assignment, so the interpreter runs them as any other call.
 */
#include "basic/visitors/visitors.h"

/**
 * Chooses among the OPERATORs of a list that have a name the one that
 * fits arguments best.
 *
 * @param s     the analysis
 * @param list  the main program's symbols, or a TYPE's member procedures
 * @param name  the OPERATOR's name
 * @param args  the arguments, checked
 * @param line  the line, for errors
 * @return      the OPERATOR, or NULL if none fits; a binary one must
 *              take one operand at least with its type
 */
static symbol_t *choose(semantic_t *s, symbol_t *list, const char *name, ast_node_t *args,
                        uint32_t line) {
    overload_mode_t mode   = args && args->next ? OVERLOAD_BINARY : OVERLOAD_OPTIONAL;
    uint32_t        length = 0;
    while (name[length]) {
        length++;
    }
    for (const symbol_t *sym = list; sym; sym = sym->next) {
        if ((sym->flags & SYM_OPERATOR) && symbols_named(sym, name, length)) {
            return select_overload(s, list, sym, args, line, mode);
        }
    }
    return NULL;
}

/**
 * The OPERATOR, no TYPE's member, that an operator applied to operands
 * calls: of its name, fitting them.
 *
 * @param s     the analysis
 * @param op    the operator's token (TOK_PLUS, TOK_NOT, TOK_ABS)
 * @param args  the operands, as a list, checked
 * @param line  the line, for errors
 * @return      the OPERATOR, or NULL if none fits
 */
symbol_t *operator_global(semantic_t *s, token_type_t op, ast_node_t *args, uint32_t line) {
    return choose(s, s->symbols->main.symbols, token_name(op), args, line);
}

/**
 * The member OPERATOR of a TYPE that an assignment to one of its records
 * calls: LET for "=", the self version of a compound one's operator for
 * it ("+=" for +=), fitting the value.
 *
 * @param s     the analysis
 * @param type  the TYPE
 * @param op    the assignment's op: TOK_EQUAL, or a compound one's operator
 * @param args  the value, checked
 * @param line  the line, for errors
 * @return      the OPERATOR, or NULL if none fits
 */
symbol_t *operator_member(semantic_t *s, const symbol_t *type, token_type_t op, ast_node_t *args,
                          uint32_t line) {
    const char *name = op == TOK_EQUAL ? "LET" : token_self_name(op);
    return choose(s, type->methods, name, args, line);
}

/**
 * Makes an operation the call of the OPERATOR it calls: a NAME that names
 * it, with the operands as arguments. One declared and never defined
 * cannot be called (UNDEFINED REFERENCE).
 *
 * @param s     the analysis
 * @param node  the BINARY, UNARY or BUILTIN, which becomes the NAME
 * @param op    the OPERATOR
 * @param args  the operands, as a list
 */
void operator_call(semantic_t *s, ast_node_t *node, symbol_t *op, ast_node_t *args) {
    if (op->node->kind == AST_DECLARE) {
        semantic_raise(s, BASIC_ERR_UNDEFINED_REFERENCE, node->line);
    }
    node->kind   = AST_NAME;
    node->op     = TOK_NONE;
    node->flags  = AST_PARENS;
    node->text   = op->name;
    node->length = op->length;
    node->symbol = op;
    node->a      = args;
    node->b      = NULL;
}

/**
 * Makes an assignment to a record the call of its TYPE's member OPERATOR:
 * a CALL of a MEMBER that names it on the target, the value its argument.
 *
 * @param s     the analysis
 * @param node  the ASSIGN, which becomes the CALL
 * @param op    the OPERATOR
 */
void operator_assign(semantic_t *s, ast_node_t *node, symbol_t *op) {
    ast_node_t *member = ast_new(s->arena, AST_MEMBER, node->line);
    member->text       = op->name;
    member->length     = op->length;
    member->symbol     = op;
    member->b          = node->a;

    node->kind   = AST_CALL;
    node->op     = TOK_NONE;
    node->text   = op->name;
    node->length = op->length;
    node->a      = node->b;
    node->b      = member;
}
