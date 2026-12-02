/* test_flow_matrix.c — VALUE FLOW: every value TYPE crossed with every SITE a
 * value of that type can flow through, asserted at RUN TIME.
 *
 * WHY THIS EXISTS
 * ---------------
 * The registry row "Value-flow compatibility" (docs/multi-site-classes.md) had
 * no gate. The checker side is one query (`value_flows_to`), but the EMITTER
 * spells every flow site separately — a call argument, a return, an optional
 * wrap, a Ring push / pop, a struct field, a capture — and each spelling has to
 * know every C representation a ZER type can have (`*opaque` is a struct,
 * `?*T` is a bare pointer, `?T` is `{value, has_value}`, a funcptr needs its
 * name inside the declarator, `uN` has a carrier). Three of those cells were
 * silently or loudly wrong on the day this grid was written (2026-12-02):
 *   BUG-1682 — a `*opaque` local passed to a `?*opaque` parameter arrived as
 *              NULL (the call-site wrap took "any pointer" for the null literal);
 *   BUG-1683 — `Ring(?T, N).pop()` emitted `_zer_opt_u128` (the nested optional
 *              shared the uN arm of emit_type's switch);
 *   BUG-1686 — `Ring(*T, N).pop()` / `Ring(funcptr, N).pop()` read `.value` out
 *              of a bare pointer.
 *
 * HOW IT WORKS
 * ------------
 * For each type, ONE program holds a function per valid site; each site builds
 * a value V, sends it through the site, and checks it with `same()` (a plain
 * by-value parameter — the most basic flow; if it broke, every cell breaks, and
 * the grid is RED, which is the point). main() returns the 1-based index of the
 * first failing site. A failing program is re-run one site at a time so the
 * report names the cell. Every cell must COMPILE (checker + GCC) and RUN to 0:
 * a value that arrives changed is a silent miscompile, the class this grid is
 * for. The grid is ragged (`site_valid`): a non-null pointer has no auto-zeroed
 * global; an optional of an optional is not a type; a `const` binding is not
 * reassigned; only a value type is a spawn argument.
 *
 * Both axes are enums switched with NO default: adding a FlowType or a
 * FlowSite fails -Wswitch until its spelling is written here.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "zer_tmp.h"

static int total = 0, passed = 0, failed = 0;
static const char *zerc_path = NULL;

static void find_zerc(void) {
    const char *env = getenv("ZER_MATRIX_ZERC");
    if (env && *env) { zerc_path = env; return; }
    if (system("test -x ./zerc") == 0) { zerc_path = "./zerc"; return; }
    fprintf(stderr, "ERROR: no ./zerc (run 'make zerc' first, or set ZER_MATRIX_ZERC)\n");
    exit(2);
}

/* ---- a growable text buffer (no fixed-size buffer for generated programs) ---- */
typedef struct { char *p; size_t len, cap; } Buf;
static void bput(Buf *b, const char *fmt, ...) {
    va_list ap;
    for (;;) {
        size_t room = b->cap - b->len;
        va_start(ap, fmt);
        int n = vsnprintf(b->p ? b->p + b->len : NULL, b->p ? room : 0, fmt, ap);
        va_end(ap);
        if (n < 0) { fprintf(stderr, "vsnprintf failed\n"); exit(2); }
        if (b->p && (size_t)n < room) { b->len += (size_t)n; return; }
        size_t nc = b->cap ? b->cap * 2 : 4096;
        while (nc < b->len + (size_t)n + 1) nc *= 2;
        char *np = realloc(b->p, nc);
        if (!np) { fprintf(stderr, "out of memory\n"); exit(2); }
        b->p = np; b->cap = nc;
    }
}

/* ---- axis 1: the value TYPE ---- */
typedef enum {
    FT_U32, FT_U5, FT_I8, FT_U100, FT_BOOL, FT_F64, FT_F32, FT_U64_BIG, FT_I64_MIN,
    FT_ENUM, FT_STRUCT, FT_DISTINCT, FT_PTR, FT_OPT_PTR, FT_OPAQUE, FT_OPT_OPAQUE,
    FT_OPT_U32, FT_OPT_STRUCT, FT_SLICE, FT_OPT_SLICE, FT_CONST_SLICE, FT_FNPTR,
    FT_OPT_FNPTR, FT_COUNT
} FlowType;

