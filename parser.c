#include "parser.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

/* ================================================================
 * ZER-LANG Parser — Recursive Descent
 *
 * Reads tokens from lexer, builds AST.
 * Based on chibicc's pattern: parse functions return Node*.
 * Operator precedence via Pratt parsing for expressions.
 * ================================================================ */

/* ---- Error reporting ---- */

static void print_source_line_p(FILE *out, const char *source, int line) {
    if (!source || line < 1) return;
    const char *p = source;
    for (int cur = 1; cur < line && *p; cur++) {
        while (*p && *p != '\n') p++;
        if (*p == '\n') p++;
    }
    if (!*p) return;
    const char *end = p;
    while (*end && *end != '\n' && *end != '\r') end++;
    int len = (int)(end - p);
    if (len == 0) return;
    int first_nonws = 0;
    while (first_nonws < len && (p[first_nonws] == ' ' || p[first_nonws] == '\t'))
        first_nonws++;
    int content_len = len - first_nonws;
    if (content_len <= 0) return;
    /* H2 (2026-08-02): cap the echo — twin of print_source_line in checker.c,
     * fixed together as a class. `panic_mode` limits the parser to one error
     * per statement so its blowup is milder than the checker's (measured: 78 MB
     * of stderr from a 32 KB single-line file), but an unbounded echo is the
     * same defect and a multi-error parse across many long lines hits it. The
     * caret run below was already capped at 60. */
    int echo_len = len;
    int echo_truncated = 0;
    if (echo_len > 200) { echo_len = 200; echo_truncated = 1; }
    fprintf(out, " %4d | %.*s%s\n", line, echo_len, p,
            echo_truncated ? " ..." : "");
    fprintf(out, "      | ");
    for (int i = 0; i < first_nonws; i++)
        fputc(p[i] == '\t' ? '\t' : ' ', out);
    for (int i = 0; i < content_len && i < 60; i++)
        fputc('^', out);
    fputc('\n', out);
}

static void error_at(Parser *p, Token *tok, const char *msg) {
    if (p->panic_mode) return;
    p->panic_mode = true;
    p->had_error = true;
    fprintf(stderr, "%s:%d: error: %s", p->file_name, tok->line, msg);
    if (tok->type == TOK_EOF) {
        fprintf(stderr, " at end of file");
    } else if (tok->type != TOK_ERROR) {
        fprintf(stderr, " at '%.*s'", (int)tok->length, tok->start);
    }
    fprintf(stderr, "\n");
    print_source_line_p(stderr, p->source, tok->line);
}

static void error(Parser *p, const char *msg) {
    error_at(p, &p->previous, msg);
}

static void warn(Parser *p, const char *msg) {
    if (!p->source) return; /* suppress warnings in test harness (source=NULL) */
    fprintf(stderr, "%s:%d: warning: %s\n", p->file_name, p->previous.line, msg);
    print_source_line_p(stderr, p->source, p->previous.line);
}

static void error_current(Parser *p, const char *msg) {
    error_at(p, &p->current, msg);
}

/* ---- Token consumption ---- */

static void advance(Parser *p) {
    p->previous = p->current;
    for (;;) {
        p->current = next_token(p->scanner);
        if (p->current.type != TOK_ERROR) break;
        error_current(p, p->current.start);
    }
}

static bool check(Parser *p, TokenType type) {
    return p->current.type == type;
}

static bool match(Parser *p, TokenType type) {
    if (!check(p, type)) return false;
    advance(p);
    return true;
}

static void consume(Parser *p, TokenType type, const char *msg) {
    if (p->current.type == type) {
        advance(p);
        return;
    }
    error_current(p, msg);
}


/* ---- Arena helpers ---- */

static Node *new_node(Parser *p, NodeKind kind) {
    Node *n = (Node *)arena_alloc(p->arena, sizeof(Node));
    if (!n) { p->oom = true; p->had_error = true; static Node oom_node = {0}; return &oom_node; }
    n->kind = kind;
    n->loc.line = p->previous.line;
    n->loc.file = p->file_name;
    return n;
}

static TypeNode *new_type_node(Parser *p, TypeNodeKind kind) {
    TypeNode *t = (TypeNode *)arena_alloc(p->arena, sizeof(TypeNode));
    if (!t) { p->oom = true; p->had_error = true; static TypeNode oom_tn = {0}; return &oom_tn; }
    t->kind = kind;
    t->loc.line = p->previous.line;
    t->loc.file = p->file_name;
    return t;
}

/* safe arena alloc — sets oom flag on failure */
static void *parser_alloc(Parser *p, size_t size) {
    void *ptr = arena_alloc(p->arena, size);
    if (!ptr) { p->oom = true; p->had_error = true; }
    return ptr;
}


/* ---- Token text helpers ---- */

static const char *tok_text(Token *t) { return t->start; }
static size_t tok_len(Token *t) { return t->length; }


/* ---- Forward declarations ---- */
static Node *parse_expression(Parser *p);
static Node *parse_unary(Parser *p);
/* BUG-1581: a fresh copy of a range-for collection path (ident / field chain). */
static Node *range_for_clone_path(Parser *p, Node *src) {
    if (!src) return NULL;
    Node *c = new_node(p, src->kind);
    c->loc = src->loc;
    if (src->kind == NODE_IDENT) {
        c->ident.name = src->ident.name;
        c->ident.name_len = src->ident.name_len;
    } else if (src->kind == NODE_FIELD) {
        c->field.object = range_for_clone_path(p, src->field.object);
        c->field.field_name = src->field.field_name;
        c->field.field_name_len = src->field.field_name_len;
    } else {
        *c = *src;   /* rejected before the clone is used */
    }
    return c;
}

static TypeNode *parse_type(Parser *p);
/* BUG-1598: at top level, `const` / `volatile` starts either a global or a function
 * with a qualified return type. Parse the type for real (errors suppressed, state
 * restored) and ask whether a name and `(` follow. */
static bool qualified_toplevel_is_func(Parser *p) {
    Scanner saved_sc = *p->scanner;
    Token saved_cur = p->current;
    Token saved_prev = p->previous;
    bool saved_error = p->had_error;
    bool saved_panic = p->panic_mode;
    p->had_error = false;
    p->panic_mode = true;          /* suppress diagnostics of the speculative parse */
    advance(p);                    /* the qualifier */
    parse_type(p);
    bool is_func = !p->had_error && check(p, TOK_IDENT);
    if (is_func) {
        advance(p);
        is_func = check(p, TOK_LPAREN);
    }
    *p->scanner = saved_sc;
    p->current = saved_cur;
    p->previous = saved_prev;
    p->had_error = saved_error;
    p->panic_mode = saved_panic;
    return is_func;
}

static Node *parse_statement(Parser *p);
static Node *parse_block(Parser *p);
static Node *parse_declaration(Parser *p);
static TypeNode *parse_type(Parser *p);
static TypeNode *parse_base_type(Parser *p);

/* ---- Function pointer type helper ----
 * Called when we see '(' '*' after a return type.
 * Parses: (*name)(param_types...) or (*)(param_types...)
 * Returns TYNODE_FUNC_PTR with name stored in func_ptr.param_names[0]
 * if a name was present (for struct fields / var decls).
 */

/* Helper: check if current position is '(' '*' — the start of a function pointer.
 * Does NOT consume tokens — caller must save/restore if needed. */
static bool is_func_ptr_start(Parser *p) {
    if (!check(p, TOK_LPAREN)) return false;
    Scanner saved = *p->scanner;
    Token saved_cur = p->current;
    Token saved_prev = p->previous;
    advance(p); /* consume '(' */
    bool result = check(p, TOK_STAR);
    /* BUG-1306: the whole declarator shape — `( * [name] [dims] ) (` — not just
     * `( *`. A call whose first argument is a dereference, `add(*p);`, starts the
     * same two tokens and was parsed as a funcptr declaration ("expected variable
     * name"). */
    if (result) {
        advance(p);                                   /* '*' */
        if (check(p, TOK_IDENT)) advance(p);
        while (result && check(p, TOK_LBRACKET)) {    /* `(*ops[4])(…)` */
            int depth = 0;
            do {
                if (check(p, TOK_LBRACKET)) depth++;
                else if (check(p, TOK_RBRACKET)) depth--;
                else if (check(p, TOK_EOF)) { result = false; break; }
                advance(p);
            } while (depth > 0);
        }
        if (result) result = check(p, TOK_RPAREN);
        if (result) { advance(p); result = check(p, TOK_LPAREN); }
    }
    *p->scanner = saved;
    p->current = saved_cur;
    p->previous = saved_prev;
    return result;
}

static TypeNode *parse_func_ptr_after_ret(Parser *p, TypeNode *ret_type,
                                           const char **out_name,
                                           size_t *out_name_len) {
    /* already consumed '(' and '*' */
    const char *name = NULL;
    size_t name_len = 0;

    /* optional name: (*callback) vs (*) */
    if (check(p, TOK_IDENT)) {
        advance(p);
        name = tok_text(&p->previous);
        name_len = tok_len(&p->previous);
    }
    consume(p, TOK_RPAREN, "expected ')' after function pointer name");

    /* parameter list */
    consume(p, TOK_LPAREN, "expected '(' for function pointer parameters");

    TypeNode *stack_pt[8];
    const char *stack_pn[8];
    bool stack_pk[8];
    TypeNode **param_types = stack_pt;
    const char **param_names = stack_pn;
    bool *param_keeps = stack_pk;
    int fpp_cap = 8;
    int param_count = 0;
    bool any_keep = false;

    if (!check(p, TOK_RPAREN)) {
        do {
            if (param_count >= fpp_cap) {
                int new_cap = fpp_cap * 2;
                TypeNode **new_types = (TypeNode **)parser_alloc(p, new_cap * sizeof(TypeNode *));
                const char **new_names = (const char **)parser_alloc(p, new_cap * sizeof(const char *));
                bool *new_keeps = (bool *)parser_alloc(p, new_cap * sizeof(bool));
                if (!new_types || !new_names || !new_keeps) break;
                memcpy(new_types, param_types, param_count * sizeof(TypeNode *));
                memcpy(new_names, param_names, param_count * sizeof(const char *));
                memcpy(new_keeps, param_keeps, param_count * sizeof(bool));
                param_types = new_types;
                param_names = new_names;
                param_keeps = new_keeps;
                fpp_cap = new_cap;
            }
            param_keeps[param_count] = match(p, TOK_KEEP);
            if (param_keeps[param_count]) any_keep = true;
            param_types[param_count] = parse_type(p);
            /* optional param name */
            if (check(p, TOK_IDENT)) {
                advance(p);
                param_names[param_count] = tok_text(&p->previous);
            } else {
                param_names[param_count] = NULL;
            }
            param_count++;
        } while (match(p, TOK_COMMA));
    }
    consume(p, TOK_RPAREN, "expected ')' after function pointer parameters");

    TypeNode *t = new_type_node(p, TYNODE_FUNC_PTR);
    t->func_ptr.return_type = ret_type;
    t->func_ptr.param_count = param_count;
    if (param_count > 0) {
        t->func_ptr.param_types = (TypeNode **)arena_alloc(p->arena, param_count * sizeof(TypeNode *));
        memcpy(t->func_ptr.param_types, param_types, param_count * sizeof(TypeNode *));
        t->func_ptr.param_names = (const char **)arena_alloc(p->arena, param_count * sizeof(const char *));
        memcpy(t->func_ptr.param_names, param_names, param_count * sizeof(const char *));
        if (any_keep) {
            t->func_ptr.param_keeps = (bool *)arena_alloc(p->arena, param_count * sizeof(bool));
            memcpy(t->func_ptr.param_keeps, param_keeps, param_count * sizeof(bool));
        }
    }

    if (out_name) *out_name = name;
    if (out_name_len) *out_name_len = name_len;

    return t;
}

/* ----------------------------------------------------------------
 * Variant 2C funcptr: *(args) -> ret  (typedef-free, ZER-native)
 *
 * Parses the type after the leading '*' has already been consumed.
 * Caller has verified next token is '('.
 *
 * Forms:
 *   *(args) -> ret    pointer to function returning ret
 *   *(args)           pointer to function returning void
 *   *()               pointer to no-arg void-returning function
 *   *(keep *T, U)     keep modifier on individual params
 *
 * Produces same TYNODE_FUNC_PTR shape as 2A — downstream code
 * (checker, IR lowering, emitter, zercheck_ir) is operator-agnostic.
 * ---------------------------------------------------------------- */
#define ZER_ELSE_IF_CHAIN_MAX 256

/* Array suffix after a type: T[N] or T[N][M] (multi-dim: array of M elements of
 * T[N]). ONE helper for the three places a declaration's `[N]` can follow a type
 * (base type, `?T`, and the 2C funcptr `*(..) -> R`) — BUG-1030: the third of
 * these had none, so the documented NON-nullable typedef-free array
 * `*(u32) -> u32 [4] ops;` did not parse while `?*(u32) -> u32 [4] ops;` did.
 * Honours `no_array_suffix` (BUG-878): inside a 2C RETURN type a `[` belongs to
 * the declaration, not to the return type. Returns `base` unchanged otherwise. */
static TypeNode *parse_array_suffix(Parser *p, TypeNode *base) {
    if (p->no_array_suffix != 0 || !match(p, TOK_LBRACKET)) return base;
    int dims = 1;   /* BUG-1393: type resolution recurses once per dimension */
    TypeNode *arr = new_type_node(p, TYNODE_ARRAY);
    arr->array.elem = base;
    arr->array.size_expr = parse_expression(p);
    consume(p, TOK_RBRACKET, "expected ']' after array size");
    while (match(p, TOK_LBRACKET)) {
        if (++dims > 64) {
            /* report, then consume the remaining suffixes so the declaration
             * still parses as one (a speculative parse must reach the name) */
            if (dims == 65) error(p, "array type has more than 64 dimensions");
            (void)parse_expression(p);
            consume(p, TOK_RBRACKET, "expected ']' after array size");
            continue;
        }
        TypeNode *outer = new_type_node(p, TYNODE_ARRAY);
        outer->array.elem = arr;
        outer->array.size_expr = parse_expression(p);
        consume(p, TOK_RBRACKET, "expected ']' after array size");
        arr = outer;
    }
    return arr;
}

static TypeNode *parse_func_ptr_2c(Parser *p) {
    /* '*' already consumed. Consume '(' for parameter list. */
    consume(p, TOK_LPAREN, "expected '(' after '*' in funcptr type");

    TypeNode *stack_pt[8];
    const char *stack_pn[8];
    bool stack_pk[8];
    TypeNode **param_types = stack_pt;
    const char **param_names = stack_pn;
    bool *param_keeps = stack_pk;
    int fpp_cap = 8;
    int param_count = 0;
    bool any_keep = false;

    if (!check(p, TOK_RPAREN)) {
        do {
            if (param_count >= fpp_cap) {
                int new_cap = fpp_cap * 2;
                TypeNode **new_types = (TypeNode **)parser_alloc(p, new_cap * sizeof(TypeNode *));
                const char **new_names = (const char **)parser_alloc(p, new_cap * sizeof(const char *));
                bool *new_keeps = (bool *)parser_alloc(p, new_cap * sizeof(bool));
                if (!new_types || !new_names || !new_keeps) break;
                memcpy(new_types, param_types, param_count * sizeof(TypeNode *));
                memcpy(new_names, param_names, param_count * sizeof(const char *));
                memcpy(new_keeps, param_keeps, param_count * sizeof(bool));
                param_types = new_types;
                param_names = new_names;
                param_keeps = new_keeps;
                fpp_cap = new_cap;
            }
            param_keeps[param_count] = match(p, TOK_KEEP);
            if (param_keeps[param_count]) any_keep = true;
            param_types[param_count] = parse_type(p);
            /* optional param name */
            if (check(p, TOK_IDENT)) {
                advance(p);
                param_names[param_count] = tok_text(&p->previous);
            } else {
                param_names[param_count] = NULL;
            }
            param_count++;
        } while (match(p, TOK_COMMA));
    }
    consume(p, TOK_RPAREN, "expected ')' after funcptr parameters");

    /* Optional return type via '-> RET'. Default = void.
     *
     * BUG-878: the return type is parsed WITHOUT its array suffix. `parse_type`
     * is greedy, so in
     *
     *     ?*(u32, u32) -> u32 [3] ops;      // array of 3 nullable funcptrs
     *
     * it swallowed `u32 [3]` and built `fn(u32,u32) -> u32[3]` — a funcptr
     * RETURNING an array — which then failed at the use site with "cannot index
     * type 'fn(u32, u32) -> u32[3]'". Both reference.md and CLAUDE.md document
     * this exact spelling as the typedef-free array form, so the documentation
     * asserted a feature the parser did not have.
     *
     * Disambiguating it needs no lookahead and no heuristic: a ZER function
     * cannot return an array AT ALL, so a `[` here can only belong to the
     * DECLARATION. Leaving the bracket unconsumed hands it to the array-suffix
     * branch of parse_type, which is what builds the array. */
    TypeNode *ret_type;
    if (match(p, TOK_THIN_ARROW)) {
        /* Full parse_type — the return type may be `?u32`, `*T`, `[*]u8`, a
         * qualified type, anything — but with the trailing array suffix
         * suppressed. Using parse_base_type instead was a first attempt and
         * BROKE `*(u32) -> ?u32`, which the reference documents; the doc-example
         * gate caught it. */
        p->no_array_suffix++;
        ret_type = parse_type(p);
        p->no_array_suffix--;
    } else {
        ret_type = new_type_node(p, TYNODE_VOID);
    }

    TypeNode *t = new_type_node(p, TYNODE_FUNC_PTR);
    t->func_ptr.return_type = ret_type;
    t->func_ptr.param_count = param_count;
    if (param_count > 0) {
        t->func_ptr.param_types = (TypeNode **)arena_alloc(p->arena, param_count * sizeof(TypeNode *));
        memcpy(t->func_ptr.param_types, param_types, param_count * sizeof(TypeNode *));
        t->func_ptr.param_names = (const char **)arena_alloc(p->arena, param_count * sizeof(const char *));
        memcpy(t->func_ptr.param_names, param_names, param_count * sizeof(const char *));
        if (any_keep) {
            t->func_ptr.param_keeps = (bool *)arena_alloc(p->arena, param_count * sizeof(bool));
            memcpy(t->func_ptr.param_keeps, param_keeps, param_count * sizeof(bool));
        }
    }
    return t;
}

