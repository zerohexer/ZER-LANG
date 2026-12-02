#ifndef ZER_EMITTER_H
#define ZER_EMITTER_H

#include "ast.h"
#include "types.h"
#include "checker.h"
#include <stdio.h>

/* ================================================================
 * ZER C Emitter
 *
 * Walks the typed AST and outputs valid C code.
 * The output compiles with GCC (C99 or later).
 *
 * ZER type → C type mapping:
 *   u8/u16/u32/u64    → uint8_t/uint16_t/uint32_t/uint64_t
 *   i8/i16/i32/i64    → int8_t/int16_t/int32_t/int64_t
 *   usize             → size_t
 *   f32/f64            → float/double
 *   bool               → _Bool (or uint8_t)
 *   void               → void
 *   *T                 → T*
 *   ?T                 → struct { T value; uint8_t has_value; }
 *   ?*T                → T* (null sentinel)
 *   []T                → struct { T *ptr; size_t len; }
 *   Pool(T,N)          → struct with slots, gen counters, used flags
 *   Handle(T)          → uint64_t (gen(32) << 32 | index(32))
 * ================================================================ */

/* deferred statement stack — grows dynamically */
typedef struct {
    Node **stmts;
    int count;
    int capacity;
} DeferStack;

/* spawn wrapper — deferred file-scope wrapper function for pthread_create */
typedef struct {
    int id;                 /* spawn_id for unique naming */
    Node *spawn_node;       /* the NODE_SPAWN for type info */
    const char *module;     /* BUG-1450: module the spawn is written in (NULL = main) —
                             * its target name resolves THERE, not in whatever module
                             * is being emitted when the wrappers are written */
    uint32_t module_len;
} SpawnWrapper;