/* flags: Z = auto-zero is a value of the type (global, array element);
 *        O = `?T` is a type (T is not itself an optional);
 *        S = a value type a thread may be handed by copy;
 *        C = the binding must be `const` (no reassignment, no `*T` to it). */
enum { Z = 1, O = 2, S = 4, C = 8 };

typedef struct {
    const char *name;    /* cell label */
    const char *ty;      /* the ZER spelling */
    const char *pre;     /* top-level declarations the value needs */
    const char *v;       /* an expression of the type, not its zero value */
    const char *same;    /* body of `bool same(T a)`: is `a` that value? */
    int flags;
} TypeRow;

static TypeRow type_row(FlowType t) {
    TypeRow r = {0};
    switch (t) {
    case FT_U32:  r = (TypeRow){"u32", "u32", "", "7", "return a == 7;", Z|O|S}; break;
    case FT_U5:   r = (TypeRow){"u5", "u5", "", "21", "return a == 21;", Z|O|S}; break;
    case FT_I8:   r = (TypeRow){"i8", "i8", "", "-3", "return a == -3;", Z|O|S}; break;
    case FT_U100: r = (TypeRow){"u100", "u100", "", "7", "return a == 7;", Z|O|S}; break;
    case FT_BOOL: r = (TypeRow){"bool", "bool", "", "true", "return a == true;", Z|O|S}; break;
    case FT_F64:  r = (TypeRow){"f64", "f64", "", "2.5", "return a == 2.5;", Z|O|S}; break;
    case FT_F32:  r = (TypeRow){"f32", "f32", "", "1.5", "return a == 1.5;", Z|O|S}; break;
    case FT_U64_BIG: r = (TypeRow){"u64-big", "u64", "", "0xFFFFFFFFFFFFFFF0",
        "return a == 0xFFFFFFFFFFFFFFF0;", Z|O|S}; break;
    case FT_I64_MIN: r = (TypeRow){"i64-min", "i64", "", "-9223372036854775807 - 1",
        "return a == -9223372036854775807 - 1;", Z|O|S}; break;
    case FT_ENUM: r = (TypeRow){"enum", "Col", "enum Col { r, g, b }", "Col.b",
        "return a == Col.b;", Z|O|S}; break;
    case FT_STRUCT: r = (TypeRow){"struct", "Sv",
        "struct Sv { u32 v; u8 w; }\nSv GS = { .v = 7, .w = 9 };", "GS",
        "return a.v == 7 && a.w == 9;", Z|O|S}; break;
    case FT_DISTINCT: r = (TypeRow){"distinct", "Meters", "distinct typedef u32 Meters;",
        "@cast(Meters, (u32)7)", "return @cast(u32, a) == 7;", Z|O|S}; break;
    case FT_PTR: r = (TypeRow){"*T", "*u32", "u32 GX = 7;", "&GX", "return *a == 7;", O}; break;
    case FT_OPT_PTR: r = (TypeRow){"?*T", "?*u32", "u32 GX = 7;", "&GX",
        "if (a) |p| { return *p == 7; } return false;", Z}; break;
    case FT_OPAQUE: r = (TypeRow){"*opaque", "*opaque", "u32 GX = 7;", "(*opaque)&GX",
        "return @ptrtoint(a) == @ptrtoint(&GX);", O}; break;
    case FT_OPT_OPAQUE: r = (TypeRow){"?*opaque", "?*opaque", "u32 GX = 7;", "(*opaque)&GX",
        "if (a) |p| { return @ptrtoint(p) == @ptrtoint(&GX); } return false;", Z}; break;
    case FT_OPT_U32: r = (TypeRow){"?u32", "?u32", "", "7",
        "if (a) |v| { return v == 7; } return false;", Z}; break;
    case FT_OPT_STRUCT: r = (TypeRow){"?struct", "?Sv",
        "struct Sv { u32 v; u8 w; }\nSv GS = { .v = 7, .w = 9 };", "GS",
        "if (a) |s| { return s.v == 7 && s.w == 9; } return false;", Z}; break;
    case FT_SLICE: r = (TypeRow){"[*]T", "[*]u8", "u8[3] GB;", "GB[0..3]",
        "return a.len == 3 && a[1] == 5;", O}; break;
    case FT_OPT_SLICE: r = (TypeRow){"?[*]T", "?[*]u8", "u8[3] GB;", "GB[0..3]",
        "if (a) |s| { return s.len == 3 && s[1] == 5; } return false;", Z}; break;
    case FT_CONST_SLICE: r = (TypeRow){"const [*]T", "const [*]u8", "", "\"abc\"",
        "return a.len == 3 && a[1] == 98;", O|C}; break;
    case FT_FNPTR: r = (TypeRow){"funcptr", "*(u32) -> u32", "u32 inc(u32 x) { return x + 1; }",
        "inc", "return a(1) == 2;", O}; break;
    case FT_OPT_FNPTR: r = (TypeRow){"?funcptr", "?*(u32) -> u32",
        "u32 inc(u32 x) { return x + 1; }", "inc",
        "if (a) |f| { return f(1) == 2; } return false;", Z}; break;
    case FT_COUNT: break;
    }
    return r;
}