/* ================================================================
 * TYPE PARSING
 *
 * ZER types: u32, *Task, ?*Task, []u8, u8[256], Pool(T, N), etc.
 * ================================================================ */

/* BUG-1556: is the token AFTER the current one a `,` or `)` — i.e. does the
 * current token stand alone as an argument? Speculative: the scanner and the
 * token pair are restored. */
static bool parser_next_closes_arg(Parser *p) {
    Scanner saved = *p->scanner;
    Token saved_cur = p->current;
    Token saved_prev = p->previous;
    bool saved_panic = p->panic_mode;
    bool saved_err = p->had_error;
    advance(p);
    bool r = p->current.type == TOK_COMMA || p->current.type == TOK_RPAREN;
    *p->scanner = saved;
    p->current = saved_cur;
    p->previous = saved_prev;
    p->panic_mode = saved_panic;
    p->had_error = saved_err;
    return r;
}

static bool is_type_token(TokenType type) {
    switch (type) {
    case TOK_U8: case TOK_U16: case TOK_U32: case TOK_U64:
    case TOK_I8: case TOK_I16: case TOK_I32: case TOK_I64:
    case TOK_USIZE: case TOK_F32: case TOK_F64:
    case TOK_BOOL: case TOK_VOID: case TOK_OPAQUE:
    case TOK_POOL: case TOK_RING: case TOK_ARENA: case TOK_HANDLE: case TOK_SLAB: case TOK_BARRIER: case TOK_SEMAPHORE:
    case TOK_CONST: case TOK_VOLATILE:
    case TOK_STAR:      /* *T pointer type */
    case TOK_QUESTION:  /* ?T optional type */
    case TOK_LBRACKET:  /* []T slice type */
    case TOK_IDENT:     /* named type (struct/enum/union/typedef) */
        return true;
    default:
        return false;
    }
}

/* parse base type: u32, bool, void, Task, opaque */
static TypeNode *parse_base_type(Parser *p) {
    Token tok = p->current;
    switch (tok.type) {
    case TOK_U8:    advance(p); return new_type_node(p, TYNODE_U8);
    case TOK_U16:   advance(p); return new_type_node(p, TYNODE_U16);
    case TOK_U32:   advance(p); return new_type_node(p, TYNODE_U32);
    case TOK_U64:   advance(p); return new_type_node(p, TYNODE_U64);
    case TOK_I8:    advance(p); return new_type_node(p, TYNODE_I8);
    case TOK_I16:   advance(p); return new_type_node(p, TYNODE_I16);
    case TOK_I32:   advance(p); return new_type_node(p, TYNODE_I32);
    case TOK_I64:   advance(p); return new_type_node(p, TYNODE_I64);
    case TOK_USIZE: advance(p); return new_type_node(p, TYNODE_USIZE);
    case TOK_F32:   advance(p); return new_type_node(p, TYNODE_F32);
    case TOK_F64:   advance(p); return new_type_node(p, TYNODE_F64);
    case TOK_BOOL:  advance(p); return new_type_node(p, TYNODE_BOOL);
    case TOK_VOID:  advance(p); return new_type_node(p, TYNODE_VOID);
    case TOK_OPAQUE: advance(p); return new_type_node(p, TYNODE_OPAQUE);
    case TOK_ARENA: advance(p); return new_type_node(p, TYNODE_ARENA);
    case TOK_BARRIER: advance(p); return new_type_node(p, TYNODE_BARRIER);

    case TOK_SEMAPHORE: {
        advance(p);
        TypeNode *t = new_type_node(p, TYNODE_SEMAPHORE);
        t->semaphore.count_expr = NULL;
        if (check(p, TOK_LPAREN)) {
            /* Semaphore(N) — declaration with count */
            advance(p);
            t->semaphore.count_expr = parse_expression(p);
            consume(p, TOK_RPAREN, "expected ')' after Semaphore(N)");
        }
        /* bare Semaphore — pointer/param type reference (count from original) */
        return t;
    }

    case TOK_POOL: {
        advance(p);
        consume(p, TOK_LPAREN, "expected '(' after 'Pool'");
        TypeNode *t = new_type_node(p, TYNODE_POOL);
        t->pool.elem = parse_type(p);
        consume(p, TOK_COMMA, "expected ',' in Pool(T, N)");
        t->pool.count_expr = parse_expression(p);
        consume(p, TOK_RPAREN, "expected ')' after Pool(T, N)");
        return t;
    }

    case TOK_RING: {
        advance(p);
        consume(p, TOK_LPAREN, "expected '(' after 'Ring'");
        TypeNode *t = new_type_node(p, TYNODE_RING);
        t->ring.elem = parse_type(p);
        consume(p, TOK_COMMA, "expected ',' in Ring(T, N)");
        t->ring.count_expr = parse_expression(p);
        consume(p, TOK_RPAREN, "expected ')' after Ring(T, N)");
        return t;
    }

    case TOK_HANDLE: {
        advance(p);
        consume(p, TOK_LPAREN, "expected '(' after 'Handle'");
        TypeNode *t = new_type_node(p, TYNODE_HANDLE);
        t->handle.elem = parse_type(p);
        consume(p, TOK_RPAREN, "expected ')' after Handle(T)");
        /* Handle(T)[N] — array of handles */
        if (match(p, TOK_LBRACKET)) {
            TypeNode *arr = new_type_node(p, TYNODE_ARRAY);
            arr->array.elem = t;
            arr->array.size_expr = parse_expression(p);
            consume(p, TOK_RBRACKET, "expected ']' after array size");
            return arr;
        }
        return t;
    }

    case TOK_SLAB: {
        advance(p);
        consume(p, TOK_LPAREN, "expected '(' after 'Slab'");
        TypeNode *t = new_type_node(p, TYNODE_SLAB);
        t->slab.elem = parse_type(p);
        consume(p, TOK_RPAREN, "expected ')' after Slab(T)");
        return t;
    }

    case TOK_IDENT: {
        advance(p);
        const char *id_name = tok_text(&p->previous);
        size_t id_len = tok_len(&p->previous);
        /* Container instantiation: Name(Type) — e.g., Stack(u32) */
        if (check(p, TOK_LPAREN)) {
            /* Peek ahead: if ( is followed by a type token or ident, treat as container */
            Scanner saved = *p->scanner;
            Token saved_cur = p->current;
            advance(p); /* consume ( */
            bool is_container = is_type_token(p->current.type);
            *p->scanner = saved;
            p->current = saved_cur;
            if (is_container) {
                advance(p); /* consume ( */
                TypeNode *t = new_type_node(p, TYNODE_CONTAINER);
                t->container.name = id_name;
                t->container.name_len = id_len;
                t->container.type_arg = parse_type(p);
                consume(p, TOK_RPAREN, "expected ')' after container type argument");
                return t;
            }
        }
        TypeNode *t = new_type_node(p, TYNODE_NAMED);
        t->named.name = id_name;
        t->named.name_len = id_len;
        return t;
    }

    default:
        error_current(p, "expected type");
        advance(p);
        return new_type_node(p, TYNODE_VOID);
    }
}

/* parse full type with prefix modifiers: const, volatile, *, ?, [] */
static TypeNode *parse_type_inner(Parser *p);

/* A7-13 (2026-07-03): the type grammar recurses on every prefix modifier
 * (`*T`, `?T`, `const/volatile T`, `[]T`, container/2C-funcptr type args) with
 * NO native-stack guard — deep `****…u32` / `??…` / `[][]…` / `Box(Box(…))` /
 * `*(*(…))` input overflowed the C stack (SIGSEGV) before the checker's
 * AST-level nesting guard could fire. This crashed batch compiles AND the LSP/
 * WASM CLI (same parser). Guard shares p->depth with parse_precedence/
 * parse_unary (combined nesting bound 256), mirroring the existing expression
 * guard. On overflow: report + return a TYNODE_VOID error node. */
static TypeNode *parse_type(Parser *p) {
    if (++p->depth > 256) {
        error(p, "type nesting too deep (limit 256)");
        p->depth--;
        return new_type_node(p, TYNODE_VOID);
    }
    TypeNode *t = parse_type_inner(p);
    p->depth--;
    return t;
}

static TypeNode *parse_type_inner(Parser *p) {
    /* const T */
    if (match(p, TOK_CONST)) {
        TypeNode *t = new_type_node(p, TYNODE_CONST);
        t->qualified.inner = parse_type(p);
        return t;
    }

    /* volatile T */
    if (match(p, TOK_VOLATILE)) {
        TypeNode *t = new_type_node(p, TYNODE_VOLATILE);
        t->qualified.inner = parse_type(p);
        return t;
    }

    /* *T — pointer type, OR *(args) -> ret (Variant 2C funcptr) */
    if (check(p, TOK_STAR)) {
        /* Peek: if '*' is followed by '(', it's a 2C funcptr type.
         * Otherwise it's a normal pointer type. The '*' BEFORE the '('
         * is the discriminator — no other ZER type starts with '('. */
        Scanner saved_scan = *p->scanner;
        Token saved_cur = p->current;
        Token saved_prev = p->previous;
        advance(p); /* consume '*' */
        bool is_2c = check(p, TOK_LPAREN);
        if (is_2c) {
            /* BUG-1030: `*(u32) -> u32 [4] ops` — the array suffix belongs to the
             * declaration (parse_func_ptr_2c leaves it, BUG-878). */
            return parse_array_suffix(p, parse_func_ptr_2c(p));
        }
        /* Not 2C — restore and fall through to normal *T handling.
         * Restoring lets the existing match(TOK_STAR) below re-consume. */
        *p->scanner = saved_scan;
        p->current = saved_cur;
        p->previous = saved_prev;
    }

    /* *T — pointer type */
    if (match(p, TOK_STAR)) {
        TypeNode *t = new_type_node(p, TYNODE_POINTER);
        t->pointer.inner = parse_type(p);
        return t;
    }

    /* ?T — optional type */
    if (match(p, TOK_QUESTION)) {
        TypeNode *t = new_type_node(p, TYNODE_OPTIONAL);
        t->optional.inner = parse_type(p);
        /* ?T[N] — array of optionals, not optional of array.
         * ?Handle(T)[N] → ARRAY(OPTIONAL(HANDLE)), not OPTIONAL(ARRAY(HANDLE)).
         * Check if the inner type was already wrapped in ARRAY by the inner parser
         * (e.g., Handle(T)[N]). If so, swap: pull array outside optional. */
        if (t->optional.inner->kind == TYNODE_ARRAY) {
            /* Swap: OPTIONAL(ARRAY(inner)) → ARRAY(OPTIONAL(inner)) */
            TypeNode *inner_array = t->optional.inner;
            t->optional.inner = inner_array->array.elem;
            inner_array->array.elem = t;
            return inner_array;
        }
        /* BUG-467: ?*T[N] — the * handler parsed T[N] as ARRAY, wrapped in POINTER.
         * Result: OPTIONAL(POINTER(ARRAY(T, N))). Need: ARRAY(OPTIONAL(POINTER(T)), N).
         * Same swap pattern but through the pointer wrapper. */
        if (t->optional.inner->kind == TYNODE_POINTER &&
            t->optional.inner->pointer.inner &&
            t->optional.inner->pointer.inner->kind == TYNODE_ARRAY) {
            TypeNode *ptr = t->optional.inner;                /* POINTER(ARRAY(T,N)) */
            TypeNode *inner_array = ptr->pointer.inner;       /* ARRAY(T, N) */
            ptr->pointer.inner = inner_array->array.elem;     /* POINTER(T) */
            t->optional.inner = ptr;                          /* OPTIONAL(POINTER(T)) */
            inner_array->array.elem = t;                      /* ARRAY(OPTIONAL(POINTER(T)), N) */
            return inner_array;
        }
        /* BUG-1687: ?[*]T[N] — the same rule through a SLICE wrapper. The slice
         * handler parsed T[N] as the element, so `?[*]u8[2] a;` was ONE optional
         * slice of `u8[2]` arrays while `?*u8[2]` and `?u8[2]` are arrays of two
         * optionals; `a[1] = s` then failed with "cannot index". */
        if (t->optional.inner->kind == TYNODE_SLICE &&
            t->optional.inner->slice.inner &&
            t->optional.inner->slice.inner->kind == TYNODE_ARRAY) {
            TypeNode *sl = t->optional.inner;                 /* SLICE(ARRAY(T,N)) */
            TypeNode *inner_array = sl->slice.inner;          /* ARRAY(T, N) */
            sl->slice.inner = inner_array->array.elem;        /* SLICE(T) */
            inner_array->array.elem = t;                      /* ARRAY(OPTIONAL(SLICE(T)), N) */
            return inner_array;
        }
        /* Also: ?const *T[N] and ?volatile *T[N] — unwrap qualifier first */
        if (t->optional.inner->kind == TYNODE_CONST || t->optional.inner->kind == TYNODE_VOLATILE) {
            TypeNode *qual = t->optional.inner;
            if (qual->qualified.inner && qual->qualified.inner->kind == TYNODE_POINTER &&
                qual->qualified.inner->pointer.inner &&
                qual->qualified.inner->pointer.inner->kind == TYNODE_ARRAY) {
                TypeNode *ptr = qual->qualified.inner;
                TypeNode *inner_array = ptr->pointer.inner;
                ptr->pointer.inner = inner_array->array.elem;
                /* t = OPTIONAL(QUAL(POINTER(T))) */
                inner_array->array.elem = t;
                return inner_array;
            }
        }
        /* Also handle ?T[N] where [N] is a suffix after the inner type
         * (for named types like ?MyStruct[4], and `?*(..) -> R [N]`). Honours
         * no_array_suffix so `*() -> ?u32 [3] ops` is an ARRAY of funcptrs
         * returning ?u32, not a funcptr returning `?u32[3]` (BUG-878 class). */
        return parse_array_suffix(p, t);
    }

    /* []T or [*]T — slice/dynamic pointer type */
    if (check(p, TOK_LBRACKET)) {
        advance(p); /* consume [ */
        if (match(p, TOK_RBRACKET)) {
            /* []T — deprecated, use [*]T */
            warn(p, "[]T is deprecated, use [*]T instead");
            TypeNode *t = new_type_node(p, TYNODE_SLICE);
            t->slice.inner = parse_type(p);
            return t;
        }
        if (check(p, TOK_STAR)) {
            advance(p); /* consume * */
            if (match(p, TOK_RBRACKET)) {
                /* [*]T — dynamic pointer to many (v0.3 syntax) */
                TypeNode *t = new_type_node(p, TYNODE_SLICE);
                t->slice.inner = parse_type(p);
                return t;
            }
            error(p, "expected ']' after '[*'");
            return new_type_node(p, TYNODE_VOID);
        }
        /* not a slice — could be a mistake, but let it fall through */
        error(p, "expected ']' or '*]' for slice type");
        return new_type_node(p, TYNODE_VOID);
    }

    /* base type, possibly followed by [N] for array */
    TypeNode *base = parse_base_type(p);

    /* check for array suffix: T[N] or T[N][M] (multi-dimensional) */
    /* BUG-878: inside a 2C funcptr RETURN type, a `[` belongs to the
     * DECLARATION (an array OF funcptrs), not to the return type — a ZER
     * function cannot return an array. Leave it for the caller. */
    return parse_array_suffix(p, base);
}

/* ================================================================
 * EXPRESSION PARSING — Pratt parser (precedence climbing)
 * ================================================================ */

typedef enum {
    PREC_NONE,
    PREC_ASSIGN,        /* = += -= etc. */
    PREC_ORELSE,        /* orelse */
    PREC_OR,            /* || */
    PREC_AND,           /* && */
    PREC_BIT_OR,        /* | */
    PREC_BIT_XOR,       /* ^ */
    PREC_BIT_AND,       /* & */
    PREC_EQUALITY,      /* == != */
    PREC_COMPARISON,    /* < > <= >= */
    PREC_SHIFT,         /* << >> */
    PREC_TERM,          /* + - */
    PREC_FACTOR,        /* * / % */
    PREC_UNARY,         /* - ! ~ * & */
    PREC_CALL,          /* . () [] */
    PREC_PRIMARY,
} Precedence;

/* get precedence of a binary operator token */
static Precedence get_precedence(TokenType type) {
    switch (type) {
    case TOK_ORELSE:     return PREC_ORELSE;
    case TOK_PIPEPIPE:   return PREC_OR;
    case TOK_AMPAMP:     return PREC_AND;
    case TOK_PIPE:       return PREC_BIT_OR;
    case TOK_CARET:      return PREC_BIT_XOR;
    case TOK_AMP:        return PREC_BIT_AND;
    case TOK_EQEQ:
    case TOK_BANGEQ:     return PREC_EQUALITY;
    case TOK_LT:
    case TOK_GT:
    case TOK_LTEQ:
    case TOK_GTEQ:       return PREC_COMPARISON;
    case TOK_LSHIFT:
    case TOK_RSHIFT:     return PREC_SHIFT;
    case TOK_PLUS:
    case TOK_MINUS:      return PREC_TERM;
    case TOK_STAR:
    case TOK_SLASH:
    case TOK_PERCENT:    return PREC_FACTOR;
    default:             return PREC_NONE;
    }
}

static bool is_assign_op(TokenType type) {
    switch (type) {
    case TOK_EQ: case TOK_PLUSEQ: case TOK_MINUSEQ:
    case TOK_STAREQ: case TOK_SLASHEQ: case TOK_PERCENTEQ:
    case TOK_AMPEQ: case TOK_PIPEEQ: case TOK_CARETEQ:
    case TOK_LSHIFTEQ: case TOK_RSHIFTEQ:
        return true;
    default:
        return false;
    }
}

/* forward */
static Node *parse_precedence(Parser *p, Precedence min_prec);

/* A7-12: can this token begin a unary/primary expression? Used to disambiguate
 * `(*Type)operand` (cast — operand follows the `)`) from `(*ptr ...)` (a
 * parenthesized dereference — an operator/`)`/`;` follows). A cast operand is a
 * unary expression, so its first token is a literal, ident, `(`, `@`, a prefix
 * operator, or a type keyword (nested cast). */