typedef struct {
    FILE *out;              /* output file */
    Arena *arena;           /* for temporary allocations */
    Checker *checker;       /* for resolved type info */
    int indent;             /* current indentation level */
    int temp_count;         /* counter for temporary variable names */
    /* BUG-1152: the non-null pointer LOAD guard. `nn_bypass` is the node whose
     * guard is already open (so its own emission is not wrapped a second time);
     * `nn_lvalue` is the assignment target / `&` operand currently being
     * emitted — a STORE location, never a load, so never guarded. */
    Node *nn_bypass;
    Node *nn_lvalue;
    Type *current_func_ret; /* return type of current function */
    bool current_main_promoted; /* true if current func is `void main()` promoted to `int main()` — bare return becomes `return 0;` */
    DeferStack defer_stack; /* current block's deferred statements */
    int loop_defer_base;    /* defer stack base at loop entry (for break/continue) */
    bool lib_mode;          /* --lib: no prefix on struct names, no preamble */
    bool track_cptrs;       /* --track-cptrs: Level 3+4+5 inline header tracking */
    bool saw_cinclude;      /* BUG-1594: a C header was #included — it declares the C externs */
    int probe_mode;         /* Fix #4: 0=hosted (default, signal handler), 1=raw, 2=disabled */
    const char *source_file; /* .zer source file name for #line directives */
    const char *current_module; /* module name for function/global mangling (NULL = main) */
    uint32_t current_module_len;

    /* spawn wrappers — collected during pass 1 scan, emitted before functions */
    SpawnWrapper *spawn_wrappers;
    int spawn_wrapper_count;
    int spawn_wrapper_capacity;
    int next_spawn_id;      /* counter for unique spawn wrapper IDs */
    int spawn_wrappers_emitted; /* BUG-1451: the list is ONE list for the whole
                             * build (the ids are build-unique), and it was re-emitted
                             * in full by every module — `redefinition of struct
                             * _zer_spawn_args_0`. Each module writes only the ones
                             * registered since the last write. */

    /* BUG-867: container_instances[] is ONE list on the Checker, shared by every
     * module in the build, so emitting it per-module produced a duplicate
     * `struct Box_u32 { … }` and GCC refused the file. Emit it once. */
    bool container_structs_emitted;
    /* BUG-1535: per-instance emitted / in-progress marks, kept across modules
     * so a stamp can be emitted on demand before a struct that holds it. */
    char *ctr_emitted, *ctr_inprog;
    int ctr_n;
    bool ctr_slices_fwd_done;
    /* BUG-1453: which of the checker's auto-slabs are already declared — each
     * is declared by the module that declares its struct. */
    bool *auto_slab_done;
    int auto_slab_done_cap;

    /* async function emission state */
    bool in_async;              /* true when emitting inside an async function body */
    int async_yield_id;         /* counter for yield/await state IDs */
    const char **async_locals;  /* local variable names promoted to state struct */
    size_t *async_local_lens;   /* lengths of local variable names */
    int async_local_count;
    int async_local_capacity;

    /* async orelse/capture temps promoted to state struct (BUG-481 proper fix).
     * Pre-scanned from async body — compiler temps that might straddle yield. */
    struct AsyncTemp {
        Type *type;             /* the optional type (e.g., _zer_opt_u32) */
        int temp_id;            /* maps to _zer_async_tmp<id> in state struct */
    } *async_temps;
    int async_temp_count;
    int async_temp_capacity;
    int async_temp_next_id;

    /* Phase F (2026-04-20): IR analysis hook. When set, the emitter calls
     * this function on every IRFunc it lowers, BEFORE emitting C. Used to
     * run zercheck_ir on the lowered IR without double-lowering (which
     * corrupts AST state via pre_lower_orelse's destructive rewrite).
     *
     * func argument is actually IRFunc* but typed as void* to avoid
     * forcing ir.h into emitter.h's include chain. */
    void (*ir_hook)(void *ctx, void *ir_func);
    void *ir_hook_ctx;

    /* BUG-1238: async functions lowered EARLY so their state structs are
     * defined before anything that names the task type (IRFunc*, as void*). */
    void **early_async_ir;
    int early_async_count;
    int early_async_cap;

    /* The IRFunc whose body is currently being emitted (actually IRFunc*, typed
     * void* to keep ir.h out of emitter.h). Set at emit_regular/async_func_from_ir
     * entry, cleared at exit. Lets a mid-body conditional early-exit (auto-guard
     * bounds return, @cstr overflow return) FIRE the pending IR defer bodies
     * (which live on defer_stack, keyed to this func's locals) instead of
     * aborting — the AST-path emit_defers stub used to abort() whenever any
     * defer was pending. NULL on the AST/global-init path (which has no defers). */
    void *cur_ir_func;

    /* When true, a safety auto-guard emits a TRAP instead of an early-return.
     * Set only while emitting a `defer` body: an early-return there would fire
     * emit_defers() (re-entering the defer stack) and skip the rest of the
     * function's cleanup — wrong. A trap aborts safely before the OOB access,
     * matching how slice bounds-checks already behave inside defers. */
    bool guard_traps;
    /* BUG-1298: inline defer-template emission. `ir_src_file` / `ir_last_line`
     * point at the enclosing function's #line state so an inlined body re-anchors
     * the same way; `defer_label_seq` hands out block labels no function block uses. */
    const char *ir_src_file;
    int *ir_last_line;
    int defer_label_seq;
    /* BUG-1298: the @once nodes of the function being emitted; a flag is keyed on
     * the NODE (its index here), not on a block id, so every clone of a defer body
     * — one per fire site — shares the one flag. */
    void **once_nodes;
    int once_n;
    int once_cap;
    /* BUG-835: how many scopes are open that a `return` must NEVER leave — a held
     * shared lock, or an interrupt-disabled @critical block. Counted rather than
     * a bool because they nest. While non-zero, the bounds/UAF auto-guard degrades
     * to _zer_trap instead of emitting an early `return`. */
    int noreturn_scope_depth;

    /* BUG-997: > 0 while emitting a GLOBAL variable's initializer. C requires a
     * file-scope initializer to be a constant expression, so a NODE_IDENT there
     * cannot be emitted as a name — it must be replaced by the referenced
     * `const` global's OWN initializer. Doubles as the recursion depth bound for
     * that substitution (a cycle is refused by the checker, BUG-975; this is the
     * emitter's own backstop). */
    int global_init_depth;
    bool global_tentative;   /* BUG-1482: emitting a forward (tentative) declaration of a global */
    /* BUG-1442: > 0 while emitting a STATIC LOCAL's initializer. GCC accepts a
     * compound literal `(T){ … }` as a file-scope initializer, but at BLOCK
     * scope a NESTED one is "initializer element is not constant"
     * (`static S s = { .o = 6 }` with a ?u32 field). In this context every
     * aggregate is emitted as a plain braced initializer, which C accepts at
     * any nesting (emit_clit_open). */
    int static_brace_init;
    bool intn_cast_wrapping;   /* BUG-1385: inside the N-bit wrap of a (uN)x cast */

    /* BUG-1027: slice typedefs for element types that have NO pre-emitted named
     * typedef — pointer, optional-value, funcptr, array, nested slice, *opaque.
     * Primitives/uN/enum/Handle reuse the preamble typedefs; struct/union get
     * theirs at the declaration. Everything else used to fall through emit_type's
     * exhaustive case list into the TYPE_UINT arm, which read `intn.bits` from a
     * non-intn Type and named the slice `_zer_slice_u128` — a 16-byte stride over
     * a 4-byte element (silent wrong reads, stack OOB, or a GCC error).
     * Each entry is one structural element type, keyed by its mangled suffix;
     * the typedef triple (`_zer_xslice_S`, `_zer_xvslice_S`, `_zer_xopt_slice_S`)
     * is emitted once its named dependencies (structs/unions, inner exotic
     * slices) have been emitted — see collect_exotic_slices / flush_exotic_slices. */
    struct XSlice {
        const char *suffix;     /* arena-owned mangled suffix */
        Type *elem;             /* the element type (distinct-unwrapped) */
        bool emitted;
        bool is_opt2;           /* BUG-1683: not a slice — the nested optional
                                 * `?elem` with elem itself an optional (the
                                 * type of `Ring(?T, N).pop()`), emitted as
                                 * `_zer_xopt2_<suffix>` */
    } *xslices;
    int xslice_count;
    int xslice_capacity;
    /* user struct/union types whose C definition has been emitted (the
     * dependency set for flush_exotic_slices; compared by module prefix + name) */
    Type **emitted_user_types;
    int emitted_user_count;
    int emitted_user_capacity;
} Emitter;

/* ---- API ---- */
void emitter_init(Emitter *e, FILE *out, Arena *arena, Checker *checker);
void emit_file_module(Emitter *e, Node *file_node, bool with_preamble); /* unified */
void emit_file(Emitter *e, Node *file_node);              /* backward compat: with preamble */
void emit_file_no_preamble(Emitter *e, Node *file_node);  /* backward compat: without preamble */

/* IR-based emission (Phase 5) — emit one function from IR representation.
 * Include ir.h before calling this. Uses IRFunc typedef from ir.h. */
void emit_func_from_ir(Emitter *e, void *ir_func);

#endif /* ZER_EMITTER_H */