/* ---- axis 2: the flow SITE ---- */
typedef enum {
    FS_INIT, FS_ASSIGN, FS_ARG, FS_RET, FS_FIELD_INIT, FS_FIELD_ASSIGN, FS_GLOBAL,
    FS_ARRAY, FS_ARRAY_OF_STRUCT, FS_OPT_INIT, FS_OPT_ARG, FS_OPT_RET, FS_OPT_ASSIGN,
    FS_ORELSE, FS_RING, FS_RING_OPT, FS_FNPTR_ARG, FS_SPAWN, FS_PTR_WRITE,
    FS_DEFER_READ, FS_CAPTURE_MUT, FS_COUNT
} FlowSite;

static const char *site_name(FlowSite s) {
    switch (s) {
    case FS_INIT: return "var-init";
    case FS_ASSIGN: return "assign";
    case FS_ARG: return "call-arg";
    case FS_RET: return "return";
    case FS_FIELD_INIT: return "struct-literal-field";
    case FS_FIELD_ASSIGN: return "field-assign";
    case FS_GLOBAL: return "global";
    case FS_ARRAY: return "array-element";
    case FS_ARRAY_OF_STRUCT: return "array-of-struct-field";
    case FS_OPT_INIT: return "T->?T var-init";
    case FS_OPT_ARG: return "T->?T call-arg";
    case FS_OPT_RET: return "T->?T return";
    case FS_OPT_ASSIGN: return "T->?T assign";
    case FS_ORELSE: return "orelse unwrap";
    case FS_RING: return "Ring(T) push/pop";
    case FS_RING_OPT: return "Ring(?T) push/pop";
    case FS_FNPTR_ARG: return "funcptr call-arg";
    case FS_SPAWN: return "spawn arg";
    case FS_PTR_WRITE: return "store through *T";
    case FS_DEFER_READ: return "read in defer";
    case FS_CAPTURE_MUT: return "|*p| capture";
    case FS_COUNT: break;
    }
    return "?";
}

static int site_valid(FlowSite s, int fl) {
    switch (s) {
    case FS_INIT: case FS_ARG: case FS_RET: case FS_FIELD_INIT: case FS_FNPTR_ARG:
    case FS_RING: case FS_DEFER_READ:
        return 1;
    case FS_ASSIGN: case FS_PTR_WRITE: case FS_FIELD_ASSIGN:
        return !(fl & C);
    case FS_GLOBAL: case FS_ARRAY: case FS_ARRAY_OF_STRUCT:
        return (fl & Z) != 0;
    case FS_OPT_INIT: case FS_OPT_ARG: case FS_OPT_RET: case FS_OPT_ASSIGN:
    case FS_ORELSE: case FS_RING_OPT: case FS_CAPTURE_MUT:
        return (fl & O) != 0;
    case FS_SPAWN:
        return (fl & S) != 0;
    case FS_COUNT: break;
    }
    return 0;
}