static bool token_can_start_unary(TokenType t) {
    switch (t) {
    case TOK_NUMBER_INT: case TOK_NUMBER_FLOAT: case TOK_STRING: case TOK_CHAR:
    case TOK_TRUE: case TOK_FALSE: case TOK_NULL:
    case TOK_IDENT: case TOK_LPAREN: case TOK_AT:
    case TOK_MINUS: case TOK_BANG: case TOK_TILDE: case TOK_STAR: case TOK_AMP:
    case TOK_U8: case TOK_U16: case TOK_U32: case TOK_U64:
    case TOK_I8: case TOK_I16: case TOK_I32: case TOK_I64:
    case TOK_USIZE: case TOK_F32: case TOK_F64:
    case TOK_BOOL: case TOK_VOID: case TOK_OPAQUE:
        return true;
    default:
        return false;
    }
}

/* ---- Primary expressions ---- */

static Node *parse_primary(Parser *p) {
    /* integer literal */
    if (match(p, TOK_NUMBER_INT)) {
        Node *n = new_node(p, NODE_INT_LIT);
        /* parse the number value from token text
         * Overflow-checked: any literal exceeding uint64_t range is a compile error
         * (BUG-607: previously wrapped silently). */
        const char *text = p->previous.start;
        size_t len = p->previous.length;
        uint64_t val = 0;
        bool overflow = false;
        if (len > 2 && text[0] == '0' && text[1] == 'x') {
            for (size_t i = 2; i < len; i++) {
                if (text[i] == '_') continue;
                if (val > (UINT64_MAX >> 4)) overflow = true;
                uint64_t digit = 0;
                if (text[i] >= '0' && text[i] <= '9') digit = text[i] - '0';
                else if (text[i] >= 'a' && text[i] <= 'f') digit = text[i] - 'a' + 10;
                else if (text[i] >= 'A' && text[i] <= 'F') digit = text[i] - 'A' + 10;
                val = (val << 4) | digit;
            }
        } else if (len > 2 && text[0] == '0' && text[1] == 'b') {
            for (size_t i = 2; i < len; i++) {
                if (text[i] == '_') continue;
                if (val > (UINT64_MAX >> 1)) overflow = true;
                val = (val << 1) | (uint64_t)(text[i] - '0');
            }
        } else {
            for (size_t i = 0; i < len; i++) {
                if (text[i] == '_') continue;
                uint64_t digit = (uint64_t)(text[i] - '0');
                if (val > UINT64_MAX / 10) { overflow = true; }
                else if (val == UINT64_MAX / 10 && digit > UINT64_MAX % 10) { overflow = true; }
                val = val * 10 + digit;
            }
        }
        if (overflow) error(p, "integer literal exceeds u64 range (max 0xFFFFFFFFFFFFFFFF)");
        n->int_lit.value = val;
        return n;
    }

    /* float literal */
    if (match(p, TOK_NUMBER_FLOAT)) {
        Node *n = new_node(p, NODE_FLOAT_LIT);
        /* Strip digit-group underscores before strtod. The lexer accepts `_`
         * in the integer/fraction/exponent parts (e.g. `1_000.5`, `1e1_0`), but
         * strtod on the raw token STOPS at the first `_`, silently truncating
         * the value (`1_000.5` -> 1.0). Copy the token minus underscores into a
         * NUL-terminated buffer first (audit 2026-07-06). Integer literals
         * already strip underscores in their own loop above. */
        size_t flen = p->previous.length;
        char stackbuf[64];
        char *fbuf = stackbuf;
        if (flen + 1 > sizeof(stackbuf))
            fbuf = (char *)parser_alloc(p, flen + 1);
        if (fbuf) {
            size_t w = 0;
            for (size_t i = 0; i < flen; i++) {
                char ch = p->previous.start[i];
                if (ch != '_') fbuf[w++] = ch;
            }
            fbuf[w] = '\0';
            n->float_lit.value = strtod(fbuf, NULL);
        } else {
            n->float_lit.value = strtod(p->previous.start, NULL);
        }
        return n;
    }

    /* string literal */
    if (match(p, TOK_STRING)) {
        Node *n = new_node(p, NODE_STRING_LIT);
        /* skip opening and closing quotes */
        n->string_lit.value = p->previous.start + 1;
        n->string_lit.length = p->previous.length - 2;
        return n;
    }

    /* char literal */
    if (match(p, TOK_CHAR)) {
        Node *n = new_node(p, NODE_CHAR_LIT);
        /* simple: take char after opening quote */
        const char *text = p->previous.start;
        if (text[1] == '\\') {
            switch (text[2]) {
            case 'n':  n->char_lit.value = '\n'; break;
            case 't':  n->char_lit.value = '\t'; break;
            case 'r':  n->char_lit.value = '\r'; break;
            case '0':  n->char_lit.value = '\0'; break;
            case '\\': n->char_lit.value = '\\'; break;
            case '\'': n->char_lit.value = '\''; break;
            case 'x': {
                /* \xNN hex escape — parse two hex digits */
                uint8_t val = 0;
                for (int i = 3; i <= 4; i++) {
                    char ch = text[i];
                    uint8_t digit;
                    if (ch >= '0' && ch <= '9') digit = ch - '0';
                    else if (ch >= 'a' && ch <= 'f') digit = 10 + ch - 'a';
                    else if (ch >= 'A' && ch <= 'F') digit = 10 + ch - 'A';
                    else { error(p, "invalid hex digit in \\x escape"); digit = 0; }
                    val = (val << 4) | digit;
                }
                n->char_lit.value = val;
                break;
            }
            default:   n->char_lit.value = text[2]; break;
            }
        } else {
            n->char_lit.value = text[1];
        }
        return n;
    }

    /* boolean literals */
    if (match(p, TOK_TRUE)) {
        Node *n = new_node(p, NODE_BOOL_LIT);
        n->bool_lit.value = true;
        return n;
    }
    if (match(p, TOK_FALSE)) {
        Node *n = new_node(p, NODE_BOOL_LIT);
        n->bool_lit.value = false;
        return n;
    }

    /* null */
    if (match(p, TOK_NULL)) {
        return new_node(p, NODE_NULL_LIT);
    }

    /* designated initializer: { .field = expr, ... } */
    if (check(p, TOK_LBRACE)) {
        /* Lookahead: { followed by . means designated init, not block */
        Scanner saved = *p->scanner;
        Token saved_cur = p->current;
        advance(p); /* consume { */
        if (check(p, TOK_DOT)) {
            /* Restore scanner but keep { consumed — parse fields */
            Node *n = new_node(p, NODE_STRUCT_INIT);
            DesigField fields[128];
            int count = 0;
            while (!check(p, TOK_RBRACE) && !check(p, TOK_EOF)) {
                if (count >= 128) {
                    error(p, "too many designated initializer fields (max 128)");
                    break;
                }
                consume(p, TOK_DOT, "expected '.' before field name");
                consume(p, TOK_IDENT, "expected field name after '.'");
                fields[count].name = tok_text(&p->previous);
                fields[count].name_len = tok_len(&p->previous);
                consume(p, TOK_EQ, "expected '=' after field name");
                fields[count].value = parse_expression(p);
                count++;
                if (!match(p, TOK_COMMA)) break;
            }
            consume(p, TOK_RBRACE, "expected '}' after designated initializer");
            n->struct_init.field_count = count;
            n->struct_init.fields = (DesigField *)arena_alloc(p->arena, count * sizeof(DesigField));
            for (int i = 0; i < count; i++)
                n->struct_init.fields[i] = fields[i];
            return n;
        }
        /* Not a designated init — restore scanner state */
        *p->scanner = saved;
        p->current = saved_cur;
    }

    /* identifier */
    if (match(p, TOK_IDENT)) {
        Node *n = new_node(p, NODE_IDENT);
        n->ident.name = tok_text(&p->previous);
        n->ident.name_len = tok_len(&p->previous);
        return n;
    }

    /* Arena in expression context — for Arena.over(...) static method */
    if (match(p, TOK_ARENA)) {
        Node *n = new_node(p, NODE_IDENT);
        n->ident.name = "Arena";
        n->ident.name_len = 5;
        return n;
    }

    /* C-style typecast: (Type)expr — or parenthesized expression */
    if (match(p, TOK_LPAREN)) {
        /* Check if this is a typecast: (u32)x, (*Motor)ctx, (f32)val
         * Only KEYWORD types are unambiguous. (ident) could be (variable).
         * Named type casts use pointer prefix: (*Motor)ctx */
        bool is_cast = false;
        bool star_ambiguous = false;
        switch (p->current.type) {
        case TOK_U8: case TOK_U16: case TOK_U32: case TOK_U64:
        case TOK_I8: case TOK_I16: case TOK_I32: case TOK_I64:
        case TOK_USIZE: case TOK_F32: case TOK_F64:
        case TOK_BOOL: case TOK_VOID: case TOK_OPAQUE:
        case TOK_QUESTION:  /* (?T) optional cast */
        case TOK_CONST:     /* (const *T) */
        case TOK_VOLATILE:  /* (volatile *T) */
            is_cast = true;
            break;
        case TOK_STAR:      /* (*T) pointer cast — AMBIGUOUS with (*ptr) deref */
            is_cast = true;
            star_ambiguous = true;
            break;
        case TOK_IDENT:
            /* BUG-945: a uN/iN spelling is an IDENT, not a keyword — u8/16/32/64
             * and i8/16/32/64 are lexer keywords, every OTHER width is not. So
             * `(u3)x` and `(i48)x` fell to `default:`, were parsed as a
             * parenthesized expression, and died at the operand:
             *     error: expected ';' after variable declaration at 'x'
             * `u3` works as a declaration type and as an intrinsic type argument;
             * only the cast position refused it.
             *
             * AMBIGUOUS in exactly the way `(*` is — `(u3)` could name a variable,
             * since the parser has no scope — so it takes the SAME speculative
             * path rather than a new mechanism. Corpus cost of doing so is
             * measured ZERO: of 313 parenthesized int-type spellings across
             * tests/, rust_tests/, zig_tests/, lib/ and examples/, every one is a
             * keyword width that never reaches this arm. */
            if (zer_is_intn_type_name(p->current.start,
                                      (uint32_t)p->current.length, NULL, NULL)) {
                is_cast = true;
                star_ambiguous = true;   /* reuse the speculate-and-backtrack arm */
            }
            break;
        default: break;
        }

        /* A7-12 (2026-07-03): `(` `*` is AMBIGUOUS — a pointer cast `(*Motor)ctx`
         * OR a parenthesized dereference `(*ptr & mask)` (the canonical MMIO poll
         * idiom in every firmware example). The 2026-06-06 C-style-cast feature
         * made `(*` unconditionally a cast, breaking `(*ptr ...)` (regression that
         * bitrotted all 8 QEMU examples; no test covered it). Disambiguate by
         * SPECULATION: try to parse `(*Type)`; it is a cast ONLY if a full type is
         * followed by `)` AND the token after `)` can start a unary expression
         * (the cast operand). Otherwise backtrack and parse a parenthesized
         * expression. The scanner + panic_mode/had_error are saved/restored so a
         * failed speculative parse leaves no spurious error. Only `*` needs this;
         * keyword/`?`/`const`/`volatile` triggers are unambiguous. */
        if (is_cast && star_ambiguous) {
            Scanner saved = *p->scanner;
            Token saved_cur = p->current;
            Token saved_prev = p->previous;
            bool saved_panic = p->panic_mode;
            bool saved_err = p->had_error;
            TypeNode *cast_type = parse_type(p);
            if (check(p, TOK_RPAREN)) {
                advance(p); /* consume ) */
                if (token_can_start_unary(p->current.type)) {
                    Node *expr = parse_unary(p);
                    Node *n = new_node(p, NODE_TYPECAST);
                    n->typecast.target_type = cast_type;
                    n->typecast.expr = expr;
                    return n;
                }
            }
            /* Not a cast — restore and parse as a parenthesized expression. */
            *p->scanner = saved;
            p->current = saved_cur;
            p->previous = saved_prev;
            p->panic_mode = saved_panic;
            p->had_error = saved_err;
            Node *n = parse_expression(p);
            consume(p, TOK_RPAREN, "expected ')' after expression");
            return n;
        }

        if (is_cast) {
            TypeNode *cast_type = parse_type(p);
            consume(p, TOK_RPAREN, "expected ')' after cast type");
            Node *expr = parse_unary(p);
            Node *n = new_node(p, NODE_TYPECAST);
            n->typecast.target_type = cast_type;
            n->typecast.expr = expr;
            return n;
        }

        Node *n = parse_expression(p);
        consume(p, TOK_RPAREN, "expected ')' after expression");
        return n;
    }

    /* intrinsic: @name(args...) */
    if (match(p, TOK_AT)) {
        /* Accept TOK_CONTAINER as intrinsic name — @container is the container_of builtin */
        if (!match(p, TOK_IDENT) && !match(p, TOK_CONTAINER)) {
            error(p, "expected intrinsic name after '@'");
        }
        Node *n = new_node(p, NODE_INTRINSIC);
        n->intrinsic.name = tok_text(&p->previous);
        n->intrinsic.name_len = tok_len(&p->previous);
        consume(p, TOK_LPAREN, "expected '(' after intrinsic name");

        /* collect args — first check for type argument */
        /* intrinsics like @ptrcast(*T, expr) and @size(T) take a type as first arg */
        /* @cast always takes a named type (distinct typedef) — allow TOK_IDENT for it */
        /* BUG-316: allow named types (TOK_IDENT) as first arg for intrinsics
         * that take type parameters: @cast, @bitcast, @truncate, @saturate.
         * AUDIT 2026-06-06 (GAP-E): also @ptrcast, @pun, @inttoptr,
         * @container — without this, a typedef name as type argument is
         * parsed as expression, type_arg stays NULL, and the checker falls
         * through to result = ty_void; producing a confusing "cannot
         * initialize 'p' of type '*T' with 'void'" error at the use site. */
        bool force_type_arg = (n->intrinsic.name_len == 4 &&
                               memcmp(n->intrinsic.name, "cast", 4) == 0) ||
                              (n->intrinsic.name_len == 7 &&
                               memcmp(n->intrinsic.name, "bitcast", 7) == 0) ||
                              (n->intrinsic.name_len == 8 &&
                               (memcmp(n->intrinsic.name, "truncate", 8) == 0 ||
                                memcmp(n->intrinsic.name, "saturate", 8) == 0)) ||
                              (n->intrinsic.name_len == 7 &&
                               memcmp(n->intrinsic.name, "ptrcast", 7) == 0) ||
                              (n->intrinsic.name_len == 3 &&
                               memcmp(n->intrinsic.name, "pun", 3) == 0) ||
                              (n->intrinsic.name_len == 8 &&
                               memcmp(n->intrinsic.name, "inttoptr", 8) == 0) ||
                              (n->intrinsic.name_len == 9 &&
                               memcmp(n->intrinsic.name, "container", 9) == 0) ||
                              /* BUG-929: @try_enum(E, x) names an enum TYPE first, so
                               * it must take the type_arg path like @bitcast does. */
                              (n->intrinsic.name_len == 8 &&
                               memcmp(n->intrinsic.name, "try_enum", 8) == 0);
        if (is_type_token(p->current.type) &&
            (p->current.type != TOK_IDENT || force_type_arg)) {
            n->intrinsic.type_arg = parse_type(p);
            if (match(p, TOK_COMMA)) {
                /* more args after type */
            }
        }

        /* parse expression arguments */
        Node *stack_iargs[8];
        Node **args = stack_iargs;
        int arg_cap = 8;
        int arg_count = 0;
        if (!check(p, TOK_RPAREN)) {
            do {
                if (arg_count >= arg_cap) {
                    int new_cap = arg_cap * 2;
                    Node **new_args = (Node **)parser_alloc(p, new_cap * sizeof(Node *));
                    if (!new_args) break;
                    memcpy(new_args, args, arg_count * sizeof(Node *));
                    args = new_args;
                    arg_cap = new_cap;
                }
                args[arg_count++] = parse_expression(p);
            } while (match(p, TOK_COMMA));
        }
        consume(p, TOK_RPAREN, "expected ')' after intrinsic arguments");

        n->intrinsic.arg_count = arg_count;
        if (arg_count > 0) {
            n->intrinsic.args = (Node **)arena_alloc(p->arena, arg_count * sizeof(Node *));
            memcpy(n->intrinsic.args, args, arg_count * sizeof(Node *));
        }
        return n;
    }

    error_current(p, "expected expression");
    advance(p);
    return new_node(p, NODE_NULL_LIT);
}

/* ---- BUG-1484: AST height bound ----
 *
 * The recursion guard (p->depth, limit 256) counts the PARSER's recursion, and a
 * left-associative chain is parsed by a LOOP: `a + a + ... + a` (400,000 terms)
 * nests the AST 400,000 deep while p->depth never passes 2, and so do the
 * postfix chains `x.f.f.f`, `t[t[...]]`, `f()()()`. Every later walker —
 * checker, zercheck_ir, ir_lower, emitter — recurses over that tree, so the
 * checker's own "expression nesting too deep (limit 1000)" fired and the next
 * walk segfaulted; on a 1 MB stack (a Windows main thread) 900 terms crashed in
 * check_expr, below that limit. The PARSER is the one place that sees every
 * expression before anything walks it, so the bound lives here and is the SAME
 * bound the recursion guard enforces: p->depth (what encloses the node — block
 * and expression nesting) plus the node's own subtree height may not exceed
 * PARSE_NEST_LIMIT. Measured: a 256-deep expression checks and emits on a
 * `ulimit -s 1024` stack with the -O2 compiler (the chain crashed at ~900). */
#define PARSE_NEST_LIMIT 256
static uint32_t pnode_height(Node *n);
static uint32_t pnode_max(uint32_t a, uint32_t b) { return a > b ? a : b; }
/* Height of a subtree, computed once and cached. Only descends nodes that were
 * not stamped as they were built (literals, primaries, statement bodies of an
 * orelse block), whose children were stamped by their own parse_precedence. */
