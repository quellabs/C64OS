/*
 * The validate_jumps pass, as fbc checks a branch (ast-node-scope.bas,
 * hCheckBranch): a GOTO may go to any label of its procedure, also into a
 * block it is not in, which is then entered at the label (AST_INTO), but
 * not past the declaration of a local STRING, array or record with a
 * constructor whose scope the label is in: BRANCH CROSSING LOCAL ARRAY,
 * VAR-LEN STRING OR OBJECT DEFINITION. In the blocks around the label
 * below the innermost one around both, that is any such declaration
 * before the label; in that one, any between the GOTO and a label after
 * it. fbc reports the error at its procedure's END, for the main program
 * at the end of the source (semantic_defer). ON ERROR's and ON n's labels
 * (GOTOs marked TOK_ON) may go into blocks too, and are not checked.
 *
 * Every label stands directly in a list of statements. The walk notes the
 * blocks open around every GOTO and label; they are compared once it is
 * done. A procedure's are checked as resolve_symbols leaves it, so that
 * errors after its END give way (validate_procedure_jumps); the main
 * program's after that (validate_jumps).
 */
#include "basic/visitors/visitors.h"

#define AT_END UINT32_MAX /* the end of the source: after every line */

/* A block open around a statement: its statements, and the statement it
 * belongs to, which stands in the block around it. */
typedef struct open_block open_block_t;

struct open_block {
    const ast_node_t *owner; /* NULL for the program */
    const ast_node_t *list;
    open_block_t     *outer;
};

/* A GOTO or a label, with the blocks open around it. */
typedef struct place place_t;

struct place {
    ast_node_t         *node;
    const open_block_t *open;
    const ast_node_t   *procedure; /* its SUB or FUNCTION; NULL in the main program */
    place_t            *next;
};

typedef struct {
    ast_visitor_t     base;
    semantic_t       *s;
    open_block_t     *open;      /* the innermost block */
    const ast_node_t *procedure; /* the SUB or FUNCTION walked, or NULL */
    const ast_node_t *skipping;  /* a procedure the main program's walk passes */
    place_t          *labels;
    place_t          *gotos;
    place_t         **gotos_end; /* where the next GOTO goes, to keep them in order */
} jumps_t;

/**
 * Notes a GOTO or a label where the walk is.
 *
 * @param j     the pass
 * @param node  the GOTO or LABEL
 * @return      its place, not yet in a list
 */
static place_t *note(jumps_t *j, ast_node_t *node) {
    place_t *p   = ast_alloc(j->s->arena, sizeof(place_t), node->line);
    p->node      = node;
    p->open      = j->open;
    p->procedure = j->procedure;
    p->next      = NULL;
    return p;
}

/**
 * Notes the GOTOs and labels, but for those of procedures, which are
 * checked on their own.
 *
 * @param v     the pass
 * @param node  the node
 * @return      true: go on into its operands
 */
static bool enter(ast_visitor_t *v, ast_node_t *node) {
    jumps_t *j = (jumps_t *)v;
    if (node->kind == AST_SUB || node->kind == AST_FUNCTION) {
        j->skipping = node;
    } else if (j->skipping) {
        return true;
    } else if (node->kind == AST_LABEL) {
        place_t *p = note(j, node);
        p->next    = j->labels;
        j->labels  = p;
    } else if (node->kind == AST_GOTO && node->symbol) {
        /* A GOTO to no label has its error deferred (resolve_labels). */
        *j->gotos_end = note(j, node);
        j->gotos_end  = &(*j->gotos_end)->next;
    }
    return true;
}

/**
 * Notes the end of a procedure.
 *
 * @param v     the pass
 * @param node  the node
 */
static void leave(ast_visitor_t *v, const ast_node_t *node) {
    if (node->kind == AST_SUB || node->kind == AST_FUNCTION) {
        ((jumps_t *)v)->skipping = NULL;
    }
}

/**
 * Notes a block opening.
 *
 * @param v      the pass
 * @param owner  the statement the block belongs to
 * @param list   its statements
 */
static void enter_block(ast_visitor_t *v, const ast_node_t *owner, ast_node_t *list) {
    jumps_t      *j = (jumps_t *)v;
    open_block_t *b = ast_alloc(j->s->arena, sizeof(open_block_t), owner->line);
    b->owner        = owner;
    b->list         = list;
    b->outer        = j->open;
    j->open         = b;
}

/**
 * Notes a block closing.
 *
 * @param v      the pass
 * @param owner  the statement the block belongs to
 * @param list   its statements
 */
static void leave_block(ast_visitor_t *v, const ast_node_t *owner, ast_node_t *list) {
    (void)owner;
    (void)list;
    jumps_t *j = (jumps_t *)v;
    j->open    = j->open->outer;
}

/**
 * Whether a statement declares a variable fbc gives a constructor (its
 * VarHasCtor): a STRING, an array, or a record of a TYPE with a
 * constructor (semantic_constructed). A STATIC or SHARED one, made before
 * the program starts, a REDIM of an array declared before, and a
 * reference, which makes nothing, declare none such.
 *
 * @param node  the statement
 * @return      true if it does
 */