static void site_body(Buf *b, FlowSite s, const char *ty, const char *v) {
    switch (s) {
    case FS_INIT: bput(b, "%s x = %s; if (!same(x)) { return 1; }", ty, v); break;
    case FS_ASSIGN: bput(b, "%s x = %s; %s y = x; y = x; if (!same(y)) { return 1; }", ty, v, ty); break;
    case FS_ARG: bput(b, "if (!same(%s)) { return 1; }", v); break;
    case FS_RET: bput(b, "if (!same(give())) { return 1; }"); break;
    case FS_FIELD_INIT: bput(b, "HT h = { .f = %s }; if (!same(h.f)) { return 1; }", v); break;
    case FS_FIELD_ASSIGN:
        bput(b, "HT h = { .f = %s }; HT h2 = h; h2.f = %s; if (!same(h2.f)) { return 1; }", v, v); break;
    case FS_GLOBAL: bput(b, "gv = %s; if (!same(gv)) { return 1; }", v); break;
    case FS_ARRAY: bput(b, "%s[2] arr; arr[1] = %s; if (!same(arr[1])) { return 1; }", ty, v); break;
    case FS_ARRAY_OF_STRUCT: bput(b, "HT[2] ha; ha[1].f = %s; if (!same(ha[1].f)) { return 1; }", v); break;
    case FS_OPT_INIT:
        bput(b, "?%s o = %s; if (o) |x| { if (!same(x)) { return 1; } } else { return 2; }", ty, v); break;
    case FS_OPT_ARG:
        bput(b, "%s x = %s; if (!same_o(x)) { return 1; } if (!same_o(%s)) { return 2; } "
                "if (!none_o(null)) { return 3; }", ty, v, v); break;
    case FS_OPT_RET: bput(b, "if (!same_o(giveo())) { return 1; }"); break;
    case FS_OPT_ASSIGN:
        bput(b, "?%s o = null; %s x = %s; o = x; if (o) |w| { if (!same(w)) { return 1; } } "
                "else { return 2; }", ty, ty, v); break;
    case FS_ORELSE:
        bput(b, "?%s o = %s; %s x = o orelse { return 50; }; if (!same(x)) { return 1; }", ty, v, ty); break;
    case FS_RING:
        bput(b, "%s x = %s; rg.push(x); %s y = rg.pop() orelse { return 50; }; "
                "if (!same(y)) { return 1; }", ty, v, ty); break;
    case FS_RING_OPT:
        bput(b, "%s x = %s; rgo.push(x); rgo.push(null); ?%s y = rgo.pop() orelse { return 50; }; "
                "if (y) |w| { if (!same(w)) { return 1; } } else { return 2; } "
                "?%s z = rgo.pop() orelse { return 51; }; if (z) |w| { return 3; }", ty, v, ty, ty); break;
    case FS_FNPTR_ARG: bput(b, "*(%s) -> bool fp = same; if (!fp(%s)) { return 1; }", ty, v); break;
    case FS_SPAWN:
        bput(b, "%s x = %s; ThreadHandle th = spawn worker(x); th.join(); "
                "if (@atomic_load(&OKF) != 1) { return 1; }", ty, v); break;
    case FS_PTR_WRITE:
        bput(b, "%s x = %s; %s y = x; *%s p = &y; *p = x; if (!same(y)) { return 1; }", ty, v, ty, ty); break;
    case FS_DEFER_READ:
        bput(b, "%s x = %s; { defer { if (same(x)) { DR = 1; } } DR = 0; } "
                "if (DR != 1) { return 1; }", ty, v); break;
    case FS_CAPTURE_MUT:
        bput(b, "?%s o = %s; if (o) |*p| { if (!same(*p)) { return 1; } } else { return 2; }", ty, v); break;
    case FS_COUNT: break;
    }
}