static uint32_t pnode_height(Node *n) {
    if (!n) return 0;
    if (n->parse_height) return n->parse_height;
    uint32_t h = 0;
    #define PH(x) do { h = pnode_max(h, pnode_height(x)); } while (0)
    switch (n->kind) {
    case NODE_BLOCK: for (int i = 0; i < n->block.stmt_count; i++) PH(n->block.stmts[i]); break;
    case NODE_IF: PH(n->if_stmt.cond); PH(n->if_stmt.then_body); PH(n->if_stmt.else_body); break;
    case NODE_FOR: PH(n->for_stmt.init); PH(n->for_stmt.cond); PH(n->for_stmt.step); PH(n->for_stmt.body); break;
    case NODE_WHILE: case NODE_DO_WHILE: PH(n->while_stmt.cond); PH(n->while_stmt.body); break;
    case NODE_SWITCH:
        PH(n->switch_stmt.expr);
        for (int i = 0; i < n->switch_stmt.arm_count; i++) PH(n->switch_stmt.arms[i].body);
        break;
    case NODE_RETURN: PH(n->ret.expr); break;
    case NODE_DEFER: PH(n->defer.body); break;
    case NODE_EXPR_STMT: PH(n->expr_stmt.expr); break;
    case NODE_VAR_DECL: case NODE_GLOBAL_VAR: PH(n->var_decl.init); break;
    case NODE_CRITICAL: PH(n->critical.body); break;
    case NODE_ONCE: PH(n->once.body); break;
    case NODE_SPAWN: for (int i = 0; i < n->spawn_stmt.arg_count; i++) PH(n->spawn_stmt.args[i]); break;
    case NODE_AWAIT: PH(n->await_stmt.cond); break;
    case NODE_STATIC_ASSERT: PH(n->static_assert_stmt.cond); break;
    case NODE_ASM:
        for (int i = 0; i < n->asm_stmt.input_count; i++) PH(n->asm_stmt.inputs[i].expr);
        for (int i = 0; i < n->asm_stmt.output_count; i++) PH(n->asm_stmt.outputs[i].expr);
        break;
    case NODE_BINARY: PH(n->binary.left); PH(n->binary.right); break;
    case NODE_UNARY: PH(n->unary.operand); break;
    case NODE_ASSIGN: PH(n->assign.target); PH(n->assign.value); break;
    case NODE_CALL:
        PH(n->call.callee);
        for (int i = 0; i < n->call.arg_count; i++) PH(n->call.args[i]);
        break;
    case NODE_FIELD: PH(n->field.object); break;
    case NODE_INDEX: PH(n->index_expr.object); PH(n->index_expr.index); break;
    case NODE_SLICE: PH(n->slice.object); PH(n->slice.start); PH(n->slice.end); break;
    case NODE_ORELSE: PH(n->orelse.expr); PH(n->orelse.fallback); break;
    case NODE_INTRINSIC: for (int i = 0; i < n->intrinsic.arg_count; i++) PH(n->intrinsic.args[i]); break;
    case NODE_TYPECAST: PH(n->typecast.expr); break;
    case NODE_STRUCT_INIT:
        for (int i = 0; i < n->struct_init.field_count; i++) PH(n->struct_init.fields[i].value);
        break;
    /* declarations never sit inside an expression; leaves have no children */
    case NODE_FILE: case NODE_FUNC_DECL: case NODE_STRUCT_DECL: case NODE_ENUM_DECL:
    case NODE_UNION_DECL: case NODE_TYPEDEF: case NODE_IMPORT: case NODE_CINCLUDE:
    case NODE_INTERRUPT: case NODE_MMIO: case NODE_CONTAINER_DECL:
    case NODE_BREAK: case NODE_CONTINUE: case NODE_GOTO: case NODE_LABEL: case NODE_YIELD:
    case NODE_INT_LIT: case NODE_FLOAT_LIT: case NODE_STRING_LIT: case NODE_CHAR_LIT:
    case NODE_BOOL_LIT: case NODE_NULL_LIT: case NODE_IDENT: case NODE_CAST: case NODE_SIZEOF:
        break;
    }
    #undef PH
    n->parse_height = h < UINT32_MAX ? h + 1 : h;
    return n->parse_height;
}
/* Stamp a node the parser just built from `a` and `b` (either may be NULL).
 * Returns false — after reporting once — when it would nest past the limit; the
 * caller then keeps its previous subtree instead, so the tree never grows past
 * the bound while the rest of the chain is still consumed. */
static bool pnode_stamp(Parser *p, Node *n, uint32_t child_h) {
    uint32_t h = child_h + 1;
    if ((uint32_t)(p->depth > 0 ? p->depth : 0) + h > PARSE_NEST_LIMIT) {
        error(p, "expression nesting too deep (limit 256) — a chain of operators, "
                 "field accesses, indexes or calls nests as deeply as parentheses; "
                 "split it with intermediate variables");
        return false;
    }
    n->parse_height = h;
    return true;
}

/* ---- Unary expressions ---- */

static Node *parse_postfix(Parser *p, Node *left); /* forward decl */

static Node *parse_unary_inner(Parser *p);

/* A7-13 (2026-07-03): parse_unary self-recurses on each prefix operator with no
 * native-stack guard — deep `------…1` overflowed the C stack before the
 * checker's AST nesting guard. Shares p->depth (limit 256) with the other
 * recursive parsers. */
static Node *parse_unary(Parser *p) {
    if (++p->depth > 256) {
        error(p, "expression nesting too deep (limit 256)");
        p->depth--;
        return new_node(p, NODE_INT_LIT); /* dummy node */
    }
    Node *n = parse_unary_inner(p);
    p->depth--;
    return n;
}

static Node *parse_unary_inner(Parser *p) {
    /* prefix: - ! ~ * & */
    if (match(p, TOK_MINUS) || match(p, TOK_BANG) || match(p, TOK_TILDE) ||
        match(p, TOK_STAR) || match(p, TOK_AMP)) {
        TokenType op = p->previous.type;
        Node *n = new_node(p, NODE_UNARY);
        n->unary.op = op;
        n->unary.operand = parse_unary(p);
        if (!pnode_stamp(p, n, pnode_height(n->unary.operand)))   /* BUG-1484 */
            return n->unary.operand;
        return n;
    }
    /* parse_primary then postfix (. [] () ) so that &x.field = &(x.field) */
    return parse_postfix(p, parse_primary(p));
}

/* ---- Postfix: calls, field access, indexing, slicing ---- */

static Node *parse_postfix(Parser *p, Node *left) {
    for (;;) {
        /* function call: expr(...) */
        if (match(p, TOK_LPAREN)) {
            Node *n = new_node(p, NODE_CALL);
            n->call.callee = left;
            Node *stack_args[16];
            Node **args = stack_args;
            int arg_cap = 16;
            int arg_count = 0;
            if (!check(p, TOK_RPAREN)) {
                do {
                    if (arg_count >= arg_cap) {
                        int new_cap = arg_cap * 2;
                        Node **new_args = (Node **)parser_alloc(p, new_cap * sizeof(Node *));
                        if (!new_args) break;
                        memcpy(new_args, args, arg_count * sizeof(Node *));
                        args = new_args;
                        arg_cap = new_cap;
                    }
                    /* alloc(PRIM, n): the first arg may be a primitive type
                     * keyword (u8/u32/.../bool). Synthesize an ident carrying its
                     * spelling so alloc works over ALL element types, not just
                     * struct names. See docs/universal_alloc.md.
                     * BUG-1556: ANY call argument that is a lone primitive keyword
                     * (followed by `,` or `)`) is such a type name — it can never
                     * be a value there. That is what lets a container STAMP parse
                     * in a type-argument position: `alloc(Box(u32))` is the call
                     * `Box(u32)` the checker turns into the stamped type
                     * (stamp_type_arg). */
                    bool lone_prim = p->current.type >= TOK_U8 && p->current.type <= TOK_BOOL &&
                        parser_next_closes_arg(p);
                    if (lone_prim || (arg_count == 0 && left->kind == NODE_IDENT &&
                        left->ident.name_len == 5 &&
                        memcmp(left->ident.name, "alloc", 5) == 0 &&
                        p->current.type >= TOK_U8 && p->current.type <= TOK_BOOL)) {
                        Node *tn = new_node(p, NODE_IDENT);
                        tn->ident.name = p->current.start;
                        tn->ident.name_len = p->current.length;
                        advance(p);
                        args[arg_count++] = tn;
                    } else {
                        args[arg_count++] = parse_expression(p);
                    }
                } while (match(p, TOK_COMMA));
            }
            consume(p, TOK_RPAREN, "expected ')' after arguments");
            n->call.arg_count = arg_count;
            if (arg_count > 0) {
                n->call.args = (Node **)arena_alloc(p->arena, arg_count * sizeof(Node *));
                memcpy(n->call.args, args, arg_count * sizeof(Node *));
            }
            {   /* BUG-1484 */
                uint32_t ch = pnode_height(left);
                for (int ai = 0; ai < arg_count; ai++) ch = pnode_max(ch, pnode_height(args[ai]));
                if (!pnode_stamp(p, n, ch)) continue;
            }
            left = n;
            continue;
        }

        /* field access: expr.field */
        if (match(p, TOK_DOT)) {
            consume(p, TOK_IDENT, "expected field name after '.'");
            Node *n = new_node(p, NODE_FIELD);
            n->field.object = left;
            n->field.field_name = tok_text(&p->previous);
            n->field.field_name_len = tok_len(&p->previous);
            if (!pnode_stamp(p, n, pnode_height(left))) continue;   /* BUG-1484 */
            left = n;
            continue;
        }

        /* index or slice: expr[...] */
        if (match(p, TOK_LBRACKET)) {
            Node *first = NULL;

            /* check for [..end] */
            if (match(p, TOK_DOTDOT)) {
                Node *n = new_node(p, NODE_SLICE);
                n->slice.object = left;
                n->slice.start = NULL;
                n->slice.end = parse_expression(p);
                consume(p, TOK_RBRACKET, "expected ']' after slice");
                if (!pnode_stamp(p, n, pnode_max(pnode_height(left),
                                                 pnode_height(n->slice.end)))) continue;   /* BUG-1484 */
                left = n;
                continue;
            }

            first = parse_expression(p);

            /* is this a slice? expr[start..end] or expr[start..] */
            if (match(p, TOK_DOTDOT)) {
                Node *n = new_node(p, NODE_SLICE);
                n->slice.object = left;
                n->slice.start = first;
                if (!check(p, TOK_RBRACKET)) {
                    n->slice.end = parse_expression(p);
                }
                consume(p, TOK_RBRACKET, "expected ']' after slice");
                if (!pnode_stamp(p, n, pnode_max(pnode_height(left), pnode_max(
                        pnode_height(first), pnode_height(n->slice.end))))) continue;   /* BUG-1484 */
                left = n;
                continue;
            }

            /* plain index: expr[index] */
            Node *n = new_node(p, NODE_INDEX);
            n->index_expr.object = left;
            n->index_expr.index = first;
            consume(p, TOK_RBRACKET, "expected ']' after index");
            if (!pnode_stamp(p, n, pnode_max(pnode_height(left), pnode_height(first))))
                continue;   /* BUG-1484 */
            left = n;
            continue;
        }

        break;
    }
    return left;
}

/* ---- Precedence climbing for binary operators ---- */

static Node *parse_precedence(Parser *p, Precedence min_prec) {
    /* Expression depth guard — prevents stack exhaustion from (((((...))))) */
    if (++p->depth > 256) {
        error(p, "expression nesting too deep (limit 256)");
        p->depth--;
        return new_node(p, NODE_INT_LIT); /* dummy node */
    }
    Node *left = parse_unary(p);
    left = parse_postfix(p, left);

    for (;;) {
        TokenType op = p->current.type;

        /* orelse is special — handle here */
        if (op == TOK_ORELSE && min_prec <= PREC_ORELSE) {
            advance(p);
            Node *n = new_node(p, NODE_ORELSE);
            n->orelse.expr = left;

            /* orelse return / break / continue */
            if (match(p, TOK_RETURN)) {
                n->orelse.fallback_is_return = true;
                n->orelse.fallback = NULL;
            } else if (match(p, TOK_BREAK)) {
                n->orelse.fallback_is_break = true;
                n->orelse.fallback = NULL;
            } else if (match(p, TOK_CONTINUE)) {
                n->orelse.fallback_is_continue = true;
                n->orelse.fallback = NULL;
            } else if (check(p, TOK_LBRACE)) {
                /* orelse { block } */
                n->orelse.fallback = parse_block(p);
            } else {
                /* orelse value */
                n->orelse.fallback = parse_precedence(p, PREC_ORELSE);
            }
            if (pnode_stamp(p, n, pnode_max(pnode_height(left),
                                            pnode_height(n->orelse.fallback))))   /* BUG-1484 */
                left = n;
            left = parse_postfix(p, left);
            continue;
        }

        /* assignment operators — right-associative */
        if (is_assign_op(op) && min_prec <= PREC_ASSIGN) {
            advance(p);
            Node *n = new_node(p, NODE_ASSIGN);
            n->assign.op = op;
            n->assign.target = left;
            n->assign.value = parse_precedence(p, PREC_ASSIGN);
            if (pnode_stamp(p, n, pnode_max(pnode_height(left),
                                            pnode_height(n->assign.value))))   /* BUG-1484 */
                left = n;
            continue;
        }

        /* binary operators */
        Precedence prec = get_precedence(op);
        if (prec == PREC_NONE || prec < min_prec) break;

        advance(p);
        Node *right = parse_precedence(p, prec + 1);
        right = parse_postfix(p, right);

        Node *n = new_node(p, NODE_BINARY);
        n->binary.op = op;
        n->binary.left = left;
        n->binary.right = right;
        /* BUG-1484: the loop is how a left-associative chain nests — bound it */
        if (pnode_stamp(p, n, pnode_max(pnode_height(left), pnode_height(right))))
            left = n;
    }

    (void)pnode_height(left);   /* BUG-1484: stamp what this level returns */
    p->depth--;
    return left;
}

static Node *parse_expression(Parser *p) {
    return parse_precedence(p, PREC_ASSIGN);
}

/* ================================================================
 * STATEMENT PARSING
 * ================================================================ */

static Node *parse_block(Parser *p) {
    consume(p, TOK_LBRACE, "expected '{'");
    Node *n = new_node(p, NODE_BLOCK);

    if (++p->depth > 64) {
        error(p, "nesting too deep (limit 64)");
        /* skip to matching '}' */
        int brace_depth = 1;
        while (brace_depth > 0 && !check(p, TOK_EOF)) {
            if (check(p, TOK_LBRACE)) brace_depth++;
            else if (check(p, TOK_RBRACE)) brace_depth--;
            if (brace_depth > 0) advance(p);
        }
        if (check(p, TOK_RBRACE)) advance(p);
        p->depth--;
        return n;
    }

    Node *stack_stmts[32];
    Node **stmts = stack_stmts;
    int cap = 32;
    int count = 0;

    while (!check(p, TOK_RBRACE) && !check(p, TOK_EOF) && !p->oom) {
        if (count >= cap) {
            int new_cap = cap * 2;
            Node **new_stmts = (Node **)parser_alloc(p, new_cap * sizeof(Node *));
            if (!new_stmts) break;
            memcpy(new_stmts, stmts, count * sizeof(Node *));
            stmts = new_stmts;
            cap = new_cap;
        }
        Token before = p->current;
        stmts[count++] = parse_statement(p);
        if (stmts[count-1]) ZTRACE("PARSE    stmt     %-12s @ line %d",
            node_kind_name(stmts[count-1]->kind), stmts[count-1]->loc.line);
        /* safety: if parse_statement didn't advance, skip token to avoid infinite loop */
        if (p->current.start == before.start && p->current.type == before.type) {
            advance(p);
        }
    }

    consume(p, TOK_RBRACE, "expected '}'");

    p->depth--;
    n->block.stmt_count = count;
    if (count > 0) {
        n->block.stmts = (Node **)arena_alloc(p->arena, count * sizeof(Node *));
        memcpy(n->block.stmts, stmts, count * sizeof(Node *));
    }
    return n;
}

/* parse optional capture: |val| or |*val| */
static void parse_capture(Parser *p, const char **name, size_t *name_len, bool *is_ptr) {
    *name = NULL;
    *name_len = 0;
    *is_ptr = false;

    if (match(p, TOK_PIPE)) {
        *is_ptr = match(p, TOK_STAR);
        consume(p, TOK_IDENT, "expected capture variable name");
        *name = tok_text(&p->previous);
        *name_len = tok_len(&p->previous);
        consume(p, TOK_PIPE, "expected '|' after capture name");
    }
}

/* Parse function pointer type with context-dependent ? handling.
 * BUG-420: typedef sites pass ? as return type (funcptr returning ?T).
 * All other sites unwrap ? and re-wrap as optional funcptr (nullable).
 * Caller must already have consumed '(' and '*' tokens.
 * This helper enforces the invariant in one place — 6 call sites. */
static TypeNode *parse_funcptr_with_opt(Parser *p, TypeNode *type,
                                         const char **name, size_t *name_len,
                                         bool is_typedef) {
    bool is_opt = (type->kind == TYNODE_OPTIONAL);
    TypeNode *ret = (is_opt && !is_typedef) ? type->optional.inner : type;
    TypeNode *fp = parse_func_ptr_after_ret(p, ret, name, name_len);
    if (is_opt && !is_typedef) {
        TypeNode *opt = new_type_node(p, TYNODE_OPTIONAL);
        opt->optional.inner = fp;
        fp = opt;
    }
    return fp;
}

/* variable declaration: type name = expr; or type name; */
static Node *parse_var_decl(Parser *p, bool is_const, bool is_static, bool is_volatile) {
    TypeNode *type = parse_type(p);

    /* function pointer local: rettype (*name)(params...) */
    if (is_func_ptr_start(p)) {
        advance(p); /* consume '(' */
        advance(p); /* consume '*' */
        {
            const char *fpname = NULL;
            size_t fpname_len = 0;
            type = parse_funcptr_with_opt(p, type, &fpname, &fpname_len, false);
            Node *n = new_node(p, NODE_VAR_DECL);
            n->var_decl.type = type;
            n->var_decl.name = fpname;
            n->var_decl.name_len = fpname_len;
            n->var_decl.is_const = is_const;
            n->var_decl.is_static = is_static;
            n->var_decl.is_volatile = is_volatile;
            if (match(p, TOK_EQ)) {
                n->var_decl.init = parse_expression(p);
            }
            consume(p, TOK_SEMICOLON, "expected ';' after variable declaration");
            return n;
        }
    }

    consume(p, TOK_IDENT, "expected variable name");

    Node *n = new_node(p, NODE_VAR_DECL);
    n->var_decl.type = type;
    n->var_decl.name = tok_text(&p->previous);
    n->var_decl.name_len = tok_len(&p->previous);
    n->var_decl.is_const = is_const;
    n->var_decl.is_static = is_static;
    n->var_decl.is_volatile = is_volatile;

    if (match(p, TOK_EQ)) {
        n->var_decl.init = parse_expression(p);
    }

    consume(p, TOK_SEMICOLON, "expected ';' after variable declaration");
    return n;
}