static bool declares_constructed(const ast_node_t *node) {
    bool declaration = node->kind == AST_DIM || node->kind == AST_VAR || node->kind == AST_REDIM;
    if (!declaration || (node->flags & (AST_STATIC | AST_SHARED))) {
        return false;
    }
    for (const ast_node_t *decl = node->a; decl; decl = decl->next) {
        const symbol_t *sym = decl->symbol;
        if (!sym || sym->node != decl || (decl->flags & AST_BYREF)) {
            continue;
        }
        if (sym->kind == SYM_ARRAY || sym->type == TYPE_STRING
            || (sym->type == TYPE_RECORD && sym->record && semantic_constructed(sym->record))) {
            return true;
        }
    }
    return false;
}

/**
 * Whether statements of a list declare one fbc gives a constructor.
 *
 * @param from  the first statement to look at
 * @param to    the statement to stop before, which follows from
 * @return      true if one does
 */
static bool crosses(const ast_node_t *from, const ast_node_t *to) {
    for (const ast_node_t *n = from; n && n != to; n = n->next) {
        if (declares_constructed(n)) {
            return true;
        }
    }
    return false;
}

/**
 * Whether a statement comes after another in their list.
 *
 * @param first  the one
 * @param then   the other
 * @return       true if then follows first
 */
static bool follows(const ast_node_t *first, const ast_node_t *then) {
    for (const ast_node_t *n = first->next; n; n = n->next) {
        if (n == then) {
            return true;
        }
    }
    return false;
}

/**
 * The statement of a block that holds a place: the place itself if it
 * stands in the block, else the owner of the block below on the way.
 *
 * @param p  the place
 * @param b  a block around it
 * @return   the statement
 */
static const ast_node_t *holder(const place_t *p, const open_block_t *b) {
    const ast_node_t *at = p->node;
    for (const open_block_t *o = p->open; o != b; o = o->outer) {
        at = o->owner;
    }
    return at;
}

/**
 * The innermost block open around two places.
 *
 * @param a  the one's innermost block
 * @param b  the other's
 * @return   the block; the program is around both
 */
static const open_block_t *common(const open_block_t *a, const open_block_t *b) {
    for (; a->outer; a = a->outer) {
        for (const open_block_t *o = b; o; o = o->outer) {
            if (o == a) {
                return a;
            }
        }
    }
    return a;
}

/**
 * Checks one GOTO against its label (see the top of the file), and marks
 * it AST_INTO if the label's block is not one around it.
 *
 * @param j  the pass
 * @param g  the GOTO's place
 * @param l  the label's place
 */
static void check_goto(jumps_t *j, const place_t *g, const place_t *l) {
    const open_block_t *c        = common(g->open, l->open);
    bool                crossing = false;
    for (const open_block_t *b = l->open; b != c; b = b->outer) {
        crossing = crossing || crosses(b->list, holder(l, b));
    }
    const ast_node_t *from = holder(g, c), *to = holder(l, c);
    crossing = crossing || (follows(from, to) && crosses(from->next, to));

    if (c != l->open) {
        g->node->flags |= AST_INTO;
    }
    if (crossing && g->node->op != TOK_ON) {
        uint32_t at = g->procedure ? (uint32_t)g->procedure->number : AT_END;
        semantic_defer(j->s, BASIC_ERR_BRANCH_CROSSING, g->node->line, at);
    }
}

/**
 * Walks a list of statements, then checks each GOTO of it against its
 * label, which resolve_labels found in its procedure.
 *
 * @param j     the pass, its block around the list open
 * @param list  the statements
 */
static void run(jumps_t *j, ast_node_t *list) {
    j->gotos_end = &j->gotos;
    ast_walk(&j->base, list);
    for (const place_t *g = j->gotos; g; g = g->next) {
        const place_t *l = j->labels;
        while (l && l->node != g->node->symbol->node) {
            l = l->next;
        }
        if (l) {
            check_goto(j, g, l);
        }
    }
}

/**
 * Checks the GOTOs of the main program.
 *
 * @param s        the analysis
 * @param program  the program's statements
 */
void validate_jumps(semantic_t *s, ast_node_t *program) {
    open_block_t main = { NULL, program, NULL };
    jumps_t      j    = {
        { enter, leave, enter_block, leave_block },
        s, &main, NULL, NULL, NULL, NULL, NULL
    };
    run(&j, program);
}

/**
 * Checks the GOTOs of a SUB or FUNCTION.
 *
 * @param s          the analysis
 * @param procedure  the SUB or FUNCTION, its names resolved
 */
void validate_procedure_jumps(semantic_t *s, ast_node_t *procedure) {
    open_block_t body = { procedure, procedure->body, NULL };
    jumps_t      j    = {
        { enter, leave, enter_block, leave_block },
        s, &body, procedure, NULL, NULL, NULL, NULL
    };
    run(&j, procedure->body);
}