static void build_program(Buf *b, const TypeRow *r, const FlowSite *sites, int n) {
    b->len = 0;
    if (b->p) b->p[0] = 0;
    bput(b, "%s\n", r->pre);
    bput(b, "bool same(%s a) { %s }\n", r->ty, r->same);
    if (r->flags & O) {
        bput(b, "bool same_o(?%s o) { if (o) |x| { return same(x); } return false; }\n", r->ty);
        bput(b, "bool none_o(?%s o) { if (o) |x| { return false; } return true; }\n", r->ty);
        bput(b, "?%s giveo() { %s x = %s; return x; }\n", r->ty, r->ty, r->v);
        bput(b, "Ring(?%s, 2) rgo;\n", r->ty);
    }
    bput(b, "%s give() { return %s; }\n", r->ty, r->v);
    bput(b, "struct HT { %s f; u32 pad; }\n", r->ty);
    if (r->flags & Z) bput(b, "%s gv;\n", r->ty);
    bput(b, "Ring(%s, 2) rg;\nu32 OKF = 0;\nu32 DR = 0;\n", r->ty);
    if (r->flags & S)
        bput(b, "void worker(%s a) { if (same(a)) { @atomic_store(&OKF, 1); } }\n", r->ty);
    for (int i = 0; i < n; i++) {
        bput(b, "u32 site_%d() { ", i);
        site_body(b, sites[i], r->ty, r->v);
        bput(b, " return 0; }\n");
    }
    bput(b, "i32 main() {\n");
    if (strstr(r->pre, "GB")) bput(b, "    GB[1] = 5;\n");
    for (int i = 0; i < n; i++)
        bput(b, "    if (site_%d() != 0) { return %d; }\n", i, i + 1);
    bput(b, "    return 0;\n}\n");
}

/* compile + run; 0 = ran to 0. The diagnostic / trap text lands in .err */
static int run_program(const Buf *b) {
    FILE *f = fopen(ZT("/tmp/_zer_flow.zer"), "w");
    if (!f) { fprintf(stderr, "cannot create temp file\n"); exit(2); }
    fputs(b->p, f);
    fclose(f);
    char cmd[1024];
    snprintf(cmd, sizeof(cmd), "%s", ZT("cd /tmp/_zer_ && "));
    size_t l = strlen(cmd);
    const char *zp = zerc_path;
    char absz[512];
    if (zp[0] != '/') {
        /* the run happens in the scratch dir: make the compiler path absolute */
        if (!getenv("PWD")) { fprintf(stderr, "no PWD\n"); exit(2); }
        snprintf(absz, sizeof(absz), "%s/%s", getenv("PWD"), zp);
        zp = absz;
    }
    snprintf(cmd + l, sizeof(cmd) - l, "timeout 60 %s --run flow.zer >flow.out 2>flow.err", zp);
    return system(cmd);
}

static void print_err(void) {
    FILE *e = fopen(ZT("/tmp/_zer_flow.err"), "r");
    if (!e) return;
    char line[512];
    int shown = 0;
    while (fgets(line, sizeof(line), e) && shown < 3) {
        if (strstr(line, "error") || strstr(line, "TRAP")) { fprintf(stderr, "      %s", line); shown++; }
    }
    fclose(e);
}

int main(void) {
    find_zerc();
    Buf b = {0};
    for (int ti = 0; ti < FT_COUNT; ti++) {
        TypeRow r = type_row((FlowType)ti);
        FlowSite sites[FS_COUNT];
        int n = 0;
        for (int si = 0; si < FS_COUNT; si++)
            if (site_valid((FlowSite)si, r.flags)) sites[n++] = (FlowSite)si;
        build_program(&b, &r, sites, n);
        total += n;
        if (run_program(&b) == 0) { passed += n; continue; }
        /* name the cells: one site per program */
        for (int i = 0; i < n; i++) {
            build_program(&b, &r, &sites[i], 1);
            if (run_program(&b) == 0) { passed++; continue; }
            failed++;
            fprintf(stderr, "  FAIL [%s x %s] — the value did not arrive intact (or did not build)\n",
                    r.name, site_name(sites[i]));
            print_err();
        }
    }
    free(b.p);
    printf("=== flow-matrix: %d/%d cells correct ===\n", passed, total);
    return failed ? 1 : 0;
}