static Node *parse_if_stmt(Parser *p) {
    Node *n = new_node(p, NODE_IF);
    consume(p, TOK_LPAREN, "expected '(' after 'if'");
    n->if_stmt.cond = parse_expression(p);
    consume(p, TOK_RPAREN, "expected ')' after if condition");

    /* optional capture: |val| or |*val| */
    parse_capture(p, &n->if_stmt.capture_name,
                  &n->if_stmt.capture_name_len,
                  &n->if_stmt.capture_is_ptr);

    n->if_stmt.then_body = parse_block(p);

    if (match(p, TOK_ELSE)) {
        if (check(p, TOK_IF)) {
            /* else if — parse as nested if */
            advance(p);
            if (++p->else_if_links > ZER_ELSE_IF_CHAIN_MAX) {
                error(p, "'else if' chain longer than 256 links — split it (a "
                         "switch, a table, or a helper function per range)");
                p->else_if_links--;
                return n;
            }
            n->if_stmt.else_body = parse_if_stmt(p);
            p->else_if_links--;
        } else {
            n->if_stmt.else_body = parse_block(p);
        }
    }
    return n;
}

static Node *parse_for_stmt(Parser *p) {
    Node *n = new_node(p, NODE_FOR);
    consume(p, TOK_LPAREN, "expected '(' after 'for'");

    /* init */
    if (!check(p, TOK_SEMICOLON)) {
        /* Lookahead: try parse type, check if followed by ident */
        bool init_is_var_decl = false;
        bool is_range_for = false;
        if (is_type_token(p->current.type)) {
            Scanner saved_scanner = *p->scanner;
            Token saved_cur = p->current;
            Token saved_prev = p->previous;
            bool saved_error = p->had_error;
            bool saved_panic = p->panic_mode;
            p->had_error = false;
            p->panic_mode = true;
            parse_type(p);
            if (!p->had_error && check(p, TOK_IDENT)) {
                init_is_var_decl = true;
                /* Check for range-based for: Type ident in expr */
                advance(p);
                if (check(p, TOK_IDENT) && p->current.length == 2 &&
                    memcmp(p->current.start, "in", 2) == 0) {
                    is_range_for = true;
                }
            }
            *p->scanner = saved_scanner;
            p->current = saved_cur;
            p->previous = saved_prev;
            p->had_error = saved_error;
            p->panic_mode = saved_panic;
        }

        /* Range-based for: for (Type item in slice) { body }
         * Desugar to: { usize _i = 0; for (; _i < slice.len; _i += 1) { Type item = slice.ptr[_i]; body } }
         * For simplicity, emit as a block wrapping a normal for. */
        if (is_range_for) {
            TypeNode *elem_type = parse_type(p);
            Token item_name = p->current;
            advance(p); /* consume item ident */
            advance(p); /* consume 'in' */
            Node *collection = parse_expression(p);
            consume(p, TOK_RPAREN, "expected ')' after for-in expression");
            Node *user_body = parse_block(p);

            /* Desugar: for (usize _zer_ri = 0; _zer_ri < collection.len; _zer_ri += 1) { T item = collection[_zer_ri]; body }
             * Each use of collection creates a SEPARATE ident node (no shared pointers).
             * For simple idents: zero overhead. For function calls: checker rejects
             * non-ident/non-field collection expressions (enforced below).
             *
             * Gap 30 fix (2026-04-27): use _zer_ prefix (reserved by checker.c:191
             * via add_symbol). Previous "__ri" was unreserved — user variable named
             * __ri was silently shadowed. Reserved prefix makes it a compile error
             * for the user to declare a colliding name. */

            /* Reject non-trivial collection expressions — must be a variable or a
             * field PATH of one. BUG-1581: only the OUTER node was checked, so
             * `pick().a` / `hs[k].s` passed and the desugar re-evaluated the
             * object at the length snapshot AND at every iteration (`pick()`
             * called n+1 times; `hs[k].s` indexed a different collection once
             * the body changed k, against the length captured at the start). */
            {
                Node *cr = collection;
                while (cr && cr->kind == NODE_FIELD) cr = cr->field.object;
                if (!cr || cr->kind != NODE_IDENT) {
                    error(p, "for-in collection must be a variable or a field path of "
                          "one (a.b.c) — assign a call / element / complex expression to "
                          "a variable first");
                }
            }

            /* Helper: DEEP-clone the ident / field path for each AST position (a
             * shared sub-node is the anti-pattern CLAUDE.md forbids: a later
             * in-place rewrite of one copy would change the others). */
            #define CLONE_COLLECTION() range_for_clone_path(p, collection)
            #define MKREF_RI() ({ Node *_r = new_node(p, NODE_IDENT); _r->ident.name = "_zer_ri"; _r->ident.name_len = 7; _r->ident.is_synthetic = true; _r; })

            /* for init: usize _zer_ri = 0 */
            Node *idx_init = new_node(p, NODE_VAR_DECL);
            idx_init->var_decl.type = new_type_node(p, TYNODE_USIZE);
            idx_init->var_decl.name = "_zer_ri";
            idx_init->var_decl.name_len = 7;
            idx_init->var_decl.is_synthetic = true;  /* Gap 30: bypass reserved-prefix check */
            Node *zero = new_node(p, NODE_INT_LIT);
            zero->int_lit.value = 0;
            idx_init->var_decl.init = zero;
            n->for_stmt.init = idx_init;

            /* cond: _zer_ri < collection.len */
            Node *len_access = new_node(p, NODE_FIELD);
            len_access->field.object = CLONE_COLLECTION();
            len_access->field.field_name = "len";
            len_access->field.field_name_len = 3;
            Node *cond = new_node(p, NODE_BINARY);
            cond->binary.op = TOK_LT;
            cond->binary.left = MKREF_RI();
            cond->binary.right = len_access;
            n->for_stmt.cond = cond;

            /* step: _zer_ri += 1 */
            Node *one = new_node(p, NODE_INT_LIT);
            one->int_lit.value = 1;
            Node *step = new_node(p, NODE_ASSIGN);
            step->assign.op = TOK_PLUSEQ;
            step->assign.target = MKREF_RI();
            step->assign.value = one;
            n->for_stmt.step = step;

            /* body item decl: T item = collection[_zer_ri] (bounds-checked) */
            Node *item_decl = new_node(p, NODE_VAR_DECL);
            item_decl->var_decl.type = elem_type;
            item_decl->var_decl.name = item_name.start;
            item_decl->var_decl.name_len = item_name.length;
            Node *indexed = new_node(p, NODE_INDEX);
            indexed->index_expr.object = CLONE_COLLECTION();
            indexed->index_expr.index = MKREF_RI();
            item_decl->var_decl.init = indexed;

            /* Wrap body: { item_decl; ...user_body_stmts... } */
            int body_count = 1 + (user_body->kind == NODE_BLOCK ? user_body->block.stmt_count : 1);
            Node **body_stmts = (Node **)arena_alloc(p->arena, body_count * sizeof(Node *));
            body_stmts[0] = item_decl;
            if (user_body->kind == NODE_BLOCK) {
                for (int si = 0; si < user_body->block.stmt_count; si++)
                    body_stmts[1 + si] = user_body->block.stmts[si];
            } else {
                body_stmts[1] = user_body;
            }
            Node *for_body = new_node(p, NODE_BLOCK);
            for_body->block.stmts = body_stmts;
            for_body->block.stmt_count = body_count;
            n->for_stmt.body = for_body;

            /* Gap 31 fix (2026-04-27, Stage 2): snapshot collection.len into
             * a synthetic local BEFORE the loop, then use that local in the
             * cond instead of re-reading collection.len every iteration.
             * Without this, mutating collection.len/.ptr inside the loop
             * body silently changes the bound or pointer mid-iteration.
             *
             * Desugars to:
             *   {
             *       usize _zer_rlen = <collection>.len;
             *       for (usize _zer_ri = 0; _zer_ri < _zer_rlen;
             *            _zer_ri += 1) {
             *           T item = <collection>[_zer_ri];
             *           ... body ...
             *       }
             *   }
             */
            Node *len_snapshot = new_node(p, NODE_VAR_DECL);
            len_snapshot->var_decl.type = new_type_node(p, TYNODE_USIZE);
            len_snapshot->var_decl.name = "_zer_rlen";
            len_snapshot->var_decl.name_len = 9;
            len_snapshot->var_decl.is_synthetic = true;
            /* init = collection.len — fresh CLONE_COLLECTION + .len */
            Node *snap_len = new_node(p, NODE_FIELD);
            snap_len->field.object = CLONE_COLLECTION();
            snap_len->field.field_name = "len";
            snap_len->field.field_name_len = 3;
            len_snapshot->var_decl.init = snap_len;
            /* Replace cond's RHS — was `<collection>.len`, now `_zer_rlen` */
            Node *rlen_ref = new_node(p, NODE_IDENT);
            rlen_ref->ident.name = "_zer_rlen";
            rlen_ref->ident.name_len = 9;
            rlen_ref->ident.is_synthetic = true;   /* BUG-1099 */
            cond->binary.right = rlen_ref;
            /* Wrap [len_snapshot, n] in a BLOCK so they share scope */
            Node **wrap_stmts = (Node **)arena_alloc(p->arena, 2 * sizeof(Node *));
            wrap_stmts[0] = len_snapshot;
            wrap_stmts[1] = n;
            Node *wrap_block = new_node(p, NODE_BLOCK);
            wrap_block->block.stmts = wrap_stmts;
            wrap_block->block.stmt_count = 2;

            #undef CLONE_COLLECTION
            #undef MKREF_RI

            return wrap_block;
        }

        if (init_is_var_decl) {
            n->for_stmt.init = parse_var_decl(p, false, false, false);
        } else {
            n->for_stmt.init = parse_expression(p);
            consume(p, TOK_SEMICOLON, "expected ';' after for init");
        }
    } else {
        consume(p, TOK_SEMICOLON, "expected ';'");
    }

    /* condition */
    if (!check(p, TOK_SEMICOLON)) {
        n->for_stmt.cond = parse_expression(p);
    }
    consume(p, TOK_SEMICOLON, "expected ';' after for condition");

    /* step */
    if (!check(p, TOK_RPAREN)) {
        n->for_stmt.step = parse_expression(p);
    }
    consume(p, TOK_RPAREN, "expected ')' after for clauses");

    n->for_stmt.body = parse_block(p);
    return n;
}

static Node *parse_while_stmt(Parser *p) {
    Node *n = new_node(p, NODE_WHILE);
    consume(p, TOK_LPAREN, "expected '(' after 'while'");
    n->while_stmt.cond = parse_expression(p);
    consume(p, TOK_RPAREN, "expected ')' after while condition");
    n->while_stmt.body = parse_block(p);
    return n;
}

static Node *parse_switch_stmt(Parser *p) {
    Node *n = new_node(p, NODE_SWITCH);
    consume(p, TOK_LPAREN, "expected '(' after 'switch'");
    n->switch_stmt.expr = parse_expression(p);
    consume(p, TOK_RPAREN, "expected ')' after switch expression");
    consume(p, TOK_LBRACE, "expected '{'");

    SwitchArm stack_arms[32];
    SwitchArm *arms = stack_arms;
    int arm_cap = 32;
    int arm_count = 0;

    while (!check(p, TOK_RBRACE) && !check(p, TOK_EOF) && !p->oom) {
        Token before = p->current;
        if (arm_count >= arm_cap) {
            int new_cap = arm_cap * 2;
            SwitchArm *new_arms = (SwitchArm *)parser_alloc(p, new_cap * sizeof(SwitchArm));
            if (!new_arms) break;
            memcpy(new_arms, arms, arm_count * sizeof(SwitchArm));
            arms = new_arms;
            arm_cap = new_cap;
        }
        SwitchArm *arm = &arms[arm_count++];
        memset(arm, 0, sizeof(SwitchArm));
        arm->loc.line = p->current.line;

        if (match(p, TOK_DEFAULT)) {
            arm->is_default = true;
        } else {
            /* parse match values: .variant or value, possibly comma-separated */
            Node *stack_vals[16];
            Node **values = stack_vals;
            int val_cap = 16;
            int val_count = 0;
            do {
                if (val_count >= val_cap) {
                    int new_cap = val_cap * 2;
                    Node **new_vals = (Node **)parser_alloc(p, new_cap * sizeof(Node *));
                    if (!new_vals) break;
                    memcpy(new_vals, values, val_count * sizeof(Node *));
                    values = new_vals;
                    val_cap = new_cap;
                }
                if (match(p, TOK_DOT)) {
                    arm->is_enum_dot = true;
                    consume(p, TOK_IDENT, "expected variant name after '.'");
                    Node *v = new_node(p, NODE_IDENT);
                    v->ident.name = tok_text(&p->previous);
                    v->ident.name_len = tok_len(&p->previous);
                    values[val_count++] = v;
                } else {
                    values[val_count++] = parse_expression(p);
                }
            } while (match(p, TOK_COMMA) && !check(p, TOK_ARROW));

            arm->value_count = val_count;
            arm->values = (Node **)arena_alloc(p->arena, val_count * sizeof(Node *));
            memcpy(arm->values, values, val_count * sizeof(Node *));
        }

        consume(p, TOK_ARROW, "expected '=>' in switch arm");

        /* optional capture */
        parse_capture(p, &arm->capture_name, &arm->capture_name_len, &arm->capture_is_ptr);

        /* arm body — block or single expression + comma */
        if (check(p, TOK_LBRACE)) {
            arm->body = parse_block(p);
            match(p, TOK_COMMA); /* optional trailing comma after block */
        } else {
            Node *expr = parse_expression(p);
            /* wrap in expr_stmt */
            Node *stmt = new_node(p, NODE_EXPR_STMT);
            stmt->expr_stmt.expr = expr;
            arm->body = stmt;
            consume(p, TOK_COMMA, "expected ',' after switch arm expression");
        }
        if (p->current.start == before.start && p->current.type == before.type) {
            advance(p);
        }
    }

    consume(p, TOK_RBRACE, "expected '}'");

    n->switch_stmt.arm_count = arm_count;
    if (arm_count > 0) {
        n->switch_stmt.arms = (SwitchArm *)arena_alloc(p->arena, arm_count * sizeof(SwitchArm));
        memcpy(n->switch_stmt.arms, arms, arm_count * sizeof(SwitchArm));
    }
    return n;
}

