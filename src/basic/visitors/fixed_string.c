/*
 * Fixed-length strings, for check_types (docs/basic.md, "Fixed-length
 * strings"): STRING * n holds n characters, ZSTRING * n holds n - 1 and
 * the NUL that ends them, as in FreeBASIC.
 *
 * The length is a constant (EXPECTED CONSTANT else), 1 or more (SYNTAX
 * else); a symbol declared so gets it as its width, which the interpreter
 * fits every value stored in it to. A STRING * n is read up to its first
 * NUL, as fbc's string operators read it, except where fbc hands it to a
 * run-time function whole, n characters and the NULs that pad them: the
 * string functions, PRINT and WRITE (AST_FULL marks those).
 */
#include "basic/interpreter/number.h"
#include "basic/visitors/visitors.h"

/**
 * The length of a type, worked out: the n of STRING * n or ZSTRING * n.
 *
 * @param s      the analysis
 * @param typed  the DECL or CONVERT with the type, resolved
 * @return       n, or 0 for any other type
 */
uint32_t fixed_length(semantic_t *s, const ast_node_t *typed) {
    double length;
    if (typed->op != TOK_STRING || !typed->c) {
        return 0;
    }
    if (!semantic_fold(typed->c, &length)) {
        semantic_raise(s, BASIC_ERR_EXPECTED_CONSTANT, typed->line);
    }

    /* fbc rounds the length to a whole number (astConstFlushToInt). */
    double n = number_round(length);
    if (n < 1) {
        semantic_raise(s, BASIC_ERR_SYNTAX, typed->line);
    }
    return n > UINT32_MAX ? UINT32_MAX : (uint32_t)n;
}

/**
 * Gives a symbol declared as STRING * n or ZSTRING * n its width as soon
 * as its DIM is resolved, for what lines below learn of it before
 * check_types (VAR q = @f): only a length known already and 1 or more,
 * leaving any error to fixed_declare.
 *
 * @param s     the analysis
 * @param decl  the DECL, its length resolved
 * @param sym   its symbol
 */
void fixed_declare_early(semantic_t *s, const ast_node_t *decl, symbol_t *sym) {
    double length;
    if (decl->op != TOK_STRING || !decl->c || !semantic_fold(decl->c, &length)
        || number_round(length) < 1) {
        return;
    }
    fixed_declare(s, decl, sym);
}

/**
 * Gives a symbol declared as STRING * n or ZSTRING * n its width, from the
 * DECL that declares it.
 *
 * @param s     the analysis
 * @param decl  the DECL
 * @param sym   its symbol
 */
void fixed_declare(semantic_t *s, const ast_node_t *decl, symbol_t *sym) {
    sym->width = fixed_length(s, decl);
    if (sym->width && (decl->flags & AST_ZSTRING)) {
        sym->flags |= SYM_ZSTRING;
    }
}

/**
 * Checks a parameter whose type is an alias of a STRING * n or ZSTRING *
 * n, which the parser could not see: ILLEGAL SPECIFICATION, as fbc says,
 * but for an array of ZSTRING * n, which may be passed.
 *
 * @param s      the analysis
 * @param param  the parameter's DECL
 */
void fixed_expect_passable(semantic_t *s, const ast_node_t *param) {
    bool zstrings = (param->flags & AST_ARRAY) && (param->flags & AST_ZSTRING);
    if (param->op == TOK_STRING && param->c && !zstrings) {
        semantic_raise(s, BASIC_ERR_ILLEGAL_SPECIFICATION, param->line);
    }
}

/**
 * Whether an expression is a place declared as STRING * n: a variable, an
 * element or a field.
 *
 * @param node  the expression, checked
 * @return      true if it is one
 */
static bool fixed_place(const ast_node_t *node) {
    const symbol_t *sym = node->symbol;
    if ((node->kind != AST_NAME && node->kind != AST_MEMBER) || !sym || !sym->width) {
        return false;
    }
    return !(sym->flags & SYM_ZSTRING) && (sym->kind == SYM_VARIABLE || sym->kind == SYM_ARRAY);
}

/**
 * Marks a value that is read whole if it is a STRING * n: its n
 * characters, the NULs that pad them included, as fbc hands it to its
 * run-time functions (fb_StrAllocTempDescF).
 *
 * @param node  the value, checked
 */
void fixed_read_whole(ast_node_t *node) {
    if (fixed_place(node)) {
        node->flags |= AST_FULL;
    }
}

/**
 * Whether a built-in reads a STRING * n given to it whole (fixed_read_whole):
 * the functions on strings do; those that take a file's or directory's
 * name read it up to its first NUL, as the system does, and so do those a
 * header DECLAREs (FORMAT, DATEVALUE ...), as their BYREF STRING and
 * ZSTRING PTR parameters take it.
 *
 * @param op  the built-in's keyword
 * @return    true if it reads it whole
 */
bool fixed_reads_whole(token_type_t op) {
    if (token_declared(op)) {
        return false;
    }
    switch (op) {
    case TOK_CD:
    case TOK_CHDIR:
    case TOK_DIR:
    case TOK_DRIVE:
    case TOK_KILL:
    case TOK_LOAD:
    case TOK_MKDIR:
    case TOK_NAME:
    case TOK_RMDIR:
        return false;
    default:
        return true;
    }
}

/**
 * Checks that an array given to an array parameter of ZSTRING * n is one
 * of ZSTRING * n too, of the same n, and one given to an array parameter
 * of STRING is of STRING (TYPE MISMATCH else). fbc takes a ZSTRING * n of
 * any n, and its elements then overlap: a bug not copied (fbc's
 * SourceForge bugs 650 and 1011).
 *
 * @param s      the analysis
 * @param param  the parameter's symbol
 * @param arg    the array
 */
void fixed_expect_array(semantic_t *s, const symbol_t *param, const ast_node_t *arg) {
    const symbol_t *array = arg->symbol;
    if (param->type != TYPE_STRING || !array || !array->node) {
        return;
    }
    uint32_t want     = fixed_length(s, param->node);
    uint32_t have     = fixed_length(s, array->node);
    bool     zstrings = (param->node->flags & AST_ZSTRING) == (array->node->flags & AST_ZSTRING);
    if (want != have || (want && !zstrings)) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, arg->line);
    }
}

/**
 * Checks CAST(ZSTRING * n, x): x is a ZSTRING, as fbc takes it there: a
 * string in quotes or a CONST, or a ZSTRING * n; it stays as it is,
 * whatever n. Any other value is TYPE MISMATCH, as in fbc.
 *
 * @param s     the analysis
 * @param node  the CONVERT, its value checked
 */
void fixed_cast(semantic_t *s, const ast_node_t *node) {
    const ast_node_t *value = node->a;
    fixed_length(s, node);
    bool zstring = value->symbol && (value->symbol->flags & SYM_ZSTRING)
                   && (value->kind == AST_NAME || value->kind == AST_MEMBER);
    if (value->type != TYPE_STRING || (!zstring && !semantic_constant(value))) {
        semantic_raise(s, BASIC_ERR_TYPE_MISMATCH, node->line);
    }
}