static Node *parse_statement(Parser *p) {
    /* block */
    if (check(p, TOK_LBRACE))
        return parse_block(p);

    /* comptime if — compile-time conditional */
    if (check(p, TOK_COMPTIME)) {
        advance(p);
        if (!match(p, TOK_IF)) {
            error_at(p, &p->previous, "expected 'if' after 'comptime' in statement");
        }
        Node *n = parse_if_stmt(p);
        n->if_stmt.is_comptime = true;
        return n;
    }

    /* if */
    if (match(p, TOK_IF))
        return parse_if_stmt(p);

    /* for */
    if (match(p, TOK_FOR))
        return parse_for_stmt(p);

    /* while */
    if (match(p, TOK_WHILE))
        return parse_while_stmt(p);

    /* do-while */
    if (match(p, TOK_DO)) {
        Node *n = new_node(p, NODE_DO_WHILE);
        n->while_stmt.body = parse_block(p);
        consume(p, TOK_WHILE, "expected 'while' after do body");
        consume(p, TOK_LPAREN, "expected '(' after 'while'");
        n->while_stmt.cond = parse_expression(p);
        consume(p, TOK_RPAREN, "expected ')' after do-while condition");
        consume(p, TOK_SEMICOLON, "expected ';' after do-while");
        return n;
    }

    /* switch */
    if (match(p, TOK_SWITCH))
        return parse_switch_stmt(p);

    /* return */
    if (match(p, TOK_RETURN)) {
        Node *n = new_node(p, NODE_RETURN);
        if (!check(p, TOK_SEMICOLON)) {
            n->ret.expr = parse_expression(p);
        }
        consume(p, TOK_SEMICOLON, "expected ';' after return");
        return n;
    }

    /* goto label; */
    if (match(p, TOK_GOTO)) {
        Node *n = new_node(p, NODE_GOTO);
        if (check(p, TOK_IDENT)) {
            n->goto_stmt.label = p->current.start;
            n->goto_stmt.label_len = p->current.length;
            advance(p);
        } else {
            error(p, "expected label name after 'goto'");
        }
        consume(p, TOK_SEMICOLON, "expected ';' after goto");
        return n;
    }

    /* yield; — pause async coroutine */
    if (check(p, TOK_IDENT) && p->current.length == 5 &&
        memcmp(p->current.start, "yield", 5) == 0) {
        advance(p);
        Node *n = new_node(p, NODE_YIELD);
        consume(p, TOK_SEMICOLON, "expected ';' after yield");
        return n;
    }

    /* await expr; — yield until condition is true */
    if (check(p, TOK_IDENT) && p->current.length == 5 &&
        memcmp(p->current.start, "await", 5) == 0) {
        advance(p);
        Node *n = new_node(p, NODE_AWAIT);
        n->await_stmt.cond = parse_expression(p);
        consume(p, TOK_SEMICOLON, "expected ';' after await expression");
        return n;
    }

    /* ThreadHandle name = spawn func(args); — scoped spawn with join handle.
     * Detected by ident "ThreadHandle" at statement position. */
    if (check(p, TOK_IDENT) && p->current.length == 12 &&
        memcmp(p->current.start, "ThreadHandle", 12) == 0) {
        advance(p); /* consume "ThreadHandle" */
        if (!check(p, TOK_IDENT)) {
            error(p, "expected variable name after 'ThreadHandle'");
            return new_node(p, NODE_BREAK);
        }
        const char *hname = p->current.start;
        size_t hlen = p->current.length;
        advance(p);
        consume(p, TOK_EQ, "expected '=' after ThreadHandle variable name");
        /* now expect 'spawn' */
        if (!check(p, TOK_IDENT) || p->current.length != 5 ||
            memcmp(p->current.start, "spawn", 5) != 0) {
            error(p, "expected 'spawn' after 'ThreadHandle name ='");
            return new_node(p, NODE_BREAK);
        }
        advance(p); /* consume "spawn" */
        Node *n = new_node(p, NODE_SPAWN);
        n->spawn_stmt.handle_name = hname;
        n->spawn_stmt.handle_name_len = hlen;
        if (!check(p, TOK_IDENT)) {
            error(p, "expected function name after 'spawn'");
            return n;
        }
        n->spawn_stmt.func_name = p->current.start;
        n->spawn_stmt.func_name_len = p->current.length;
        advance(p);
        consume(p, TOK_LPAREN, "expected '(' after spawn function name");
        Node **args = NULL; int arg_count = 0; int arg_cap = 0;
        while (!check(p, TOK_RPAREN) && !check(p, TOK_EOF)) {
            if (arg_count > 0) consume(p, TOK_COMMA, "expected ',' between spawn arguments");
            Node *arg = parse_expression(p);
            if (arg_count >= arg_cap) {
                int new_cap = arg_cap < 4 ? 4 : arg_cap * 2;
                Node **new_args = arena_alloc(p->arena, new_cap * sizeof(Node *));
                if (args) memcpy(new_args, args, arg_count * sizeof(Node *));
                args = new_args; arg_cap = new_cap;
            }
            args[arg_count++] = arg;
        }
        consume(p, TOK_RPAREN, "expected ')' after spawn arguments");
        consume(p, TOK_SEMICOLON, "expected ';' after spawn");
        n->spawn_stmt.args = args;
        n->spawn_stmt.arg_count = arg_count;
        return n;
    }

    /* spawn func(args); — fire-and-forget contextual keyword.
     * Detected by ident "spawn" at statement position followed by IDENT + LPAREN. */
    if (check(p, TOK_IDENT) && p->current.length == 5 &&
        memcmp(p->current.start, "spawn", 5) == 0) {
        advance(p); /* consume "spawn" ident */
        Node *n = new_node(p, NODE_SPAWN);
        n->spawn_stmt.handle_name = NULL; /* fire-and-forget */
        if (!check(p, TOK_IDENT)) {
            error(p, "expected function name after 'spawn'");
            return n;
        }
        n->spawn_stmt.func_name = p->current.start;
        n->spawn_stmt.func_name_len = p->current.length;
        advance(p);
        consume(p, TOK_LPAREN, "expected '(' after spawn function name");
        /* parse args */
        Node **args = NULL;
        int arg_count = 0;
        int arg_cap = 0;
        while (!check(p, TOK_RPAREN) && !check(p, TOK_EOF)) {
            if (arg_count > 0) consume(p, TOK_COMMA, "expected ',' between spawn arguments");
            Node *arg = parse_expression(p);
            if (arg_count >= arg_cap) {
                int new_cap = arg_cap < 4 ? 4 : arg_cap * 2;
                Node **new_args = arena_alloc(p->arena, new_cap * sizeof(Node *));
                if (args) memcpy(new_args, args, arg_count * sizeof(Node *));
                args = new_args;
                arg_cap = new_cap;
            }
            args[arg_count++] = arg;
        }
        consume(p, TOK_RPAREN, "expected ')' after spawn arguments");
        consume(p, TOK_SEMICOLON, "expected ';' after spawn");
        n->spawn_stmt.args = args;
        n->spawn_stmt.arg_count = arg_count;
        return n;
    }

    /* label: (identifier followed by colon at statement position) */
    if (check(p, TOK_IDENT) && p->current.length > 0) {
        /* peek ahead for colon */
        Scanner saved_scanner = *p->scanner;
        Token saved_cur = p->current;
        Token saved_prev = p->previous;
        bool saved_panic = p->panic_mode;
        advance(p);
        if (check(p, TOK_COLON)) {
            /* it's a label */
            advance(p); /* consume colon */
            Node *n = new_node(p, NODE_LABEL);
            n->label_stmt.name = saved_cur.start;
            n->label_stmt.name_len = saved_cur.length;
            return n;
        }
        /* not a label — restore and fall through */
        *p->scanner = saved_scanner;
        p->current = saved_cur;
        p->previous = saved_prev;
        p->panic_mode = saved_panic;
    }

    /* break */
    if (match(p, TOK_BREAK)) {
        Node *n = new_node(p, NODE_BREAK);
        consume(p, TOK_SEMICOLON, "expected ';' after break");
        return n;
    }

    /* continue */
    if (match(p, TOK_CONTINUE)) {
        Node *n = new_node(p, NODE_CONTINUE);
        consume(p, TOK_SEMICOLON, "expected ';' after continue");
        return n;
    }

    /* static_assert */
    if (match(p, TOK_STATIC_ASSERT)) {
        Node *n = new_node(p, NODE_STATIC_ASSERT);
        consume(p, TOK_LPAREN, "expected '(' after static_assert");
        n->static_assert_stmt.cond = parse_expression(p);
        n->static_assert_stmt.message = NULL;
        n->static_assert_stmt.message_len = 0;
        if (match(p, TOK_COMMA)) {
            if (p->current.type == TOK_STRING) {
                n->static_assert_stmt.message = p->current.start + 1;
                n->static_assert_stmt.message_len = p->current.length > 2 ? p->current.length - 2 : 0;
                advance(p);
            }
        }
        consume(p, TOK_RPAREN, "expected ')' after static_assert");
        consume(p, TOK_SEMICOLON, "expected ';' after static_assert");
        return n;
    }

    /* defer */
    if (match(p, TOK_DEFER)) {
        Node *n = new_node(p, NODE_DEFER);
        if (check(p, TOK_LBRACE)) {
            n->defer.body = parse_block(p);
        } else {
            /* defer single_statement; */
            Node *expr = parse_expression(p);
            consume(p, TOK_SEMICOLON, "expected ';' after defer statement");
            Node *stmt = new_node(p, NODE_EXPR_STMT);
            stmt->expr_stmt.expr = expr;
            /* BUG-1156: wrap in a BLOCK, exactly as `defer { stmt; }`. The
             * per-statement machinery (shared-struct auto-lock in the IR block
             * loop, the same-statement two-lock deadlock check, the shared(rw)
             * re-entry check) iterates a block's statements, so a bare
             * NODE_EXPR_STMT body was never seen: `defer c.n += 1;` on a
             * shared struct ran with NO lock (lost updates under two threads)
             * while the braced spelling locked. One spelling, one AST. */
            Node *blk = new_node(p, NODE_BLOCK);
            blk->block.stmts = (Node **)arena_alloc(p->arena, sizeof(Node *));
            blk->block.stmts[0] = stmt;
            blk->block.stmt_count = 1;
            n->defer.body = blk;
        }
        return n;
    }

    /* @critical { body } — interrupt-disabled block */
    if (check(p, TOK_AT)) {
        Scanner saved_s = *p->scanner;
        Token saved_c = p->current;
        Token saved_p2 = p->previous;
        advance(p); /* consume @ */
        if (check(p, TOK_IDENT) && p->current.length == 8 &&
            memcmp(p->current.start, "critical", 8) == 0) {
            advance(p); /* consume "critical" */
            Node *n = new_node(p, NODE_CRITICAL);
            n->critical.body = parse_block(p);
            return n;
        }
        if (check(p, TOK_IDENT) && p->current.length == 4 &&
            memcmp(p->current.start, "once", 4) == 0) {
            advance(p); /* consume "once" */
            Node *n = new_node(p, NODE_ONCE);
            n->once.body = parse_block(p);
            return n;
        }
        /* not @critical/@once — restore and fall through to expression parser */
        *p->scanner = saved_s;
        p->current = saved_c;
        p->previous = saved_p2;
    }

    /* `asm(...)` or `asm { ... }` — inline assembly. Two forms:
     *
     * INLINE (legacy, default since 2026-04-25 rename from `unsafe asm`):
     *   asm("nop");
     *   asm("..." : "=r"(out) : "r"(in) : "memory");
     *   Safety: structural via `zer_asm_allowed_in_context(in_naked)` (Phase 1).
     *   Bypass lexer — scan raw source for matching ) because ':' is not ZER token.
     *
     * STRUCTURED (D-Alpha-7.5 H1+H3, added 2026-04-25, Session A scope):
     *   asm {
     *       instructions: "tdcall"
     *       safety: "Intel TDX vp_info per TDX Spec v1.0 §7.2.2"
     *   }
     *   Safety: same structural rule + mandatory safety: string >= 30 chars (S4).
     *   Future (B+): inputs/outputs/clobbers blocks for typed operand binding.
     *   Both forms produce same NODE_ASM, distinguished by `is_structured` flag.
     *
     * Discriminator: after consuming `asm`, peek next: `(` = inline, `{` = structured. */
    if (check(p, TOK_ASM)) {
        advance(p); /* consume `asm` */

        /* STRUCTURED form: asm { ... } */
        if (check(p, TOK_LBRACE)) {
            advance(p); /* consume `{` */
            Node *n = new_node(p, NODE_ASM);
            n->asm_stmt.is_structured = 1;
            n->asm_stmt.instructions = NULL;
            n->asm_stmt.instructions_len = 0;
            n->asm_stmt.safety = NULL;
            n->asm_stmt.safety_len = 0;
            n->asm_stmt.inputs = NULL;
            n->asm_stmt.input_count = 0;
            n->asm_stmt.outputs = NULL;
            n->asm_stmt.output_count = 0;
            n->asm_stmt.clobbers = NULL;
            n->asm_stmt.clobber_count = 0;

            /* Stack-first dynamic buffers for operand arrays (CLAUDE.md rule #7). */
            AsmOperand stk_inputs[8], stk_outputs[8], stk_clobbers[8];
            AsmOperand *inputs = stk_inputs;
            AsmOperand *outputs = stk_outputs;
            AsmOperand *clobbers = stk_clobbers;
            int in_cap = 8, out_cap = 8, cl_cap = 8;
            int in_n = 0, out_n = 0, cl_n = 0;
            bool inputs_heap = false, outputs_heap = false, clobbers_heap = false;

            /* Parse key: value pairs until `}`. */
            while (!check(p, TOK_RBRACE) && !check(p, TOK_EOF)) {
                if (!check(p, TOK_IDENT)) {
                    error_at(p, &p->current,
                        "expected key (instructions:/safety:/inputs:/outputs:/clobbers:) inside asm block");
                    advance(p);
                    continue;
                }
                Token key = p->current;
                advance(p);
                consume(p, TOK_COLON, "expected ':' after asm block key");

                if (key.length == 12 && memcmp(key.start, "instructions", 12) == 0) {
                    if (!check(p, TOK_STRING)) {
                        error_at(p, &p->current, "expected string literal after 'instructions:'");
                    } else {
                        n->asm_stmt.instructions = p->current.start + 1;
                        n->asm_stmt.instructions_len = p->current.length - 2;
                        advance(p);
                    }
                } else if (key.length == 6 && memcmp(key.start, "safety", 6) == 0) {
                    if (!check(p, TOK_STRING)) {
                        error_at(p, &p->current, "expected string literal after 'safety:'");
                    } else {
                        n->asm_stmt.safety = p->current.start + 1;
                        n->asm_stmt.safety_len = p->current.length - 2;
                        advance(p);
                    }
                } else if ((key.length == 6 && memcmp(key.start, "inputs", 6) == 0) ||
                           (key.length == 7 && memcmp(key.start, "outputs", 7) == 0)) {
                    /* inputs:  { "reg" = expr, "reg" = expr, ... }
                     * outputs: { "reg" = lvalue, ... }    — same parser, semantics differ in checker */
                    bool is_outputs = (key.length == 7);
                    consume(p, TOK_LBRACE, is_outputs
                        ? "expected '{' to open outputs block"
                        : "expected '{' to open inputs block");
                    while (!check(p, TOK_RBRACE) && !check(p, TOK_EOF)) {
                        if (!check(p, TOK_STRING)) {
                            error_at(p, &p->current,
                                "expected register name string (e.g., \"rax\") in operand binding");
                            advance(p);
                            continue;
                        }
                        AsmOperand op;
                        op.reg_name = p->current.start + 1;
                        op.reg_name_len = p->current.length - 2;
                        op.loc.line = p->current.line;
                        advance(p); /* consume register name string */
                        consume(p, TOK_EQ, "expected '=' between register and operand value");
                        op.expr = parse_expression(p);

                        /* Add to appropriate array — grow if needed. */
                        AsmOperand **arr = is_outputs ? &outputs : &inputs;
                        int *cap = is_outputs ? &out_cap : &in_cap;
                        int *cnt = is_outputs ? &out_n : &in_n;
                        bool *heap = is_outputs ? &outputs_heap : &inputs_heap;
                        AsmOperand *stk = is_outputs ? stk_outputs : stk_inputs;
                        if (*cnt >= *cap) {
                            int new_cap = *cap * 2;
                            AsmOperand *new_arr = (AsmOperand *)parser_alloc(p, new_cap * sizeof(AsmOperand));
                            if (!new_arr) break;
                            memcpy(new_arr, *arr, *cnt * sizeof(AsmOperand));
                            *arr = new_arr;
                            *cap = new_cap;
                            *heap = true;
                            (void)stk;
                        }
                        (*arr)[(*cnt)++] = op;
                        if (!match(p, TOK_COMMA)) break;
                    }
                    consume(p, TOK_RBRACE, is_outputs
                        ? "expected '}' to close outputs block"
                        : "expected '}' to close inputs block");
                } else if (key.length == 8 && memcmp(key.start, "clobbers", 8) == 0) {
                    /* clobbers: ["rdx", "memory", "cc"] */
                    consume(p, TOK_LBRACKET, "expected '[' to open clobbers list");
                    while (!check(p, TOK_RBRACKET) && !check(p, TOK_EOF)) {
                        if (!check(p, TOK_STRING)) {
                            error_at(p, &p->current,
                                "expected register name string in clobbers list (e.g., \"memory\")");
                            advance(p);
                            continue;
                        }
                        AsmOperand op;
                        op.reg_name = p->current.start + 1;
                        op.reg_name_len = p->current.length - 2;
                        op.expr = NULL;
                        op.loc.line = p->current.line;
                        advance(p); /* consume name */
                        if (cl_n >= cl_cap) {
                            int new_cap = cl_cap * 2;
                            AsmOperand *new_arr = (AsmOperand *)parser_alloc(p, new_cap * sizeof(AsmOperand));
                            if (!new_arr) break;
                            memcpy(new_arr, clobbers, cl_n * sizeof(AsmOperand));
                            clobbers = new_arr;
                            cl_cap = new_cap;
                            clobbers_heap = true;
                        }
                        clobbers[cl_n++] = op;
                        if (!match(p, TOK_COMMA)) break;
                    }
                    consume(p, TOK_RBRACKET, "expected ']' to close clobbers list");
                } else {
                    error_at(p, &key,
                        "unknown asm block key — expected 'instructions:', 'safety:', 'inputs:', 'outputs:', or 'clobbers:'");
                    while (!check(p, TOK_RBRACE) && !check(p, TOK_IDENT) && !check(p, TOK_EOF))
                        advance(p);
                }
            }
            consume(p, TOK_RBRACE, "expected '}' to close asm block");

            /* Move final arrays to permanent arena storage. */
            if (in_n > 0) {
                n->asm_stmt.inputs = (AsmOperand *)arena_alloc(p->arena, in_n * sizeof(AsmOperand));
                memcpy(n->asm_stmt.inputs, inputs, in_n * sizeof(AsmOperand));
                n->asm_stmt.input_count = in_n;
            }
            if (out_n > 0) {
                n->asm_stmt.outputs = (AsmOperand *)arena_alloc(p->arena, out_n * sizeof(AsmOperand));
                memcpy(n->asm_stmt.outputs, outputs, out_n * sizeof(AsmOperand));
                n->asm_stmt.output_count = out_n;
            }
            if (cl_n > 0) {
                n->asm_stmt.clobbers = (AsmOperand *)arena_alloc(p->arena, cl_n * sizeof(AsmOperand));
                memcpy(n->asm_stmt.clobbers, clobbers, cl_n * sizeof(AsmOperand));
                n->asm_stmt.clobber_count = cl_n;
            }
            (void)inputs_heap; (void)outputs_heap; (void)clobbers_heap;
            return n;
        }

        /* INLINE form: asm("...") */
        consume(p, TOK_LPAREN, "expected '(' or '{' after 'asm'");
        /* scan raw source from current position to find matching ) */
        const char *start = p->current.start;
        const char *src = start;
        int depth = 1;
        /* BUG-1387: every step checks for the terminator BEFORE moving past it
         * — a quote or a trailing backslash at end of file used to step over the
         * NUL and read past the source buffer (ASan heap-buffer-overflow). */
        while (*src && depth > 0) {
            if (*src == '(') depth++;
            else if (*src == ')') { depth--; if (depth == 0) break; }
            else if (*src == '"' || *src == '\'') {
                char q = *src++;
                while (*src && *src != q) {
                    if (*src == '\\' && src[1]) src++;
                    src++;
                }
                if (!*src) break;
            }
            src++;
        }
        if (!*src) {
            error_at(p, &p->current, "unterminated 'asm(' — no closing ')'");
            p->scanner->pos = (size_t)(src - p->scanner->source);   /* at the NUL */
            p->current = next_token(p->scanner);                     /* EOF */
            Node *bad = new_node(p, NODE_ASM);
            bad->asm_stmt.code = start;
            bad->asm_stmt.code_len = 0;
            return bad;
        }
        Node *n = new_node(p, NODE_ASM);
        n->asm_stmt.is_structured = 0;
        n->asm_stmt.code = start;
        n->asm_stmt.code_len = (size_t)(src - start);
        n->asm_stmt.instructions = NULL;
        n->asm_stmt.instructions_len = 0;
        n->asm_stmt.safety = NULL;
        n->asm_stmt.safety_len = 0;
        /* advance scanner past the raw content + closing ) */
        p->scanner->pos = (size_t)(src + 1 - p->scanner->source); /* past ) */
        /* re-lex current token to sync parser state */
        p->current = next_token(p->scanner);
        consume(p, TOK_SEMICOLON, "expected ';' after asm");
        return n;
    }

    /* const / static / volatile — modifiers before var decl */
    if (check(p, TOK_CONST) || check(p, TOK_STATIC) || check(p, TOK_VOLATILE)) {
        bool is_const = false, is_static = false, is_volatile = false;
        while (check(p, TOK_CONST) || check(p, TOK_STATIC) || check(p, TOK_VOLATILE)) {
            if (match(p, TOK_CONST)) is_const = true;
            else if (match(p, TOK_STATIC)) is_static = true;
            else if (match(p, TOK_VOLATILE)) is_volatile = true;
        }
        return parse_var_decl(p, is_const, is_static, is_volatile);
    }

    /* Detect variable declaration vs expression statement.
     * Instead of speculatively calling parse_type() (which allocates AST nodes
     * and requires error suppression), use lightweight token scanning.
     *
     * A var decl starts with a type followed by an identifier name:
     *   Type Name ...     where Type can be:
     *     keyword         u32, bool, void, etc. (already handled above for const/static/volatile)
     *     Ident           user-defined type (Task, Config)
     *     Ident[N]        array type (Task[10])
     *     *Type           pointer (*Task, **u32)
     *     ?Type           optional (?u32, ?*Task)
     *     []Type          slice ([]u8)
     *     Type(*name)(...)  function pointer
     *
     * For TOK_IDENT specifically (the ambiguous case), we scan forward:
     *   IDENT IDENT          → var decl (Task t)
     *   IDENT [expr] IDENT   → array var decl (Task[10] t)
     *   IDENT (              → could be func ptr decl or call expr
     *   IDENT anything_else  → expression statement
     *
     * For non-IDENT type tokens (*, ?, []), these unambiguously start types,
     * so we still use the speculative parse for those.
     */
    if (is_type_token(p->current.type)) {
        bool is_var = false;

        if (p->current.type == TOK_IDENT) {
            /* Lightweight lookahead for IDENT-starting statements.
             * No AST allocation, no error suppression needed. */
            Scanner saved_scanner = *p->scanner;
            Token saved_cur = p->current;
            Token saved_prev = p->previous;

            advance(p); /* consume the type name */

            if (check(p, TOK_IDENT)) {
                /* IDENT IDENT → definitely a var decl (Task t) */
                is_var = true;
            } else if (check(p, TOK_LBRACKET)) {
                /* IDENT [ — could be array type (Task[10] t) or index (arr[0]).
                 * Scan past balanced brackets (and multi-dim [N][M]), check if followed by IDENT. */
                do {
                    advance(p); /* consume [ */
                    int depth = 1;
                    while (depth > 0 && !check(p, TOK_EOF)) {
                        if (check(p, TOK_LBRACKET)) depth++;
                        else if (check(p, TOK_RBRACKET)) depth--;
                        advance(p);
                    }
                } while (check(p, TOK_LBRACKET)); /* multi-dim: scan next [M] */
                /* after all ] — if IDENT follows, it's an array var decl */
                is_var = check(p, TOK_IDENT);
            } else if (check(p, TOK_LPAREN)) {
                /* IDENT ( — could be func ptr type, container type, or function call.
                 * Peek: ( * means function pointer declaration.
                 * ( TypeToken ) IDENT means container instantiation: Stack(u32) s; */
                /* BUG-1306: the full declarator shape (is_func_ptr_start) — a bare
                 * `( *` peek took the call `add(*p);` for a declaration. */
                bool fp_decl = is_func_ptr_start(p);
                Scanner saved2 = *p->scanner;
                Token saved2_cur = p->current;
                advance(p); /* consume ( */
                if (fp_decl) {
                    is_var = true; /* function pointer decl */
                } else if (check(p, TOK_STAR)) {
                    is_var = false;   /* a call whose argument is a dereference */
                } else if (is_type_token(p->current.type)) {
                    /* Could be container: Stack(u32) varname
                     * Skip past type + ) and check if IDENT follows */
                    bool sv_err = p->had_error;
                    bool sv_pan = p->panic_mode;
                    p->had_error = false;
                    p->panic_mode = true;
                    parse_type(p);
                    if (!p->had_error && check(p, TOK_RPAREN)) {
                        advance(p); /* consume ) */
                        /* BUG-1537: an ARRAY of a container stamp —
                         * `Box(u32)[3] arr;` — was a parse error locally
                         * (a global was fine): skip the dimensions first. */
                        while (check(p, TOK_LBRACKET)) {
                            int depth = 0;
                            do {
                                if (check(p, TOK_LBRACKET)) depth++;
                                else if (check(p, TOK_RBRACKET)) depth--;
                                if (check(p, TOK_EOF)) break;
                                advance(p);
                            } while (depth > 0);
                        }
                        is_var = check(p, TOK_IDENT);
                    }
                    p->had_error = sv_err;
                    p->panic_mode = sv_pan;
                }
                *p->scanner = saved2;
                p->current = saved2_cur;
            }

            /* restore scanner state */
            *p->scanner = saved_scanner;
            p->current = saved_cur;
            p->previous = saved_prev;
        } else {
            /* Non-IDENT type token (*, ?, [], keyword) — unambiguously a type.
             * Use speculative parse for complex types like ?*Task or []u8. */
            Scanner saved_scanner = *p->scanner;
            Token saved_cur = p->current;
            Token saved_prev = p->previous;
            bool saved_error = p->had_error;
            bool saved_panic = p->panic_mode;

            p->had_error = false;
            p->panic_mode = true;

            TypeNode *try_type = parse_type(p);
            (void)try_type;

            /* BUG-1306: the one declarator-shape query (RF10), not a second
             * `( *` peek — that accepted `add(*p);` as a declaration. */
            bool is_func_ptr = !p->had_error && is_func_ptr_start(p);
            is_var = !p->had_error && (check(p, TOK_IDENT) || is_func_ptr);

            *p->scanner = saved_scanner;
            p->current = saved_cur;
            p->previous = saved_prev;
            p->had_error = saved_error;
            p->panic_mode = saved_panic;
        }

        if (is_var) {
            return parse_var_decl(p, false, false, false);
        }
    }

    /* expression statement */
    Node *expr = parse_expression(p);

    /* check if this was actually a var decl: Type name ... */
    /* this handles: Task t; or ?*Task maybe; */
    /* TODO: improve heuristic for user-defined type names */

    consume(p, TOK_SEMICOLON, "expected ';' after expression");
    Node *n = new_node(p, NODE_EXPR_STMT);
    n->expr_stmt.expr = expr;
    return n;
}

/* ================================================================
 * TOP-LEVEL DECLARATION PARSING
 * ================================================================ */

static Node *parse_struct_decl(Parser *p, bool is_packed) {
    consume(p, TOK_IDENT, "expected struct name");
    Node *n = new_node(p, NODE_STRUCT_DECL);
    n->struct_decl.name = tok_text(&p->previous);
    n->struct_decl.name_len = tok_len(&p->previous);
    n->struct_decl.is_packed = is_packed;

    consume(p, TOK_LBRACE, "expected '{' after struct name");

    FieldDecl stack_fields[32];
    FieldDecl *fields = stack_fields;
    int field_cap = 32;
    int count = 0;

    while (!check(p, TOK_RBRACE) && !check(p, TOK_EOF) && !p->oom) {
        Token before = p->current;
        if (count >= field_cap) {
            int new_cap = field_cap * 2;
            FieldDecl *new_fields = (FieldDecl *)parser_alloc(p, new_cap * sizeof(FieldDecl));
            if (!new_fields) break;
            memcpy(new_fields, fields, count * sizeof(FieldDecl));
            fields = new_fields;
            field_cap = new_cap;
        }
        FieldDecl *f = &fields[count++];
        memset(f, 0, sizeof(FieldDecl));
        f->loc.line = p->current.line;

        f->is_keep = match(p, TOK_KEEP);
        TypeNode *type = parse_type(p);

        /* function pointer field: rettype (*name)(params...) */
        if (is_func_ptr_start(p)) {
            advance(p); /* consume '(' */
            advance(p); /* consume '*' */
            const char *fname = NULL;
            size_t fname_len = 0;
            type = parse_funcptr_with_opt(p, type, &fname, &fname_len, false);
            f->type = type;
            f->name = fname;
            f->name_len = fname_len;
            if (!fname) error(p, "expected name in function pointer field");
            consume(p, TOK_SEMICOLON, "expected ';' after field");
            continue;
        }

        f->type = type;
        consume(p, TOK_IDENT, "expected field name");
        f->name = tok_text(&p->previous);
        f->name_len = tok_len(&p->previous);
        consume(p, TOK_SEMICOLON, "expected ';' after field");
        if (p->current.start == before.start && p->current.type == before.type) {
            advance(p);
        }
    }

    consume(p, TOK_RBRACE, "expected '}' after struct body");

    n->struct_decl.field_count = count;
    if (count > 0) {
        n->struct_decl.fields = (FieldDecl *)arena_alloc(p->arena, count * sizeof(FieldDecl));
        memcpy(n->struct_decl.fields, fields, count * sizeof(FieldDecl));
    }
    return n;
}

static Node *parse_enum_decl(Parser *p) {
    consume(p, TOK_IDENT, "expected enum name");
    Node *n = new_node(p, NODE_ENUM_DECL);
    n->enum_decl.name = tok_text(&p->previous);
    n->enum_decl.name_len = tok_len(&p->previous);

    consume(p, TOK_LBRACE, "expected '{' after enum name");

    EnumVariant stack_variants[64];
    EnumVariant *variants = stack_variants;
    int var_cap = 64;
    int count = 0;

    while (!check(p, TOK_RBRACE) && !check(p, TOK_EOF) && !p->oom) {
        if (count >= var_cap) {
            int new_cap = var_cap * 2;
            EnumVariant *new_v = (EnumVariant *)parser_alloc(p, new_cap * sizeof(EnumVariant));
            if (!new_v) break;
            memcpy(new_v, variants, count * sizeof(EnumVariant));
            variants = new_v;
            var_cap = new_cap;
        }
        Token before = p->current;
        EnumVariant *v = &variants[count++];
        memset(v, 0, sizeof(EnumVariant));
        v->loc.line = p->current.line;

        consume(p, TOK_IDENT, "expected variant name");
        v->name = tok_text(&p->previous);
        v->name_len = tok_len(&p->previous);

        if (match(p, TOK_EQ)) {
            v->value = parse_expression(p);
        }

        match(p, TOK_COMMA); /* optional comma */
        if (p->current.start == before.start && p->current.type == before.type) {
            advance(p); /* skip stuck token */
        }
    }

    consume(p, TOK_RBRACE, "expected '}' after enum body");

    n->enum_decl.variant_count = count;
    if (count > 0) {
        n->enum_decl.variants = (EnumVariant *)arena_alloc(p->arena, count * sizeof(EnumVariant));
        memcpy(n->enum_decl.variants, variants, count * sizeof(EnumVariant));
    }
    return n;
}

static Node *parse_union_decl(Parser *p) {
    consume(p, TOK_IDENT, "expected union name");
    Node *n = new_node(p, NODE_UNION_DECL);
    n->union_decl.name = tok_text(&p->previous);
    n->union_decl.name_len = tok_len(&p->previous);

    consume(p, TOK_LBRACE, "expected '{' after union name");

    UnionVariant stack_uvariants[32];
    UnionVariant *variants = stack_uvariants;
    int uvar_cap = 32;
    int count = 0;

    while (!check(p, TOK_RBRACE) && !check(p, TOK_EOF) && !p->oom) {
        Token before = p->current;
        if (count >= uvar_cap) {
            int new_cap = uvar_cap * 2;
            UnionVariant *new_v = (UnionVariant *)parser_alloc(p, new_cap * sizeof(UnionVariant));
            if (!new_v) break;
            memcpy(new_v, variants, count * sizeof(UnionVariant));
            variants = new_v;
            uvar_cap = new_cap;
        }
        UnionVariant *v = &variants[count++];
        memset(v, 0, sizeof(UnionVariant));
        v->loc.line = p->current.line;

        v->type = parse_type(p);
        consume(p, TOK_IDENT, "expected variant name");
        v->name = tok_text(&p->previous);
        v->name_len = tok_len(&p->previous);
        consume(p, TOK_SEMICOLON, "expected ';' after union variant");
        if (p->current.start == before.start && p->current.type == before.type) {
            advance(p);
        }
    }

    consume(p, TOK_RBRACE, "expected '}' after union body");

    n->union_decl.variant_count = count;
    if (count > 0) {
        n->union_decl.variants = (UnionVariant *)arena_alloc(p->arena, count * sizeof(UnionVariant));
        memcpy(n->union_decl.variants, variants, count * sizeof(UnionVariant));
    }
    return n;
}

/* parse function or global variable declaration */
static Node *parse_func_or_var(Parser *p, bool is_static) {
    TypeNode *type = parse_type(p);

    /* function pointer declaration: type (*name)(params...) */
    if (is_func_ptr_start(p)) {
        advance(p); /* consume '(' */
        advance(p); /* consume '*' */
        {
            const char *fpname = NULL;
            size_t fpname_len = 0;
            TypeNode *fp_type = parse_funcptr_with_opt(p, type, &fpname, &fpname_len, false);
            if (!fpname) {
                error(p, "expected name in function pointer declaration");
                return new_node(p, NODE_VAR_DECL);
            }
            Node *n = new_node(p, NODE_GLOBAL_VAR);
            n->var_decl.type = fp_type;
            n->var_decl.name = fpname;
            n->var_decl.name_len = fpname_len;
            n->var_decl.is_static = is_static;
            if (match(p, TOK_EQ)) {
                n->var_decl.init = parse_expression(p);
            }
            consume(p, TOK_SEMICOLON, "expected ';' after function pointer declaration");
            return n;
        }
    }

    consume(p, TOK_IDENT, "expected name");
    const char *name = tok_text(&p->previous);
    size_t name_len = tok_len(&p->previous);

    /* function declaration: type name(...) { ... } */
    if (match(p, TOK_LPAREN)) {
        Node *n = new_node(p, NODE_FUNC_DECL);
        n->func_decl.return_type = type;
        n->func_decl.name = name;
        n->func_decl.name_len = name_len;
        n->func_decl.is_static = is_static;

        ParamDecl stack_params[16];
        ParamDecl *params = stack_params;
        int param_cap = 16;
        int param_count = 0;
        bool is_variadic = false;

        if (!check(p, TOK_RPAREN)) {
            do {
                /* C-interop variadic: '...' must be the final parameter and
                 * needs at least one named parameter before it. Restricted to
                 * bodyless extern declarations below — ZER functions cannot
                 * read untyped varargs (the unchecked-boundary ban). */
                if (match(p, TOK_ELLIPSIS)) {
                    if (param_count == 0)
                        error(p, "'...' requires at least one named parameter before it");
                    is_variadic = true;
                    break;
                }
                if (param_count >= param_cap) {
                    int new_cap = param_cap * 2;
                    ParamDecl *new_p = (ParamDecl *)parser_alloc(p, new_cap * sizeof(ParamDecl));
                    if (!new_p) break;
                    memcpy(new_p, params, param_count * sizeof(ParamDecl));
                    params = new_p;
                    param_cap = new_cap;
                }
                ParamDecl *param = &params[param_count++];
                memset(param, 0, sizeof(ParamDecl));
                param->loc.line = p->current.line;
                param->is_keep = match(p, TOK_KEEP);
                param->type = parse_type(p);

                /* function pointer parameter: rettype (*name)(params...) */
                if (is_func_ptr_start(p)) {
                    advance(p); /* consume '(' */
                    advance(p); /* consume '*' */
                    const char *fpname = NULL;
                    size_t fpname_len = 0;
                    param->type = parse_funcptr_with_opt(p, param->type, &fpname, &fpname_len, false);
                    param->name = fpname;
                    param->name_len = fpname_len;
                    if (!fpname) error(p, "expected name in function pointer parameter");
                    goto param_done;
                }

                consume(p, TOK_IDENT, "expected parameter name");
                param->name = tok_text(&p->previous);
                param->name_len = tok_len(&p->previous);
                param_done:;
            } while (match(p, TOK_COMMA));
        }

        consume(p, TOK_RPAREN, "expected ')' after parameters");

        n->func_decl.param_count = param_count;
        n->func_decl.is_variadic = is_variadic;
        if (param_count > 0) {
            n->func_decl.params = (ParamDecl *)arena_alloc(p->arena, param_count * sizeof(ParamDecl));
            memcpy(n->func_decl.params, params, param_count * sizeof(ParamDecl));
        }

        /* forward declaration: u32 func(u32 n); — no body */
        if (match(p, TOK_SEMICOLON)) {
            n->func_decl.body = NULL;
            return n;
        }
        /* '...' is a C-interop boundary only — a ZER function with a body
         * cannot be variadic (it could read untyped, unverified arguments). */
        if (is_variadic)
            error(p, "variadic '...' is only allowed on bodyless extern declarations, "
                     "not on a ZER function with a body");
        n->func_decl.body = parse_block(p);
        return n;
    }

    /* global variable: type name = expr; or type name; */
    Node *n = new_node(p, NODE_GLOBAL_VAR);
    /* BUG-1542: `static const u32 K = 5;`, `static volatile u32 flag;` and the
     * `threadlocal` spellings reach here with the qualifier still WRAPPED around
     * the type (parse_type), where resolve_type drops it from a value type ("a
     * variable qualifier, not a type property") — the declaration flags the rest
     * of the compiler reads were never set. `K = 9` compiled, and a `static
     * volatile` ISR flag was emitted plain (-O2: `while (flag == 0) {}` became
     * `jmp .`). The plain `const` / `volatile` global path (parse_var_decl) sets
     * the flags and leaves the bare type — the same shape here. */
    while (type && (type->kind == TYNODE_CONST || type->kind == TYNODE_VOLATILE)) {
        if (type->kind == TYNODE_CONST) n->var_decl.is_const = true;
        else n->var_decl.is_volatile = true;
        type = type->qualified.inner;
    }
    n->var_decl.type = type;
    n->var_decl.name = name;
    n->var_decl.name_len = name_len;
    n->var_decl.is_static = is_static;

    if (match(p, TOK_EQ)) {
        n->var_decl.init = parse_expression(p);
    }

    consume(p, TOK_SEMICOLON, "expected ';' after declaration");
    return n;
}

static Node *parse_declaration_rest(Parser *p) {
    /* static_assert at top level */
    if (match(p, TOK_STATIC_ASSERT)) {
        Node *n = new_node(p, NODE_STATIC_ASSERT);
        consume(p, TOK_LPAREN, "expected '(' after static_assert");
        n->static_assert_stmt.cond = parse_expression(p);
        n->static_assert_stmt.message = NULL;
        n->static_assert_stmt.message_len = 0;
        if (match(p, TOK_COMMA)) {
            if (p->current.type == TOK_STRING) {
                n->static_assert_stmt.message = p->current.start + 1;
                n->static_assert_stmt.message_len = p->current.length > 2 ? p->current.length - 2 : 0;
                advance(p);
            }
        }
        consume(p, TOK_RPAREN, "expected ')' after static_assert");
        consume(p, TOK_SEMICOLON, "expected ';' after static_assert");
        return n;
    }

    /* import */
    if (match(p, TOK_IMPORT)) {
        consume(p, TOK_IDENT, "expected module name after 'import'");
        Node *n = new_node(p, NODE_IMPORT);
        n->import.module_name = tok_text(&p->previous);
        n->import.module_name_len = tok_len(&p->previous);
        consume(p, TOK_SEMICOLON, "expected ';' after import");
        return n;
    }

    /* cinclude "header.h"; */
    if (match(p, TOK_CINCLUDE)) {
        consume(p, TOK_STRING, "expected string path after 'cinclude'");
        Node *n = new_node(p, NODE_CINCLUDE);
        /* strip surrounding quotes from string token */
        n->cinclude.path = tok_text(&p->previous) + 1;
        n->cinclude.path_len = tok_len(&p->previous) - 2;
        consume(p, TOK_SEMICOLON, "expected ';' after cinclude");
        return n;
    }

    /* struct / packed struct / shared struct / move struct */
    if (match(p, TOK_PACKED)) {
        consume(p, TOK_STRUCT, "expected 'struct' after 'packed'");
        return parse_struct_decl(p, true);
    }
    /* move struct — contextual keyword (not reserved — 'move' is 4 chars) */
    if (check(p, TOK_IDENT) && p->current.length == 4 &&
        memcmp(p->current.start, "move", 4) == 0) {
        Scanner saved_s = *p->scanner;
        Token saved_c = p->current;
        Token saved_p = p->previous;
        advance(p);
        if (check(p, TOK_STRUCT)) {
            advance(p);
            Node *n = parse_struct_decl(p, false);
            n->struct_decl.is_move = true;
            return n;
        }
        *p->scanner = saved_s;
        p->current = saved_c;
        p->previous = saved_p;
    }
    if (match(p, TOK_SHARED)) {
        /* shared struct or shared(rw) struct */
        bool is_rw = false;
        if (match(p, TOK_LPAREN)) {
            /* expect "rw" identifier */
            if (check(p, TOK_IDENT) && p->current.length == 2 &&
                memcmp(p->current.start, "rw", 2) == 0) {
                advance(p);
                is_rw = true;
            } else {
                error(p, "expected 'rw' in shared(rw)");
            }
            consume(p, TOK_RPAREN, "expected ')' after shared(rw");
        }
        consume(p, TOK_STRUCT, "expected 'struct' after 'shared'");
        Node *n = parse_struct_decl(p, false);
        n->struct_decl.is_shared = true;
        n->struct_decl.is_shared_rw = is_rw;
        return n;
    }
    if (match(p, TOK_STRUCT)) {
        return parse_struct_decl(p, false);
    }

    /* enum */
    if (match(p, TOK_ENUM))
        return parse_enum_decl(p);

    /* union */
    if (match(p, TOK_UNION))
        return parse_union_decl(p);

    /* container Name(T) { fields } — parameterized struct template */
    if (match(p, TOK_CONTAINER)) {
        Node *n = new_node(p, NODE_CONTAINER_DECL);
        consume(p, TOK_IDENT, "expected container name");
        n->container_decl.name = tok_text(&p->previous);
        n->container_decl.name_len = tok_len(&p->previous);
        consume(p, TOK_LPAREN, "expected '(' after container name");
        consume(p, TOK_IDENT, "expected type parameter name");
        n->container_decl.type_param = tok_text(&p->previous);
        n->container_decl.type_param_len = tok_len(&p->previous);
        consume(p, TOK_RPAREN, "expected ')' after type parameter");
        consume(p, TOK_LBRACE, "expected '{' after container declaration");
        /* Parse fields — stack-first dynamic pattern (same as parse_struct_decl).
         * A17: was fixed FieldDecl fields[128] — silent truncation beyond 128. */
        FieldDecl stack_fields[32];
        FieldDecl *fields = stack_fields;
        int fc = 0, field_cap = 32;
        while (!check(p, TOK_RBRACE) && !check(p, TOK_EOF)) {
            if (fc >= field_cap) {
                int new_cap = field_cap * 2;
                FieldDecl *nf = (FieldDecl *)parser_alloc(p, new_cap * sizeof(FieldDecl));
                if (!nf) break;
                memcpy(nf, fields, fc * sizeof(FieldDecl));
                fields = nf;
                field_cap = new_cap;
            }
            fields[fc].type = parse_type(p);
            fields[fc].loc = (SrcLoc){ p->previous.line, NULL };
            fields[fc].is_keep = false;
            consume(p, TOK_IDENT, "expected field name");
            fields[fc].name = tok_text(&p->previous);
            fields[fc].name_len = tok_len(&p->previous);
            consume(p, TOK_SEMICOLON, "expected ';' after field");
            fc++;
        }
        consume(p, TOK_RBRACE, "expected '}' after container body");
        n->container_decl.field_count = fc;
        n->container_decl.fields = (FieldDecl *)arena_alloc(p->arena, fc * sizeof(FieldDecl));
        for (int i = 0; i < fc; i++) n->container_decl.fields[i] = fields[i];
        return n;
    }

    /* typedef / distinct typedef */
    if (match(p, TOK_DISTINCT)) {
        consume(p, TOK_TYPEDEF, "expected 'typedef' after 'distinct'");
        TypeNode *type = parse_type(p);
        /* function pointer distinct typedef: distinct typedef rettype (*Name)(params); */
        if (is_func_ptr_start(p)) {
            advance(p); /* consume '(' */
            advance(p); /* consume '*' */
            const char *fpname = NULL;
            size_t fpname_len = 0;
            type = parse_funcptr_with_opt(p, type, &fpname, &fpname_len, true);
            Node *n = new_node(p, NODE_TYPEDEF);
            n->typedef_decl.type = type;
            n->typedef_decl.name = fpname;
            n->typedef_decl.name_len = fpname_len;
            n->typedef_decl.is_distinct = true;
            consume(p, TOK_SEMICOLON, "expected ';' after typedef");
            return n;
        }
        consume(p, TOK_IDENT, "expected type alias name");
        Node *n = new_node(p, NODE_TYPEDEF);
        n->typedef_decl.type = type;
        n->typedef_decl.name = tok_text(&p->previous);
        n->typedef_decl.name_len = tok_len(&p->previous);
        n->typedef_decl.is_distinct = true;
        consume(p, TOK_SEMICOLON, "expected ';' after typedef");
        return n;
    }
    if (match(p, TOK_TYPEDEF)) {
        TypeNode *type = parse_type(p);
        /* function pointer typedef: typedef rettype (*Name)(params); */
        if (is_func_ptr_start(p)) {
            advance(p); /* consume '(' */
            advance(p); /* consume '*' */
            const char *fpname = NULL;
            size_t fpname_len = 0;
            type = parse_funcptr_with_opt(p, type, &fpname, &fpname_len, true);
            Node *n = new_node(p, NODE_TYPEDEF);
            n->typedef_decl.type = type;
            n->typedef_decl.name = fpname;
            n->typedef_decl.name_len = fpname_len;
            n->typedef_decl.is_distinct = false;
            consume(p, TOK_SEMICOLON, "expected ';' after typedef");
            return n;
        }
        consume(p, TOK_IDENT, "expected type alias name");
        Node *n = new_node(p, NODE_TYPEDEF);
        n->typedef_decl.type = type;
        n->typedef_decl.name = tok_text(&p->previous);
        n->typedef_decl.name_len = tok_len(&p->previous);
        n->typedef_decl.is_distinct = false;
        consume(p, TOK_SEMICOLON, "expected ';' after typedef");
        return n;
    }

    /* mmio range declaration: mmio 0x40020000..0x40020FFF; */
    if (match(p, TOK_MMIO)) {
        consume(p, TOK_NUMBER_INT, "expected start address after 'mmio'");
        Node *n = new_node(p, NODE_MMIO);
        /* parse start address from previous token */
        {
            const char *text = p->previous.start;
            size_t len = p->previous.length;
            uint64_t val = 0;
            if (len > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
                for (size_t i = 2; i < len; i++) {
                    if (text[i] == '_') continue;
                    val *= 16;
                    if (text[i] >= '0' && text[i] <= '9') val += text[i] - '0';
                    else if (text[i] >= 'a' && text[i] <= 'f') val += text[i] - 'a' + 10;
                    else if (text[i] >= 'A' && text[i] <= 'F') val += text[i] - 'A' + 10;
                }
            } else {
                for (size_t i = 0; i < len; i++) {
                    if (text[i] == '_') continue;
                    val = val * 10 + (text[i] - '0');
                }
            }
            n->mmio_decl.range_start = val;
        }
        consume(p, TOK_DOTDOT, "expected '..' in mmio range");
        consume(p, TOK_NUMBER_INT, "expected end address in mmio range");
        /* parse end address */
        {
            const char *text = p->previous.start;
            size_t len = p->previous.length;
            uint64_t val = 0;
            if (len > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
                for (size_t i = 2; i < len; i++) {
                    if (text[i] == '_') continue;
                    val *= 16;
                    if (text[i] >= '0' && text[i] <= '9') val += text[i] - '0';
                    else if (text[i] >= 'a' && text[i] <= 'f') val += text[i] - 'a' + 10;
                    else if (text[i] >= 'A' && text[i] <= 'F') val += text[i] - 'A' + 10;
                }
            } else {
                for (size_t i = 0; i < len; i++) {
                    if (text[i] == '_') continue;
                    val = val * 10 + (text[i] - '0');
                }
            }
            n->mmio_decl.range_end = val;
        }
        consume(p, TOK_SEMICOLON, "expected ';' after mmio declaration");
        return n;
    }

    /* interrupt */
    if (match(p, TOK_INTERRUPT)) {
        consume(p, TOK_IDENT, "expected interrupt name");
        Node *n = new_node(p, NODE_INTERRUPT);
        n->interrupt.name = tok_text(&p->previous);
        n->interrupt.name_len = tok_len(&p->previous);

        /* optional: as "handler_name" */
        if (match(p, TOK_AS)) {
            consume(p, TOK_STRING, "expected string after 'as'");
            n->interrupt.as_name = p->previous.start + 1;
            n->interrupt.as_name_len = p->previous.length - 2;
            /* BUG-1347: the name is emitted verbatim as the handler's C symbol */
            bool ok = n->interrupt.as_name_len > 0;
            for (size_t k = 0; ok && k < n->interrupt.as_name_len; k++) {
                char ch = n->interrupt.as_name[k];
                bool alpha = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_';
                bool digit = ch >= '0' && ch <= '9';
                if (!(alpha || (digit && k > 0))) ok = false;
            }
            if (!ok) error(p, "interrupt 'as' name must be a C identifier (the handler's symbol)");
        }

        n->interrupt.body = parse_block(p);
        return n;
    }

    /* comptime — compile-time evaluated function */
    if (match(p, TOK_COMPTIME)) {
        Node *n = parse_func_or_var(p, false);
        if (n->kind != NODE_FUNC_DECL) {
            error_at(p, &p->previous, "comptime can only be applied to functions");
        } else {
            n->func_decl.is_comptime = true;
        }
        return n;
    }

    /* async — coroutine function */
    if (match(p, TOK_ASYNC)) {
        Node *n = parse_func_or_var(p, false);
        if (n->kind != NODE_FUNC_DECL) {
            error_at(p, &p->previous, "async can only be applied to functions");
        } else {
            n->func_decl.is_async = true;
        }
        return n;
    }

    /* static — modifier for function or variable */
    if (match(p, TOK_STATIC)) {
        return parse_func_or_var(p, true);
    }

    /* threadlocal — per-thread storage */
    if (match(p, TOK_THREADLOCAL)) {
        Node *n = parse_func_or_var(p, false);
        if (n->kind == NODE_GLOBAL_VAR || n->kind == NODE_VAR_DECL)
            n->var_decl.is_threadlocal = true;
        return n;
    }

    /* const / volatile global variable, or a function with a qualified return type.
     * BUG-1598: decided by a SPECULATIVE parse of the real type. The two hand-rolled
     * lookaheads took the FIRST identifier as the declared name, so a user type
     * (`volatile *Reg reg() { … }`, `const *Cfg get() { … }`), a container stamp or
     * a function-pointer type parsed as a variable and the program was a syntax
     * error ("expected ';' after variable declaration"). */
    if (check(p, TOK_CONST) || check(p, TOK_VOLATILE)) {
        bool is_const = check(p, TOK_CONST);
        if (qualified_toplevel_is_func(p))
            return parse_func_or_var(p, false);
        advance(p); /* consume the qualifier */
        Node *n = parse_var_decl(p, is_const, false, !is_const);
        n->kind = NODE_GLOBAL_VAR;
        return n;
    }

    /* function or global variable */
    return parse_func_or_var(p, false);
}

/* BUG-1346: `section(...)` / `naked` are parsed HERE and applied to whatever
 * declaration follows. They used to be applied only on the generic
 * function-or-variable path at the end of the declaration parser, and every
 * earlier `return` — `volatile`, `const`, `static`, `threadlocal`, `interrupt`,
 * `async` — dropped them in silence: a DMA buffer `section(".dma") volatile
 * u8[64] buf;` landed in default RAM, a `.noinit` flag was zeroed at every reset,
 * a `.ramfunc` ISR ran from flash. A declaration that cannot carry the attribute
 * is now an error instead of a no-op. */
static Node *parse_declaration(Parser *p) {
    /* section("name") — attribute for next declaration */
    const char *section_str = NULL;
    size_t section_len = 0;
    if (check(p, TOK_IDENT) && p->current.length == 7 &&
        memcmp(p->current.start, "section", 7) == 0) {
        advance(p); /* consume "section" */
        consume(p, TOK_LPAREN, "expected '(' after 'section'");
        consume(p, TOK_STRING, "expected string in section()");
        section_str = p->previous.start + 1;
        section_len = p->previous.length - 2;
        consume(p, TOK_RPAREN, "expected ')' after section string");
    }

    /* naked — attribute for next function */
    bool is_naked = false;
    if (check(p, TOK_IDENT) && p->current.length == 5 &&
        memcmp(p->current.start, "naked", 5) == 0) {
        advance(p); /* consume "naked" */
        is_naked = true;
    }

    Node *n = parse_declaration_rest(p);
    if (!n) return n;
    if (section_str) {
        if (n->kind == NODE_FUNC_DECL) {
            n->func_decl.section = section_str;
            n->func_decl.section_len = section_len;
        } else if (n->kind == NODE_GLOBAL_VAR) {
            n->var_decl.section = section_str;
            n->var_decl.section_len = section_len;
        } else if (n->kind == NODE_INTERRUPT) {
            n->interrupt.section = section_str;
            n->interrupt.section_len = section_len;
        } else {
            error(p,
                "section(...) applies to a function, a global variable or an "
                "interrupt handler, not to this declaration");
        }
    }
    if (is_naked) {
        if (n->kind == NODE_FUNC_DECL) n->func_decl.is_naked = true;
        else error(p, "'naked' applies only to a function");
    }
    return n;
}

/* ================================================================
 * ENTRY POINT — parse entire file
 * ================================================================ */

void parser_init(Parser *p, Scanner *scanner, Arena *arena, const char *file_name) {
    p->scanner = scanner;
    p->arena = arena;
    p->had_error = false;
    p->panic_mode = false;
    p->oom = false;
    p->file_name = file_name;
    p->source = NULL;
    p->depth = 0;
    /* MUST be initialised here, not left to the caller's memset: callers that
     * stack-allocate a Parser without zeroing get garbage, and a non-zero value
     * suppresses EVERY array suffix — `u8[256] buf;` stops parsing as an array.
     * Same shape as the Checker.target_ptr_bits trap CLAUDE.md records. */
    p->no_array_suffix = 0;
    p->else_if_links = 0;
    advance(p); /* prime the first token */
}

Node *parse_file(Parser *p) {
    Node *file_node = new_node(p, NODE_FILE);

    Node *stack_decls[64];
    Node **decls = stack_decls;
    int cap = 64;
    int count = 0;

    while (!check(p, TOK_EOF) && !p->oom) {
        if (count >= cap) {
            int new_cap = cap * 2;
            Node **new_decls = (Node **)parser_alloc(p, new_cap * sizeof(Node *));
            if (!new_decls) break;
            memcpy(new_decls, decls, count * sizeof(Node *));
            decls = new_decls;
            cap = new_cap;
        }
        p->panic_mode = false;
        Token before = p->current;
        decls[count++] = parse_declaration(p);
        if (decls[count-1]) ZTRACE("PARSE  top-level  %-12s @ line %d",
            node_kind_name(decls[count-1]->kind), decls[count-1]->loc.line);
        if (p->current.start == before.start && p->current.type == before.type) {
            advance(p);
        }
    }

    file_node->file.decl_count = count;
    if (count > 0) {
        file_node->file.decls = (Node **)arena_alloc(p->arena, count * sizeof(Node *));
        memcpy(file_node->file.decls, decls, count * sizeof(Node *));
    }
    return file_node;
}
