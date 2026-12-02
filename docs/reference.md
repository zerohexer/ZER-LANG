# ZER(C) Language Reference

**Zero Error Risk C Extension**
**Compiler:** `zerc` | **Target:** Any platform GCC supports

---

## LEXICAL STRUCTURE

### Comments

**DESCRIPTION**
Two comment forms, exactly as in C: `//` runs to the end of the line, and
`/* ... */` spans any number of lines. Block comments do **not** nest — the first
`*/` ends the comment, so commenting out a region that already contains a
`/* */` comment leaves its tail as code. Use `//` on each line, or
`comptime if (0) { ... }` (which still has to parse), to disable a region.
A `/*` with no closing `*/` is a compile error ("unterminated block comment"),
as in C — it does not silently turn the rest of the file into a comment. A source
file may not contain a NUL byte (everything after one would be ignored), so the
compiler refuses such a file outright.

```zer
// a line comment
/* a block comment
   spanning lines */
u32 main() {
    u32 x = 1; // trailing comment
    /* inline */ x += 1;
    return x - 2;
}
```

<!-- audit: expect-error: expected -->
```zer
/* outer /* inner */ this tail is CODE, not comment */
u32 main() { return 0; }
```

---

## PRIMITIVE TYPES

### u8, u16, u32, u64

**DESCRIPTION**
Unsigned integers of 8, 16, 32, and 64 bits respectively.
Auto-zeroed on declaration. Overflow wraps (defined behavior, never UB).

**SYNTAX**
```zer
u8 a;           // 0
u16 b = 1000;
u32 c = 0xDEAD;
u64 d = 123456789;
```

**NOTES**
- No implicit narrowing: `u8 x = 300;` is a compile error. Use `@truncate(u8, 300)` or `@saturate(u8, 300)`.
- No implicit sign conversion: `u32 x = -1;` is a compile error. Use `@bitcast(u32, -1)`.
- Shift by >= width returns 0 (defined, not UB).

**SEE ALSO**
i8..i64, @truncate, @saturate, @bitcast

---

### i8, i16, i32, i64

**DESCRIPTION**
Signed integers of 8, 16, 32, and 64 bits respectively.
Auto-zeroed on declaration. Overflow wraps (defined behavior).

**SYNTAX**
<!-- audit: fragment -->
```zer
i32 x = -42;
i64 big_value = 1000;
i8 small = @truncate(i8, big_value);    // keeps the low 8 bits
```

**NOTES**
- Same rules as unsigned: no implicit narrowing, no implicit sign conversion.

**SEE ALSO**
u8..u64

---

### uN, iN — Arbitrary-Width Integers

**DESCRIPTION**
Integers of any bit width from 1 to 128 — `u21`, `i48`, `u3`, `u128`, etc.
`u` = unsigned, `i` = signed (two's complement). First-class native types:
declare, assign, and use all operators. Stored in the smallest native carrier
that holds N bits; arithmetic wraps at 2^N (unsigned) or sign-extends (signed),
so the width is honest. The standard widths (u8/16/32/64, i8/16/32/64) stay
their own keywords; `uN`/`iN` covers every other width.

**SYNTAX**
```zer
u21 addr = 2097151;      // 21-bit, range [0, 2^21-1]
u21 next = addr + 1;     // wraps to 0 at 2^21
i12 delta = -2048;       // signed 12-bit, range [-2048, 2047]
u3  flag  = 7;           // sub-byte
u48 big;                 // 48-bit

u32 wide = 300;
u3  narrow = (u3)wide;   // C-style cast — truncates to 3 bits, so 4
```

**NOTES**
- Widths 1..128. Same no-implicit-narrowing rule as u8..u64 — narrow explicitly with either `@truncate(u21, big)` or a C-style cast `(u21)big`. Both wrap to N bits, not to the carrier width (BUG-946: `(u3)300` is 4, not 44).
- Arithmetic on bare integer literals is `u32`, so `u21 x = 1000 + 500;` is rejected (u32→u21 narrowing). Write a fitting literal (`u21 x = 1500;`) or use `uN`-typed operands (`u21 a = 1000; u21 x = a + 500;` — this wraps at 2^N).
- Carrier = smallest native int ≥ N bits (`u21` → `uint32_t`); the compiler masks arithmetic results to N bits so the wrap is at 2^N, not the carrier width.
- A single sub-byte scalar is just a `uN`. For named bit-FIELDS of a register use bit-slices `reg[hi..lo]`: a `packed struct` lays each `uN` field out in its byte-sized CARRIER (`u3` occupies a whole `u8`), so it is not a bit-level overlay.
- `alloc(u12, n)` / `alloc(i48, n)` allocate arrays of an arbitrary width like any primitive.
- `>64`-bit arithmetic (`u128` …) works but is emulated (multi-word). For hand-tuned big-int, use the `@addc`/`@subb`/`@mulw` carry primitives.
- A cast to a `uN`/`iN` wraps to N bits wherever it appears — an initializer, a plain assignment, an index, a comparison operand, a global constant: `(u32)(u2)6` is 2 in every position.
- A global or `static` of a type wider than 64 bits takes an initializer built from integer literals with `+ - * & | ^ ~` and casts (`u128 G = 0xFFFF_FFFF_FFFF_FFFF + 1;` is 2^64). A shift, a division or a name there is refused — assign the value at run time. A `comptime` function or comptime local wider than 64 bits is refused: compile-time evaluation is 64-bit.

**SEE ALSO**
u8..u64, i8..i64, @addc, @subb, @mulw, @truncate

---

### usize

**DESCRIPTION**
Pointer-width unsigned integer. Auto-detected from GCC at compile time
(32-bit or 64-bit). Override with `--target-bits N`.

**SYNTAX**
<!-- audit: fragment -->
```zer
const [*]u8 data = "hello";
u32 value;
*u32 ptr = &value;
usize len = data.len;
usize addr = @ptrtoint(ptr);
```

**NOTES**
- Returned by `@size(T)`, `@offset(T, field)`, `@ptrtoint(ptr)`.
- Returned by `.len` on arrays and slices.

**SEE ALSO**
@size, @ptrtoint

---

### f32, f64

**DESCRIPTION**
IEEE 754 floating-point numbers. 32-bit and 64-bit.

**SYNTAX**
```zer
f32 temp = 36.6;
f64 precise = 3.14159265358979;
```

**NOTES**
- A float literal combined with an `f32` takes the f32's precision: `x + 0.1`
  (with `f32 x`) is ONE f32 operation on `0.1` rounded to f32, not a double
  operation rounded afterwards (BUG-1223). The same at every value-flow position
  (`y += 0.1`, `?f32 o = x + 0.1`, a return, an argument), and the comptime fold
  rounds the same way.
- Digit-group underscores are allowed in numeric literals for readability and
  are ignored by the value: `1_000.5`, `3.141_592`, `1e1_0` (and `1_000_000`
  for integers).
- A literal too large for the type becomes an **infinity**, which is a normal
  IEEE value and works at both global and function scope:
  ```zer
  f64 huge = 1e400;         // +inf
  f64 low  = -1e400;        // -inf
  f64 tiny = 1e-400;        // underflows to 0.0
  ```
  This is the same "arithmetic gets a defined value" rule that makes integer
  overflow wrap and float-to-int saturate — no trap, no undefined behaviour.
- Converting a float to an integer SATURATES and maps NaN to 0. See
  *Converting a float to an integer* in the SAFETY section.

---

### bool

**DESCRIPTION**
Boolean type. Only `true` or `false`. NOT an integer — no bool-to-int
or int-to-bool coercion.

**SYNTAX**
```zer
bool ready = true;
bool done = false;
```

**EXAMPLE**
```zer
bool flag = true;
if (flag) { go(); }      // OK
u32 x = flag;             // COMPILE ERROR — bool is not integer
bool b = 1;               // COMPILE ERROR — int is not bool
if (x) { }                // COMPILE ERROR — x is u32, not bool
```

**NOTES**
- Switch on bool must be exhaustive: both `true` and `false` arms required.
- Comparisons (`==`, `<`, etc.) return bool.
- An EXPLICIT C-style cast converts in both directions and is well-defined —
  what is banned is the *implicit* coercion above, not the conversion:

```zer
u32 main() {
    bool t = true;
    u32 n = 42;
    u32 a = (u32)t;        // 1  — a bool is always exactly 0 or 1
    bool c = (bool)n;      // true — any non-zero becomes true
    bool d = (bool)0;      // false
    if (a != 1) { return 1; }
    if (!c) { return 2; }
    if (d) { return 3; }
    return 0;
}
```

  `(bool)n` is emitted as `!!n`, so a cast can never produce a bool holding a
  value outside {0, 1} — the exhaustive `switch` on a bool stays sound.
  `@bitcast` is the one bit-level door into a bool (`@truncate` / `@saturate`
  refuse a bool target), and it is GUARDED like the enum doors (BUG-1448):
  `@bitcast(bool, (u8)2)` — or a bool field of a struct / container / packed
  overlay, or an optional's presence byte, reached by a `@bitcast` — traps at the
  point of forgery with `@bitcast produced a bool that is neither true nor false`.

---

### Literals

**DESCRIPTION**
Integer literals are decimal, hexadecimal (`0x`), or binary (`0b`); `_` digit
separators are ignored anywhere after the first digit of the NUMBER — `1_000`,
`0x4002_0014` and a trailing `1_` are fine, but `0x_FF` is an error ("expected hex
digit after '0x'": the prefix must be followed by a digit). There is **no octal**:
`0o17` is a syntax error, and a leading zero is just decimal (`017` is
seventeen, not fifteen as in C). A bare integer literal is `u32`; a literal too
big for 32 bits (`0x1_0000_0000`) initialises a `u64` fine.

**A literal expression takes the width of what it meets.** An expression made
only of literals (`~0xFFF`, `1 << 40`, `0 - 1`) is computed at the width of the
variable it initialises or is assigned to, the parameter it is passed to, the
value it is returned as — and of the wider integer it is combined or compared
with. So the page-align idiom works on a `u64` exactly as written, and the
three spellings below agree:

```zer
u64 page_a(u64 x) { return x & ~0xFFF; }            // ~0xFFF is computed as a u64
u64 page_b(u64 x) { x &= ~0xFFF; return x; }
u64 page_c(u64 x) { u64 m = ~0xFFF; return x & m; }

u32 main() {
    u64 addr = 0x1234_5678_9ABC;
    if (page_a(addr) != 0x1234_5678_9000) { return 1; }
    if (page_a(addr) != page_b(addr)) { return 2; }
    if (page_a(addr) != page_c(addr)) { return 3; }
    u64 ones = 0xFFFF_FFFF_FFFF_FFFF;
    if (!(ones == ~0)) { return 4; }                // ~0 is all ones at u64 here
    if ((addr & 0xFFFF_F000) != 0x5678_9000) { return 5; }   // an explicit 32-bit mask stays one
    return 0;
}
```

Only when nothing wider is involved does the expression stay `u32` (`u32 w = ~0xFF;`
is `0xFFFF_FF00`). In a shift the rule applies to the value being shifted — `~0 << n`
with a `u64` count `n` shifts sixty-four ones — and never to the count.

A **character literal** `'A'` is a `u8`. It widens to `u32` / `u64`
implicitly; it does not convert to a signed type (`i8 c = 'A';` is an error).
Escapes, shared with string literals: `\n \t \r \\ \0 \xHH`, plus `\'` in a
character and `\"` in a string. Any other escape is a compile error (`'\q'` is
"invalid escape sequence in character literal"; in a string, "invalid escape
sequence in string"). A string literal MAY span lines: a raw line break inside the
quotes is part of the string (one `\n` byte; a CRLF file contributes `\r\n`), so
`"ab` + newline + `cd"` has `.len` 5.

**EXAMPLE**
```zer
u32 main() {
    u32 dec  = 1_000_000;        // decimal, underscores ignored
    u32 hex  = 0x4002_0014;      // hexadecimal
    u32 bin  = 0b1010_0101;      // binary
    u32 lead = 017;              // DECIMAL 17 — there is no octal
    u64 big  = 0x1_0000_0000;    // wider than 32 bits: fine in a u64
    u8  ch   = 'A';              // character literal: a u8 (65)
    u32 wide = 'A';              // widens implicitly
    u8  nl   = '\n';             // escapes: \n \t \r \\ \' \0 \xHH
    u8  quote = '\'';
    u8  byte = '\x7F';
    const [*]u8 s = "tab\there\x21\\\"\n";   // string escapes: \n \t \r \\ \" \0 \xHH

    if (dec != 1000000)    { return 1; }
    if (hex != 0x40020014) { return 2; }
    if (bin != 165)        { return 3; }
    if (lead != 17)        { return 4; }
    if (big != 4294967296) { return 5; }
    if (ch != 65 || wide != 65) { return 6; }
    if (nl != 10)          { return 7; }
    if (quote != 39)       { return 8; }
    if (byte != 127)       { return 9; }
    if (s.len != 12)       { return 10; }
    if (s[8] != 33)        { return 11; }   // '\x21' is '!'
    return 0;
}
```

---

### void

**DESCRIPTION**
Return type only. Cannot declare void variables.

**SYNTAX**
```zer
void do_work() { }
```

**NOTES**
- `?void` is valid — `struct { u8 has_value; }` with NO `.value` field.
- Used as return type for `push_checked()` and similar try-operations.

---

## COMPOUND TYPES

### T[N] — Fixed Array

**DESCRIPTION**
Fixed-size array. Size goes between type and name (NOT after name like C).
Every index access is bounds-checked. Compile-time constant indices, and indices
whose range the compiler can prove, are checked at compile time.

An index the compiler cannot prove gets an **auto-guard**, and the auto-guard's
runtime form is an early `return` of the function's zero value — **not** a trap.
That is a real behavioural difference from `[*]T`, which traps:

| container | unprovable index, out of range at run time |
|---|---|
| `T[N]` (fixed array) | auto-guard: the enclosing function returns its zero value, silently |
| `[*]T` (slice) | `_zer_trap` — `SIGTRAP`, with the file and line |

So a fixed-array access that goes out of range does not crash: it abandons the
rest of the function and hands the caller a zero. When the function's return
type HAS no zero value — a non-null `*T`, or an enum with no variant equal to 0 —
there is nothing to hand back, and the guard TRAPS instead (BUG-1222; it used to
return NULL / a non-variant). Inside `@critical` or a held
lock the guard traps instead (an early return would leak the interrupt-disable or
the mutex) — see "SAFETY RULES YOU WILL HIT". If you want the loud behaviour
everywhere, index a slice, or write the explicit `if (i >= N) { ... }`, which
also removes the guard entirely. A counted loop whose counter PROVABLY runs past
the end is a compile error, not a guard — see "Bounds: four verdicts".

**SYNTAX**
```zer
u8[256] buf;              // 256 bytes, auto-zeroed
u32[4] values;            // 4 u32s
i32[3][3] matrix;         // 3x3 multi-dimensional
```

An array type may have at most 64 dimensions. A type is read left to right, so
`u32[2][3] grid` is THREE rows of `u32[2]` — the LAST size in the type is the FIRST
index (`grid[0..2][0..1]`), the reverse of C's `uint32_t grid[2][3]`:

```zer
u32[2][3] grid;               // 3 rows, each a u32[2]
u32 main() {
    grid[2][1] = 5;           // row 2 (< 3), column 1 (< 2)
    // grid[1][2] = 5;        // COMPILE ERROR — 2 is out of bounds for size 2
    return grid[2][1] - 5;
}
```

A `?` in front makes an array of OPTIONALS, whatever follows it: `?u32[4]`,
`?*Task[4]`, `?[*]u8[4]` are each four optionals (BUG-1687 made the slice spelling
follow the rule). Without the `?`, `[*]u8[4]` is a slice of `u8[4]` arrays — for an
array of slices, name the slice type first (`typedef [*]u8 Bytes; Bytes[4] parts;`).

```zer
u8[3] data;
typedef [*]u8 Bytes;
u32 main() {
    ?[*]u8[2] maybe;            // two optional slices
    Bytes[2] parts;             // two slices
    data[1] = 5;
    maybe[1] = data[0..3];
    parts[0] = data[1..3];
    if (maybe[0]) |s| { return 1; }
    if (maybe[1]) |s| { if (s[1] != 5) { return 2; } } else { return 3; }
    if (parts[0][0] != 5) { return 4; }
    return 0;
}
```

**EXAMPLE**
```zer
u32[4] scores;
scores[0] = 100;
scores[3] = 200;          // OK — index 3 < 4
scores[4] = 300;          // COMPILE ERROR — index 4 >= 4

u32 i = get_index();
scores[i] = 50;           // auto-guard — if i >= 4 the function returns early

// Range propagation: proven-safe indices have ZERO overhead
for (u32 j = 0; j < 4; j += 1) {
    scores[j] = j;        // proven j in [0,3] — no bounds check emitted
}

// Inline call range: function return range proves index safe
u32 hash(u32 key) { return key % 4; }
scores[hash(42)] = 10;    // hash returns [0,3] — no bounds check, zero overhead
```

**FIELDS — READ-ONLY**
`.len` → usize — Array length (compile-time constant)

It is a constant, so it is not an assignment target: `a.len = n` and `&a.len` are
compile errors.

**COERCION**
T[N] auto-coerces to [*]T at function calls, var-decl init, and return:

```zer
u8[256] buf;
void process([*]u8 data) { }

u32 main() {
    process(buf);              // auto-coerces: { .ptr=buf, .len=256 }
    return 0;
}
```

**INITIALISING AN ARRAY — there is no array literal**
ZER has no `{1, 2, 3}` array initializer (in a declaration, an assignment, or a
struct field). An array starts auto-zeroed; set the elements you need. For a
read-only BYTE table, a string literal with `\xHH` escapes is the idiom — it is a
`const [*]u8` and indexes like an array. For a table of wider values, write a
function with a `switch` (a `comptime` function if every argument is constant).

**ARRAYS ARE VALUES IN A DECLARATION, BUT A PARAMETER ALIASES THE CALLER**
`u32[3] b = a;` COPIES the array — writing `b` leaves `a` unchanged. An array
PARAMETER does not copy: `void f(u32[3] a)` receives the caller's array (as in
C), so a write through `a` is visible to the caller. Pass `[*]T` when you mean
"a view of the caller's buffer" and copy into a local when you mean "my own
copy". Because it is a view, a `volatile` or `const` array may be passed only to
a parameter declared the same way (`u32 rd(volatile u32[4] a)`); passing it to a
plain `u32[4]` parameter is a compile error. Copying a whole array to or from a
`volatile` one (`c = regs.fifo;`) is done element by element through volatile
accesses.

```zer
const [*]u8 BITS = "\x01\x02\x04\x08";        // read-only byte table

u32 prime(u32 i) {                          // a table of wider values
    switch (i) {
        0 => { return 2; }
        1 => { return 3; }
        2 => { return 5; }
        default => { return 7; }
    }
}

void poke(u32[3] a) { a[0] = 7; }           // writes the CALLER's array

u32 main() {
    u32[3] a;                               // { 0, 0, 0 }
    a[1] = 10;
    u32[3] b = a;                           // a copy
    b[1] = 99;
    if (a[1] != 10) { return 1; }           // a unchanged
    poke(a);
    if (a[0] != 7) { return 2; }            // the parameter aliased a
    if (BITS[2] != 4) { return 3; }
    if (prime(2) != 5) { return 4; }
    return 0;
}
```

<!-- audit: expect-error: expected expression -->
```zer
u32 main() { u32[3] a = { 1, 2, 3 }; return a[0]; }
```

**NOTES**
- Size must be a compile-time constant.
- Returning a local array as a slice is a compile error (dangling pointer).
- BUT returning a **sub-slice or `&`-element of a slice/pointer PARAMETER** is
  allowed — it's a view into the caller's buffer, not your stack:
```zer
[*]u8 trim([*]u8 s, u8 c) {                  // drop leading c's
    u32 i = 0;
    while (i < s.len && s[i] == c) { i += 1; }
    return s[i..s.len];                      // OK — view of the param
}
*u8 first([*]u8 s) { return &s[0]; }         // OK
```
  The compiler still rejects a *caller* that passes a local and lets the result
  escape (`g_global = trim(local_buf)` is an error); using the result while the
  buffer is alive is fine. No lifetime annotations needed.

**SEE ALSO**
[*]T

---

### [*]T — Dynamic Pointer to Many

**DESCRIPTION**
A fat pointer: `{ *T ptr; usize len; }`. Carries a pointer AND its length.
Every index access is bounds-checked. Reads as "pointer to many T".

This is ZER's replacement for C's `T*` when pointing to arrays/buffers.
Preferred over `[]T` (which is deprecated).

**SYNTAX**
```zer
[*]u8 name;               // pointer to many bytes
[*]Task items;            // pointer to many Tasks
const [*]u8 msg = "hi";  // string literal (read-only)
```

**EXAMPLE**
```zer
void process([*]u32 data) {
    for (u32 i = 0; i < data.len; i += 1) {
        data[i] += 1;     // bounds-checked: i < data.len
    }
}

u32[8] arr;

u32 main() {
    process(arr);              // auto-coerces: T[N] → [*]T
    return 0;
}
```

**FIELDS — READ-ONLY**
- `.ptr` → *T — Raw pointer to first element
- `.len` → usize — Number of elements

Both are readable and neither is writable. `s.len = n`, `s.len += n`, `s.ptr = p` and
`&s.len` / `&s.ptr` are compile errors, at every depth and through every route (a struct
field, an array element, a global, a pointer auto-deref, a value unwrapped from an
`orelse`). The header is what makes bounds checking mean anything — every index emits a
check against `.len` — so a writable header forges the bound: `s.len = 100; s[50] = 1;`
would pass the check and write past the storage.

Build a view by SLICING (`a[i..j]`), which produces a header the compiler can vouch for.
A user struct may still have fields named `ptr` or `len`; the rule applies to slices and
arrays, not to the names.

**SUB-SLICING**
```zer
buf[0..3]                  // elements 0,1,2 (exclusive end)
buf[2..]                   // element 2 through end
buf[..5]                   // elements 0-4
```

**ANY ELEMENT TYPE**
The element may be anything a variable can have: a primitive, `uN`, an enum, a
struct, a union, a `Handle(T)`, a pointer (`[*]?*T`), a value optional
(`[*]?u32`), a function pointer, or another `[*]T`. Each element type gets one
named C typedef, so two views of the same element type are the same C type and
may be assigned, passed and returned freely. (Before BUG-1027 every element kind
past primitive/struct/union was named `_zer_slice_u128` and read with a 16-byte
stride — an enum slice returned the wrong element.)

```zer
enum State { idle, run }
struct Job { u32 id; }
typedef u32 (*Op)(u32);
u32 dbl(u32 x) { return x * 2; }

u32 count_run([*]State s) {
    u32 n = 0;
    for (u32 i = 0; i < s.len; i += 1) { if (s[i] == State.run) { n += 1; } }
    return n;
}

u32 main() {
    State[3] st;
    st[1] = State.run;
    st[2] = State.run;
    if (count_run(st) != 2) { return 1; }        // T[N] -> [*]T for an enum element
    Job a; Job b;
    a.id = 5; b.id = 7;
    ?*Job[2] ptrs;
    ptrs[0] = &a; ptrs[1] = &b;
    [*]?*Job view = ptrs;                       // pointer elements
    if (view[1]) |t| { if (t.id != 7) { return 2; } } else { return 3; }
    ?u32[2] maybe;
    maybe[0] = 9;
    [*]?u32 mv = maybe;                          // value-optional elements
    u32 got = mv[0] orelse 0;
    if (got != 9) { return 4; }
    Op[2] ops;
    ops[0] = dbl; ops[1] = dbl;
    [*]Op fns = ops;                             // function-pointer elements
    if (fns[1](4) != 8) { return 5; }            // indexed call is bounds-checked
    return 0;
}
```

**NOTES**
- `[]T` is deprecated. Use `[*]T` instead. `[]T` emits a warning.
- String literals are `const [*]u8`, not `char*`.
- Cannot be null. Use `?[*]T` for nullable.

**SEE ALSO**
T[N], *T, []T

---

### []T — Slice (DEPRECATED)

**DESCRIPTION**
Same as `[*]T`. Deprecated — compiler warns "use [*]T instead".
Kept for backward compatibility. Will be removed in v1.0.

**SYNTAX**
```zer
[]u8 data;                 // WARNING: use [*]u8 instead
```

**SEE ALSO**
[*]T

---

### *T — Pointer to One

**DESCRIPTION**
Non-null pointer. The compiler guarantees `*T` is never null.
Must be initialized at declaration.

Auto-derefs for field access: `ptr.field` works (no `->` needed).

**SYNTAX**
```zer
Task my_task;
*Task t = &my_task;
t.priority = 5;            // auto-deref, like ptr->priority in C
```

**EXAMPLE**
```zer
struct Task { u32 id; u32 priority; }

void set_priority(*Task t, u32 p) {
    t.priority = p;        // auto-deref
}
```

**ERRORS**
<!-- audit: expect-error: requires an initializer -->
```zer
*Task t;                   // COMPILE ERROR — non-null pointer requires initializer
                           // use ?*Task for nullable
```

**NOTES**
- No pointer arithmetic. `ptr + 1` is a compile error. Use indexing or @ptrtoint.
- Indexing a `*T` (`ptr[i]`) is a COMPILE ERROR — `*T` is one object and carries no
  length, so the access cannot be bounds-checked (it would be a silent buffer overflow).
  Use `[*]T` (a slice — it carries a length and is bounds-checked) for a collection, or
  dereference to read the single pointee: `*ptr` (or `ptr.field` for a field).
- A `*T` **field or array element** is zero (NULL) until assigned, because every aggregate
  is auto-zeroed (`H w;`, `alloc(H)`, a Pool/Slab/Arena slot, an element of `*T[N]` via a
  typedef). A local or parameter `*T` can never be NULL (it needs an initializer), so the
  compiler checks the LOAD of a `*T` out of memory instead: reading such a field before it
  is assigned traps with `read of a null non-null pointer` — on hosted AND bare-metal
  targets. Assigning the field (`w.p = &x;`) and taking its address (`&w.p`) are not loads.
  The `.ptr` of an empty (zero) slice is the same case. Use `?*T` for a field that is
  legitimately absent.

**SEE ALSO**
?*T, [*]T, *opaque

---

### ?*T — Optional Pointer (Nullable)

**DESCRIPTION**
Pointer that might be null. Must unwrap before use.
Zero overhead — represented as a plain C pointer where NULL = none.

**SYNTAX**
```zer
Task[4] table;
?*Task find_task(u32 id) {
    if (id < 4) { return &table[id]; }
    return null;
}

u32 main() {
    ?*Task maybe = null;
    ?*Task found = find_task(2);
    return 0;
}
```

**EXAMPLE**
<!-- audit: expect-error: cannot access field 'id' on type '?*Task' -->
```zer
Task slot;
?*Task find_task(u32 id) { return &slot; }

void demo() {
    ?*Task maybe = find_task(42);

    // COMPILE ERROR — must unwrap first:
    maybe.id = 1;

    // Correct — unwrap with if:
    if (maybe) |t| {
        t.id = 1;              // t is *Task, guaranteed non-null
    }

    // Correct — unwrap with orelse:
    *Task t = maybe orelse return;
    t.id = 1;
}
```

**SEE ALSO**
*T, ?T, orelse, if-unwrap

---

### ?T — Optional Value

**DESCRIPTION**
Carries a value or nothing. Implemented as a struct with `has_value` flag.
Must unwrap before use.

**SYNTAX**
```zer
?u32 result;               // struct { u32 value; u8 has_value; }
?bool flag;                // struct { u8 value; u8 has_value; }
?void status;              // struct { u8 has_value; } — NO .value field!
```

A literal assigned to a `?T` is checked against `T`: `?u8 a = 200;` compiles and
`?u8 a = 300;` does not (BUG-1224 — narrow payloads used to be refused outright).

**EXAMPLE**
```zer
?u32 safe_divide(u32 a, u32 b) {
    if (b == 0) { return null; }
    return a / b;
}

u32 main() {
    u32 result = safe_divide(10, 3) orelse 0;  // default to 0
    return 0;
}
```

**NOTES**
- `?void` has ONE field (`has_value`). Everything else has TWO (`value` + `has_value`).
- Returning `null` sets `has_value = 0`.
- Returning a value sets `has_value = 1` and stores the value.
- A value optional cannot be COMPARED directly — `opt == 5`, `opt < n`,
  `opt == other_opt` are all compile errors. Only `opt == null` / `opt != null`
  is allowed. The reason is that a comparison would read the payload without
  consulting `has_value`, and auto-zero makes an absent `.value` equal to 0, so
  `if (x == 0)` would pass silently on a value that is not there. Unwrap first:
  `if (x) |v| { … v == 5 … }` or `(x orelse 0) == 5`. The parentheses are
  REQUIRED: `orelse` binds loosest of all operators, so `x orelse 0 == 5` parses
  as `x orelse (0 == 5)` and is rejected ("orelse fallback type 'bool' doesn't
  match 'u32'"). A NULL-SENTINEL optional (`?*T`, `?FuncPtr`) IS the pointer at
  runtime and compares normally.

```zer
u32 main() {
    ?u32 x = 5;
    if ((x orelse 0) == 5) { return 0; }   // parentheses required: orelse binds loosest
    return 1;
}
```
- `??T` (an optional of an optional) is a compile error, and so is an optional of a
  builtin CONTAINER — `?Arena`, `?Pool(T, N)`, `?Slab(T)`, `?Ring(T, N)`, `?Barrier`,
  `?Semaphore(N)` — a container is a unique resource addressed by name, not a value
  (declare the container itself, or hold a `*Barrier` / `*Semaphore`). `?T[N]` is an
  ARRAY of optionals and `?Handle(T)` / `?[*]T` / `?*opaque` are all fine.

**SEE ALSO**
?*T, orelse, if-unwrap

---

### *opaque — Type-Erased Pointer

**DESCRIPTION**
Equivalent to C's `void*`. Cannot be dereferenced without casting back.
Provenance-tracked: the compiler remembers what type was cast in, and
rejects casting out to a different type.

**SYNTAX**
<!-- audit: fragment -->
```zer
Task my_task;
*opaque raw = @ptrcast(*opaque, &my_task);
```

**EXAMPLE**
<!-- audit: expect-error: source has provenance '*Task' but target is '*Motor' -->
```zer
struct Task { u32 id; }
struct Motor { u32 rpm; }
Task task;

void demo() {
    *opaque ctx = @ptrcast(*opaque, &task);   // provenance = *Task
    *Task t = @ptrcast(*Task, ctx);           // OK — matches provenance
    *Motor m = @ptrcast(*Motor, ctx);         // COMPILE ERROR — wrong type
}
```

**NOTES**
- Extern/cinclude pointers have unknown provenance (type_id=0) — cast check skipped.
- Level 1-5 *opaque tracking catches UAF through malloc/free. See docs/ZER_OPAQUE.md.

**SEE ALSO**
@ptrcast, cinclude

---

## DECLARATIONS

### struct

**DESCRIPTION**
User-defined aggregate type. No `struct` keyword needed in usage.
All fields auto-zeroed.

**EXAMPLE**
```zer
struct Task {
    u32 id;
    const [*]u8 name;          // const: a string literal is read-only
    u32 priority;
    ?*Task next;
}

u32 main() {
    Task t;                    // no 'struct' prefix (unlike C)
    t.id = 42;
    t.name = "worker";
    t.priority = 3;
    t.next = null;
    if (t.name.len != 6) { return 1; }
    return 0;
}
```

**NOTES**
- No semicolon after closing `}` (unlike C).
- A string literal is read-only data, so a field that holds one must be
  `const [*]u8`; with a plain `[*]u8 name` field, `t.name = "worker"` is
  rejected ("string literal is read-only — use 'const [*]u8' for string storage").
- Pool/Slab/Ring/Arena cannot be struct fields or union variants ("Pool/Ring/Slab/Arena
  cannot be struct fields — must be global or static variables"). Declare the
  allocator as a global and keep the data in the struct.
- A struct may reference ITSELF through a pointer — `struct Node { u32 v; ?*Node next; }`
  — and may reference any struct declared EARLIER in the file. It cannot reference one
  declared LATER: there is no forward declaration, so a mutually-referencing pair
  (`A` holds `?*B`, `B` holds `?*A`) is not expressible with plain structs. Use
  `container` for that shape (containers bind their field types at instantiation, so
  `container A(T) { ?*B(T) x; } container B(T) { ?*A(T) y; }` compiles), or merge the two
  into one struct with a variant tag. Tracked in `docs/limitations.md`.

**SEE ALSO**
packed struct, enum, union

---

### packed struct

**DESCRIPTION**
Struct with no padding between fields. Emits `__attribute__((packed))`.
Used for hardware registers, network packets, binary protocols.

**SYNTAX**
```zer
packed struct SensorPacket {
    u8 id;
    u16 temperature;      // unaligned — ZER handles safely
    u8 checksum;
}   // exactly 4 bytes, no padding
```

**NOTES**
- `&p.field` of a field whose alignment exceeds 1 is a possibly-misaligned pointer. A
  local that holds it is tracked (dereferencing it is refused); storing it into a STRUCT
  FIELD or ARRAY ELEMENT (`H h = { .p = &pkt.temperature };`, `h.p = &pkt.temperature;`)
  is a compile error, because an aggregate cannot carry the misalignment fact and a later
  access would fault on strict-alignment targets (Cortex-M0, strict RISC-V). Copy the value
  out of the packed field instead.

**SEE ALSO**
struct, move struct

---

### move struct

**DESCRIPTION**
Struct with ownership transfer semantics. Passing to a function or assigning to another variable transfers ownership — the original variable becomes invalid. Use after transfer is a compile error.

Used for types representing unique resources: file descriptors, hardware handles, DMA buffers, one-shot tokens. Prevents double-close, double-use, and accidental aliasing of unique resources.

ZER is copy-by-default (opposite of Rust). `move struct` opts IN to ownership tracking for the ~5% of types that need it.

**SYNTAX**
```zer
move struct FileHandle { i32 fd; }

FileHandle f;
f.fd = 42;

// Pass to function — ownership transferred
consume(f);
f.fd;                // COMPILE ERROR — use after move

// Assignment — ownership transferred
move struct Token { u32 kind; }
Token a;
a.kind = 1;
Token b = a;         // a transferred to b
a.kind;              // COMPILE ERROR — use after move
```

**SAFETY**
- Use after move → compile error
- Double move (pass twice) → compile error
- A move struct inside a wrapper is still ONE owner: `?Token` (moving out with
  `orelse` twice, or passing the optional twice, is a double move), a struct or
  array field, and a `@cast` to a distinct typedef of it (`@cast(DT, a)` moves `a`).
  A pointer capture `if (o) |*t|` BORROWS — moving `o` invalidates `t`.
- Copying a struct that CONTAINS a move struct, a pointer or a Handle out of a
  dereference (`H copy = *hp;`) is refused — the copy would be a second owner the
  compiler cannot tie back. Read the fields you need (`u32 v = hp.v;`) instead.
- A move struct cannot be MOVED OUT of a global or a `static` (BUG-1572): a global
  has no single owner, so `consume(g); consume(g);` or `Token b = g; Token c = g;`
  would move it twice. Keep the global as the owner and pass `&g` (a borrow); moving
  a fresh value INTO the global (`g = { .kind = 1 };`) is fine.

**SEE ALSO**
struct, shared struct

---

### enum

**DESCRIPTION**
Named integer constants. Values are `i32` internally.
Switch on enum must be exhaustive — missing a variant is a compile error.

**SYNTAX**
```zer
enum State { idle, running, blocked, done }
```
The commas between variants are optional (`enum E { a b c }` parses), a trailing
comma is fine, and an enum must have at least one variant — `enum E { }` is a compile
error (it would have no value to hold).

**EXAMPLE**
```zer
enum State { idle, running, blocked, done }
void start() { }
void work() { }
void wait_io() { }
void finish() { }

u32 main() {
    State s = State.idle;      // qualified access

    switch (s) {
        .idle    => { start(); }
        .running => { work(); }
        .blocked => { wait_io(); }
        .done    => { finish(); }
    }
    return 0;
}

// Explicit values and gaps:
enum ErrorCode { ok = 0, warn = 100, err, fatal }
// ok=0, warn=100, err=101, fatal=102

// Negative values:
enum Direction { left = -1, center = 0, right = 1 }
```

**NOTES**
- An enum converts to an integer only EXPLICITLY, with a cast: `(u32)e`,
  `(i32)State.done`. There is no implicit enum→int (`u32 v = e;` is an error)
  and no int→enum cast at all — use `@try_enum` (checked, returns `?E`) or
  `@bitcast` (traps on a non-variant).
- Every variant must have a DISTINCT value (BUG-1440): `enum Cmd { start = 1, stop, reset = 2 }`
  is a compile error because `stop` is implicitly 2. C allows such aliases; ZER cannot,
  because a switch and `@try_enum` identify a variant by its value. A value must also fit
  `i32` — a literal above `i32` range is rejected, including one above 2^63 (BUG-1441).
- Enums compare with `==` / `!=` against a variant.
- Dot syntax required: `State.idle`, not bare `idle`.
- Switch arms use `.variant => { }` syntax.
- An enum with NO variant equal to 0 (`enum E { a = 5, b = 6 }`) cannot be zero-initialized:
  a bare `E g;` is a compile error, and inside an aggregate (a struct field, an array
  element, an `alloc(S)` slot, a field left out of a designated initializer) the zero is
  caught when it is READ — `read of an enum holding 0, which is not one of its variants`
  traps. Assign the field before reading it, or give the enum a zero variant.

```zer
enum Code { ok, warn = 5, err }

u32 main() {
    Code c = Code.err;
    u32 v = (u32)c;                 // 6 — explicit
    i32 w = (i32)Code.warn;         // 5
    if (v != 6 || w != 5) { return 1; }
    if (c != Code.err) { return 2; }
    Code back = @try_enum(Code, v) orelse Code.ok;
    if (back != Code.err) { return 3; }
    return 0;
}
```

<!-- audit: expect-error: cannot initialize 'v' of type 'u32' with 'Code' -->
```zer
enum Code { ok, err }
u32 main() { Code c = Code.err; u32 v = c; return v; }
```

**SEE ALSO**
switch, union

---

### union (Tagged)

**DESCRIPTION**
Tagged union. Tag is set automatically on assignment.
Must switch to access variant — direct field access is a compile error.

**SYNTAX**
```zer
struct Ack { u32 seq; }

union Message {
    SensorData sensor;
    Command command;
    Ack ack;
}
```

**EXAMPLE**
```zer
Message msg;
msg.sensor = read_sensor();     // sets tag to .sensor

switch (msg) {
    .sensor  => |data| { process(data); }   // immutable capture
    .command => |*cmd| { cmd.x = 5; }       // mutable capture (pointer)
    .ack     => |a|    { confirm(a); }
}

msg.sensor.temperature;         // COMPILE ERROR — must switch first
```

**NOTES**
- Mutable capture `|*v|` takes a pointer to the original union variant.
- An ARRAY variant cannot be captured `|*v|` — that would be a pointer to an array,
  which ZER does not have (the same rule as `*u32[4]`). Capture it by value `|v|` to
  read it, or wrap the array in a struct variant and capture that.
- Mutating the switched-on union's variant inside a capture arm is a compile error —
  and so is writing anything that CONTAINS it: `switch (w.u)` refuses `w = w2;`,
  `w = { .u = … };` and a write through a pointer to `w` (`pw.u.p = …`). When the
  switched union is reached through a pointer (`switch (pw.u)`), a write that reaches
  a union of that type in any object is refused (it may be the same bytes); writing a
  sibling field (`w.k = 3;`) stays legal.
- Writing the whole variant (`msg.ack = a;`) sets the tag. A **partial** write into a
  variant (`msg.sensor.temperature = 5;`) or a **compound** assignment (`u.count += 1;`)
  also makes that variant active — and if a DIFFERENT variant was active, the union is
  first reset to zero, so the other variant's bytes can never be read as the new one (a
  compound op on a newly activated variant starts from 0). Within the active variant both
  behave normally. Such a write through a path with a side effect (`arr[next()].v.x = 1`)
  or a VOLATILE read (`arr[hv % 4].n += 1` with `volatile u32 hv`) is a compile error —
  take a pointer to the union in a local first (or read the index into a local).
- A mutable capture `|*v|` points INTO the variant, so it is valid only while the arm runs
  and the union keeps that variant. Two rules keep it that way:
  - it cannot be stored anywhere (assigned, put in a struct literal, returned, handed to a
    function that keeps it) — the variant could change after the arm;
  - inside the arm, a call to a function that may assign a variant of the same union
    TYPE (directly, through a pointer, through a global, or in a callee of its own) is a
    compile error, and so is a call through a function pointer — its target is unknown.
  Reading a value OUT of the variant (`u32 n = v.count;`, `*T p = v.ptr;`) is always fine;
  so is a callee that only reads. When you need to call a function that changes the
  union, capture by value (`|v|`, a copy) and write the result back after the switch.

<!-- audit: expect-error: cannot call 'reset' while -->
```zer
struct Buf { *u32 ptr; }
union Slot { u64 raw; Buf buf; }
Slot g;
u32[4] storage;
void reset() { g.raw = 0; }          // assigns the OTHER variant
u32 main() {
    Buf b = { .ptr = &storage[0] };
    g.buf = b;
    switch (g) {
        .buf => |*v| { reset(); *v.ptr = 1; }   // COMPILE ERROR — v would point at `raw`
        .raw => |r| { }
    }
    return 0;
}
```

**SEE ALSO**
enum, switch

---

### Function

**DESCRIPTION**
Function declaration. Return type before name (like C).
All parameters are by value unless pointer — except a fixed array `T[N]`, which
refers to the caller's array (see T[N]).

**SYNTAX**
```zer
u32 add(u32 a, u32 b) {
    return a + b;
}
```

**EXAMPLE**
```zer
?u32 safe_divide(u32 a, u32 b) {
    if (b == 0) { return null; }
    return a / b;
}

void greet([*]u8 name) {
    // ...
}
```

**NOTES**
- `void` return = no return value.
- `?T` return = can return `null` for failure.
- `static` functions are module-internal (not visible to importers).


**DECLARATION ORDER, PROTOTYPES, RECURSION**
- A function may be called before its definition — there are no forward
  declarations to maintain. A bodyless prototype (`u32 f(u32 x);`) is also
  accepted and is harmless as long as it AGREES with the definition — the parameter
  types, their count and the return type must be the same, or the definition is a
  compile error (BUG-1584; `keep` may differ, it is inferred); a bodyless declaration with NO definition anywhere
  is an extern (a C function — see cinclude / Variadic).
- Functions cannot be nested inside other functions, and there are no closures:
  pass a function pointer plus a context pointer (`*opaque`) the C way.
- Recursion works; it draws a warning ("function 'f' is recursive — unbounded
  stack growth on embedded"), and `--stack-limit` cannot bound it.
- Structs are passed and returned by value.

```zer
u32 main() {
    if (fact(5) != 120) { return 1; }      // defined below: fine
    Pair p = make(3);
    if (p.b != 4) { return 2; }
    return twice(0);
}

struct Pair { u32 a; u32 b; }
Pair make(u32 x) { Pair p = { .a = x, .b = x + 1 }; return p; }  // struct by value

u32 twice(u32 x);                          // optional prototype
u32 twice(u32 x) { return x * 2; }

u32 fact(u32 n) {                          // warning: recursive
    if (n <= 1) { return 1; }
    return n * fact(n - 1);
}
```

**THE ENTRY POINT — `main`**
The program starts at `main`. Its return value is the process exit status, so
`main` returns `void` (exit status 0) or an integer of at most 64 bits — a float,
optional, struct or pointer result is a compile error. `main` takes no
parameters, or exactly one `[*][*]u8` — the command line, one slice per argument,
`args[0]` being the program name. Every access is bounds-checked like any slice;
the compiler builds it from the C runtime's `argc`/`argv`. Any other parameter
list (`i32 argc`, `**u8 argv`, ...) is a compile error.

```zer
i32 printf(const *u8 fmt, ...);

u32 main([*][*]u8 args) {
    if (args.len < 1) { return 1; }           // args[0] is the program name
    for (usize i = 1; i < args.len; i += 1) {
        [*]u8 a = args[i];
        printf("arg %u: %.*s\n", (u32)i, (i32)a.len, a.ptr);
    }
    return 0;
}
```

<!-- audit: expect-error: 'main' takes no parameters, or exactly one -->
```zer
i32 main(i32 argc, [*][*]u8 argv) { return argc; }
```

---

### Function Pointer

**DESCRIPTION**
ZER supports two function pointer syntaxes — both produce the same type, both work everywhere, choose by style:

- **Variant 2A** — C-style, identical to kernel C. Requires typedef for arrays and inline-return-of-funcptr.
- **Variant 2C** — ZER-native (`*(args) -> ret name`), follows the `*T name` type-first convention, typedef-free in every position.

**SYNTAX — Variant 2A (C-style)**
```zer
u32 add(u32 a, u32 b) { return a + b; }
void on_evt(u32 e) { }
?u32 look(u32 k) { return k; }

void (*g_callback)(u32 event) = on_evt;    // global — MUST be initialized
?void (*g_optional)(u32) = null;           // optional — null = not set
struct Ops { u32 (*compute)(u32); }        // struct field
u32 apply(u32 (*op)(u32, u32), u32 x, u32 y);  // parameter
typedef u32 (*BinOp)(u32, u32);            // typedef
typedef ?u32 (*OptHandler)(u32);           // typedef — returns ?u32
BinOp[4] g_ops;                            // array of function pointers (via typedef)

i32 main() {
    u32 (*fn)(u32, u32) = add;             // local variable
    return (i32)fn(1, 2) - 3;
}
```

**SYNTAX — Variant 2C (ZER-native, typedef-free)**
```zer
u32 add2(u32 a, u32 b) { return a + b; }
void on_evt2(u32 e) { }
?u32 look2(u32 k) { return k; }

*(u32 event) g_cb2 = on_evt2;               // global; void return = no arrow
                                            // (MUST be initialized — see below)
?*(u32) -> u32 g_opt2 = null;               // nullable funcptr
*(u32) -> ?u32 g_look2 = look2;             // funcptr returning optional
struct Ops2 { *(u32) -> u32 compute; }      // struct field
u32 apply2(*(u32, u32) -> u32 op, u32 x, u32 y);  // parameter

// Cases that REQUIRED typedef in 2A — now inline in 2C:
?*(u32, u32) -> u32 [4] g_ops2;              // array of funcptrs — INLINE
*(u32, u32) -> u32 select_op(u32 kind);      // return-of-funcptr — INLINE

i32 main() {
    *(u32, u32) -> u32 fn = add2;           // local variable
    return (i32)fn(1, 2) - 3;
}
```

**ARRAYS OF FUNCTION POINTERS** work in both syntaxes, and the element type
should be NULLABLE:

```zer
u32 add(u32 a, u32 b) { return a + b; }
u32 mul(u32 a, u32 b) { return a * b; }
typedef u32 (*BinOp)(u32, u32);

u32 main() {
    ?*(u32, u32) -> u32 [3] ops;    // 2C, typedef-free
    ops[0] = add;
    ops[1] = mul;
    u32 acc = 0;
    for (u32 i = 0; i < 3; i += 1) {
        if (ops[i]) |f| { acc += f(6, 3); }   // unwrap per element; ops[2] is null
    }
    if (acc != 9 + 18) { return 1; }        // add(6,3) + mul(6,3)

    ?BinOp[2] td;                   // 2A, via typedef — same shape
    td[0] = add;
    if (td[0]) |f| { if (f(1, 2) != 3) { return 2; } }
    return 0;
}
```

A NON-nullable element type (`BinOp[3]`, `*(u32) -> u32 [3]`) is accepted but
should be avoided: auto-zero fills the array with NULL and ZER has no array
initializer, so every element starts out holding the one value its type forbids.
Assign every element before any use, or — better — use the `?` element type
above, where the unwrap makes the not-yet-registered case explicit.

Calling an element that was never assigned is **caught at run time** (BUG-1019):
every indirect call through a function pointer carries a null guard and traps
with `call through a null function pointer`. The guard is compiled in, so it
fires on bare metal too — where a raw jump through address 0 would otherwise land
on the reset vector or ordinary memory with nothing to notice it. The same guard
covers a struct field of funcptr type, and a plain local that was assigned from
either carrier. `__typeof__` is used to hoist the callee, so a side-effecting
callee expression such as `table[next()](a, b)` still evaluates exactly once. A
DIRECT call by name is never guarded.

This is a runtime check, not a compile-time proof: prefer `?BinOp[3]` with an
`if (ops[i]) |f|` unwrap, which turns the same question into a compile-time one.

`keep` on a funcptr parameter is written `*(keep *Handler)` — see the `keep`
section. An INDIRECT call cannot see its target, so ZER worst-cases every
reference-carrying parameter of a funcptr as `keep`: passing a stack pointer to
a callback is rejected whether the pointer is bare (`*T`), optional (`?*T`), or
a field of a by-value struct.

Discriminator: `*` BEFORE `(` is 2C; `*` INSIDE `(` is 2A. Both produce identical AST/types, so all downstream behavior (checker, IR, emitter, all 29 safety systems) is operator-agnostic — pick by readability.

**A NON-OPTIONAL FUNCTION POINTER REQUIRES AN INITIALIZER**, at global scope as
well as local. Auto-zero would otherwise leave it NULL and the call would be a
raw jump through address 0. For the register-a-callback-later idiom — which is
what a bare global funcptr usually means — use the optional and unwrap it:

```zer
?void (*saved_cb)(u32 val) = null;         // registered later

void register_cb(void (*cb)(u32 val)) { saved_cb = cb; }

void fire(u32 v) {
    if (saved_cb) |cb| { cb(v); }          // called only once registered
}
```

(The global sibling of this rule was missing until BUG-866: the local check had
grown a funcptr arm and the global one never did, so the same declaration was
accepted at file scope and rejected one scope deeper.)

**FIELD ACCESS RULE**

ZER uses `.` for ALL field access — values, pointers, Handles. No `->` operator in expressions. The `->` thin arrow is reserved for the 2C return-type separator (type-level only).

<!-- audit: fragment -->
```zer
Task v;                u32 a = v.id;     // value — direct access
*Task ptr = &v;        u32 b = ptr.id;   // pointer — compiler auto-derefs
Handle(Task) h = heap.alloc() orelse { return 1; };
                       u32 c = h.id;     // Handle — compiler auto-looks-up via heap.get(h)
heap.free(h);
```

Mental model is taught by visible types (`*T`, `?*T`, `Handle(T)`), not by the deref operator. Modeled on Rust/Zig — both modern systems languages use `.` everywhere.

**OPTIONAL FUNCTION POINTERS VS OPTIONAL RETURN**
```zer
void my_handler(u32 event) { }
?u32 my_lookup(u32 key) { return key + 1; }

// At declaration sites (var, param, field, global):
// ? wraps the function pointer → nullable funcptr
?void (*cb)(u32) = null;                   // nullable callback

// At typedef sites:
// ? is part of the return type → funcptr returning optional
typedef ?u32 (*Lookup)(u32 key);           // returns ?u32

// For nullable typedef'd funcptr, use ? on the typedef name:
?Lookup maybe_fn = null;                   // nullable Lookup

u32 main() {
    cb = my_handler;                       // assign function
    if (cb) |f| { f(42); }                 // unwrap before calling

    Lookup fn = my_lookup;
    u32 val = fn(42) orelse 0;             // unwrap return value
    return 0;
}
```

**EXAMPLE**
```zer
void my_handler(u32 event) { }

u32 main() {
    ?void (*callback)(u32) = null;
    callback = my_handler;
    if (callback) |cb| { cb(42); }   // safe — unwrap before calling
    return 0;
}
```

**SEE ALSO**
typedef, distinct typedef

---

### typedef / distinct typedef

**DESCRIPTION**
`typedef` creates an alias — interchangeable with the base type.
`distinct typedef` creates a new type — NOT interchangeable. Use `@cast` to convert.

A `const` distinct POINTER typedef makes the pointee read-only, exactly like
`const *T` — writing through it, or laundering the const away with
`@cast`/`@ptrcast`/`@pun`, is a compile error:
```zer
distinct typedef *u32 MyPtr;
const MyPtr cg = g;
*cg = 7;                        // COMPILE ERROR — write through const pointer
*u32 m = @ptrcast(*u32, cg);    // COMPILE ERROR — cannot strip const
u32 v = *cg;                    // OK — reading is fine
```

**SYNTAX**
```zer
typedef u32 Milliseconds;              // alias — u32 and Milliseconds are same
distinct typedef u32 Celsius;          // distinct — NOT interchangeable
distinct typedef u32 Fahrenheit;
```

**EXAMPLE**
<!-- audit: expect-error: @cast between unrelated distinct types -->
```zer
distinct typedef u32 Celsius;
distinct typedef u32 Fahrenheit;

void demo() {
    Celsius c = @cast(Celsius, 100);       // wrap: u32 → Celsius
    u32 raw = @cast(u32, c);              // unwrap: Celsius → u32
    Fahrenheit f = @cast(Fahrenheit, c);   // COMPILE ERROR — cross-distinct
}
```

**COMPOUND TYPES**
Distinct typedef works with all compound types. The wrapped type's operations are preserved:
```zer
struct Motor { u32 speed; }
distinct typedef ?u32 MaybeId;       // orelse, if-unwrap, == null all work
distinct typedef *Motor SafeMotor;   // deref (*p), field access (p.speed) work
distinct typedef [*]u8 Text;         // indexing (t[0]), .len, sub-slice work
distinct typedef Point Vec2;         // field access (v.x, v.y) works
```

**SEE ALSO**
@cast

---

### const

**DESCRIPTION**
Compile-time constant. Value must be known at compile time.

A `const` integer is usable **anywhere a compile-time constant is required** —
array sizes, `Pool` / `Ring` counts, and arithmetic over those. A `const` slice
initialised from a string literal is the way to declare a global string.

**SYNTAX**
```zer
const u32 MAX = 100;
const [*]u8 NAME = "ZER";    // in .rodata (flash on embedded)
```

**EXAMPLE**
```zer
const u32 RX_CAP = 64;
const u32 SLOTS  = 8;

struct Frame { u32 len; }

u8[RX_CAP] rx_buffer;          // const as an array size
u8[RX_CAP * 2] scratch;        // arithmetic over consts folds too
Pool(Frame, SLOTS) frames;     // and as an allocator count
Ring(Frame, SLOTS) inbox;

const [*]u8 BANNER = "ready\n";

i32 main() {
    u8[RX_CAP] local;
    local[0] = 1;
    rx_buffer[RX_CAP - 1] = 2;
    if (@size(u8[RX_CAP]) != 64) { return 1; }
    if (BANNER.len != 6) { return 2; }
    return 0;
}
```

**NOTES**
- The bound is still checked against the *resolved* size: with `const u32 N = 4`,
  `u8[N] b; b[9] = 1;` is a compile error, not a runtime trap.
- A **mutable** global is not a constant. `u32 N = 4; u8[N] b;` is rejected —
  ZER has no variable-length arrays.
- A `const` global is emitted as a C `const` object (read-only data — flash on
  embedded), and its value is FOLDED wherever a constant is needed, so a const may
  initialise another global and derive from other consts:
  `const u32 A = 5; const u32 B = A + 1; u32 G = B;` is fine (`G` starts at 6).
- A string literal is read-only. `[*]u8 S = "x";` is rejected at global and
  local scope alike; declare it `const [*]u8`.
- **Where `const` attaches.** On a VALUE type `const` qualifies the VARIABLE, not
  the type; on a pointer or slice it makes the TARGET read-only (`const *T`,
  `const [*]T`, `?const *T`). So it applies wherever a variable is declared — a
  global, a local, a `static`, and a PARAMETER (`u32 f(const u32 x)` cannot assign
  `x`; `const S s` cannot assign `s.v`; a pointer field of `s` is still writable
  through). A struct FIELD, union variant or container field is not a variable, so
  `struct S { const u32 id; }` is a compile error rather than a silently ignored
  qualifier: declare the struct variable `const`, or hold the data behind a
  `const *T`. `const ?*T` is refused for the same reason (the `const` would land on
  the optional, not the target) — write `?const *T`. `const volatile *T` keeps both
  qualifiers (a read-only register).

**SEE ALSO**
comptime, static, Pool, Ring

---

### Global variable initializers

**DESCRIPTION**
A global's initializer must be a **compile-time constant**, because it becomes a
C file-scope initializer. This is checked in ZER terms, at the ZER line, over the
*whole* initializer expression — not just its outermost node.

**EXAMPLE**
```zer
const u32 BASE = 0x10;
const u32 NEXT = BASE + 1;        // a const may initialise another global: folded to 17

u32 A = 5;                         // literal
u32 B = BASE;                      // OK — folded to 16
u32 C = @truncate(u32, 300);       // native-width @truncate folds
u32 D = @popcount(0xF0);           // bit query with a constant argument
usize E = @size(u32) * 4;          // @size arithmetic
u32[NEXT] table;                   // and as an array size

u32 main() {
    if (B != 16 || NEXT != 17 || D != 4 || E != 16 || table.len != 17) { return 1; }
    return 0;
}
```

**NOTES**
- Rejected anywhere in the initializer, not only at the top: a **function call**
  (`u32 G = f() + 1;`), and any intrinsic that does not lower to a constant —
  every `@atomic_*`, the `@cpu_*` / `@port_in*` / `@mmu_*` / `@tlb_*` / `@cache_*`
  runtime reads, `@probe`, `@expect`, `@saturate`, `@bitcast`, `@addc` / `@subb` /
  `@mulw`, and `@truncate` to a non-native `uN`/`iN` width.
- An assignment inside an initializer (`u32 G = (x = f());`) is reachable and is
  checked the same way.
- A struct global takes a designated initializer (`S g = { .x = 1 };`, nested
  structs included); there is no array-literal syntax, so an ARRAY global cannot be
  initialised from a literal. A global initializer may name a `const` global, a
  function, an enum variant, the address of a global (`&g`, `&g.f`, `&g[2]`), a
  global ARRAY (its address — `[*]u8 s = buf;`, `buf[0..2]`) and a fixed array's
  `.len`; it may NOT name a mutable global's VALUE anywhere in the expression
  (`u32 x = m + 1;` is an error — not a compile-time constant).

**SEE ALSO**
const, comptime, @size

---

### static

**DESCRIPTION**
On local variables: persists across function calls (like C).
On functions: internal to module (not visible to importers).

**SYNTAX**
```zer
void count() {
    static u32 n;
    n += 1;
}

static void helper() { }    // not exported
```

**NOTES**
- A static local is initialised ONCE, before the program runs, so its initializer
  must be a compile-time constant — a literal, a `const`, an address of a global.
  `static u32 b = l;` naming a local (or a call, or a mutable global) is refused
  (BUG-1213); initialise it to a constant and assign on first use.
- Globals may be used above their declaration (BUG-1214) — every top-level name is
  visible to every function in the file. The exception is a TYPE position: a constant
  used as an array size, a `Pool` / `Ring` / `Semaphore` count or a `comptime` call in
  one (`u8[N] buf;`, `Pool(T, N) p;`) must be declared ABOVE that use — types are
  resolved in declaration order ("undefined identifier 'N'").

---

## CONTROL FLOW

### if / else

**DESCRIPTION**
Conditional execution. Braces ALWAYS required (no braceless one-liners).
`else if` is supported; one chain may have at most 256 `else if` links — use a
`switch`, a table, or a helper per range beyond that.

**SYNTAX**
```zer
bool condition = true;
bool a = false;
bool b = true;
void handle_a() { }
void handle_b() { }
void handle_neither() { }

u32 main() {
    if (condition) {
        // body
    }

    if (a) {
        handle_a();
    } else if (b) {
        handle_b();
    } else {
        handle_neither();
    }
    return 0;
}
```

**ERRORS**
<!-- audit: expect-error: expected '{' -->
```zer
if (x > 5) return 1;      // COMPILE ERROR — braces required
```

---

### for

**DESCRIPTION**
C-style for loop. No `++` or `--` — use `+= 1` / `-= 1`.
Loop variable is scoped to the loop body.

**SYNTAX**
```zer
void process(u32 i) { }

u32 main() {
    for (u32 i = 0; i < 10; i += 1) {
        process(i);
    }
    return 0;
}
```

**ERRORS**
<!-- audit: expect-error: expected expression at '+' -->
```zer
for (u32 i = 0; i < 10; i++) { }   // COMPILE ERROR — no ++
```

---

### while

**DESCRIPTION**
Loop while condition is true. Braces required.

**SYNTAX**
```zer
bool running = true;
u32 polls;
void poll() {
    polls += 1;
    if (polls == 3) { running = false; }
}

u32 main() {
    while (running) {
        poll();
    }
    return 0;
}
```

---

### do-while

**DESCRIPTION**
Execute body at least once, then check condition. C-style `do { } while (cond);`.

**SYNTAX**
```zer
const u32 BUSY_FLAG = 1;
u32 polls;
u32 read_register() { polls += 1; if (polls < 3) { return BUSY_FLAG; } return 0; }

u32 main() {
    u32 val = 0;
    do {
        val = read_register();
    } while ((val & BUSY_FLAG) != 0);     // a condition must be bool
    return polls - 3;
}
```

**NOTES**
- Braces required around body.
- `break` and `continue` work as expected.
- The condition of `if`, `while`, `do-while` and `for` must be `bool` (an `if`
  may also take an optional for unwrapping). An integer is not a condition:
  write `x != 0`. Every part of a `for` header may be omitted — `for (;;) { }`
  is an infinite loop, as is `while (true) { }`.

---

### for (range-based)

**DESCRIPTION**
Iterate over slice elements. `in` is a contextual keyword (not reserved).

**SYNTAX**
```zer
u32[4] data;
void process(u32 item) { }

u32 main() {
    [*]u32 data_slice = data;
    for (u32 item in data_slice) {
        process(item);
    }
    return 0;
}
```

**NOTES**
- The collection must be a variable or a FIELD PATH of one (`buf`, `o.items`,
  `o.inner.items`). A call, an element (`hs[k].s`) or any other expression is a parse
  error — the loop reads the collection again at every iteration, so it must be a
  place with no side effect that cannot change which object it names (BUG-1581: `for
  (x in pick().a)` used to call `pick()` once per iteration). Assign it to a local first.
- The length is read once, before the first iteration; every element access is
  bounds-checked against the live slice.
- Desugars to indexed for loop with bounds-checked access.

---

### switch

**DESCRIPTION**
Pattern matching on enums, integers, and bools.
Uses `=>` arrows. No `case` keyword. No fallthrough. No `break` needed.
Enum and bool switches must be exhaustive. Integer switches need `default`.

**SYNTAX**
```zer
enum State { idle, running, done }
void start() { }   void work() { }   void finish() { }
void ok() { }      void retry() { }  void fail() { }
void go() { }      void hold() { }

void dispatch(State state, u32 code, bool ready) {
    // Enum — exhaustive
    switch (state) {
        .idle    => { start(); }
        .running => { work(); }
        .done    => { finish(); }
    }

    // Integer — default required
    switch (code) {
        0 => { ok(); }
        1, 2 => { retry(); }      // multi-value arm
        default => { fail(); }
    }

    // Bool — exhaustive
    switch (ready) {
        true  => { go(); }
        false => { hold(); }
    }
}
```

**NOTES**
- Union switch uses capture syntax: `.variant => |val| { ... }`
- Mutable capture: `.variant => |*val| { val.field = 5; }`
- Optional `?T` switch: `default => |*v| { ... }` capture
  pattern works. `switch (v) { .red => ... }` works when inner is an
  enum. Dot-prefix arms on `?u32` / `?bool` (non-variant inner) are
  rejected — use `if (x) |v| { ... } else { ... }` instead. So are
  variant arms on a `?Union` (BUG-1203 — they used to reach GCC as
  undeclared names): unwrap first, `if (x) |u| { switch (u) { ... } }`.
- An arm body may be a single expression terminated by a comma instead of a
  `{ }` block: `0 => note(),`.
- An integer arm value may be any expression of the operand's type, evaluated at
  run time in arm order — the FIRST arm that matches runs (`y => { }` with a
  variable `y` is legal). Two CONSTANT arm values that are equal are a compile
  error ("duplicate switch arm value"): the later arm could never run.
- Switching on a `?Enum` with enum-dot arms is allowed; when the
  optional is **null, no arm runs** and control continues after the switch.

```zer
enum Color { red, green }
?Color pick(bool some) { if (some) { return Color.green; } return null; }
u32 hits;
void note() { hits += 1; }

u32 main() {
    u32 code = 2;
    u32 r = 0;
    // An arm body may be a single expression followed by a comma instead of a block.
    switch (code) {
        0 => note(),
        1, 2 => r = 7,
        default => { r = 99; }
    }
    if (r != 7) { return 1; }

    // Switching on an optional enum: when the optional is null, NO arm runs.
    switch (pick(false)) {
        .red   => { return 2; }
        .green => { return 3; }
    }
    switch (pick(true)) {
        .red   => { return 4; }
        .green => { r = 0; }
    }
    return r;
}
```

**SEE ALSO**
enum, union

---

### defer

**DESCRIPTION**
Runs a statement at scope exit, in reverse order of declaration.
Fires on ALL exit paths (return, break, continue, end of block).

Handle leaks are **compile errors** — allocating without `defer free()` (or returning/storing the handle) is rejected. The compiler error tells you exactly what to add.

The check is **per return path**: every reachable `return` — an early one, an `orelse { return; }` fallback, a `switch` arm, the silent return an array auto-guard inserts — must have released (or handed off) every allocation still live there. Freeing on SOME path does not count for the others. The usual fix is a `defer` right after the allocation succeeds:

```zer
struct Buf { u32 n; }
u32 pair() {
    *Buf a = alloc(Buf) orelse return;
    defer free(a);                      // covers the early return below
    *Buf b = alloc(Buf) orelse return;  // without the defer, `a` leaks HERE
    defer free(b);
    a.n = 1; b.n = 2;
    return a.n + b.n;
}
u32 main() { if (pair() != 3) { return 1; } return 0; }
```

The return VALUE is evaluated before the defers fire — `u32 v = 4; defer v = 8; return v;`
returns 4 (a defer that writes the returned local does not change what the caller receives).
A one-statement `defer stmt;` behaves exactly like `defer { stmt; }`, including the
shared-struct auto-lock.

`yield` and `await` are **banned** inside defer bodies — both directly and transitively (calling a function that yields is also rejected). Defer cleanup must be atomic; suspending mid-cleanup corrupts the coroutine state machine.

`defer` inside another `defer` body is also **banned** — the inner defer would run at the outer defer's execution time (scope exit), which is confusing and rarely what the programmer intends.

<!-- audit: expect-error: 'defer' cannot be nested inside another 'defer' body -->
```zer
void cleanup() { }
void f() {
    defer {
        defer { cleanup(); }   // COMPILE ERROR — 'defer' cannot be nested
    }
}
```

`orelse` with a **value or block fallback** works inside a defer body, like
anywhere else — the fallback is evaluated when the defer FIRES, not when it is
registered. The control-flow forms `orelse return` / `orelse break` /
`orelse continue` are banned there (they would leave the cleanup half-run), and
so is a `break` / `continue` / `goto` / `return` inside a fallback block.

```zer
?u32 maybe() { return null; }
u32 total = 0;
void use(u32 v) { total += v; }

void f() {
    u32 k = 1;
    defer use(maybe() orelse k);                     // reads k when the defer fires
    defer { maybe() orelse { total += 100; }; }      // block fallback
    k = 5;
}

u32 main() {
    f();
    if (total != 105) { return 1; }
    return 0;
}
```

<!-- audit: expect-error: cannot use 'orelse return' inside defer block -->
```zer
?u32 maybe() { return 3; }
void use(u32 v) { }

void f() {
    defer use(maybe() orelse return);   // COMPILE ERROR — would skip the rest of the cleanup
}
```

A forward `goto` may jump **over** a later `defer`. The defer is *armed* only
when its registration actually executes, so on the path that skips it the
defer never fires — no cleanup runs for an acquire that never happened:

```zer
u32 lock_count;
void acq() { lock_count += 1; }
void rel() { lock_count -= 1; }

void f(u32 err) {
    if (err == 1) { goto done; }   // jumps over the registration below
    acq();
    defer rel();                   // armed only on the path that reaches it
    lock_count += 100;
done:
    return;
}

u32 main() {
    f(1);                          // defer skipped -> never fires -> no stray rel()
    if (lock_count != 0) { return 1; }
    f(0);                          // defer registered -> fires at scope exit
    if (lock_count != 100) { return 2; }
    return 0;
}
```

**SYNTAX**
<!-- audit: skip -->
```zer
defer statement;
```

**EXAMPLE**
```zer
u32 lock;
bool failed;
void mutex_lock(*u32 m) { *m = 1; }
void mutex_unlock(*u32 m) { *m = 0; }
void cs_low() { }
void cs_high() { }
void do_work() { }

void transfer() {
    mutex_lock(&lock);
    defer mutex_unlock(&lock);     // runs last
    cs_low();
    defer cs_high();               // runs first (reverse order)

    if (failed) { return; }        // both defers fire
    do_work();
}   // defers fire: cs_high() then mutex_unlock()
```

**NOTES**
- Multiple defers in same scope run in LIFO order (last declared = first run).

---

### goto + labels

**DESCRIPTION**
Jump to a labeled location in the same function. Both forward and backward
jumps allowed. Safe because auto-zero prevents uninitialized memory and
defer fires on all scope exits.

**SYNTAX**
```zer
goto label_name;           // jump to label
label_name:                // label declaration (no semicolon needed)
```

**EXAMPLE**
```zer
const u32 SIZE = 64;
const u32 IRQ = 5;
?*opaque kmalloc(u32 size);          // C functions, declared for ZER
?*opaque request_irq(u32 irq);
void kfree(*opaque p);
?*opaque dev_buf;
?*opaque dev_irq;

// Forward goto — error cleanup pattern (replaces nested if):
u32 init() {
    *opaque buf = kmalloc(SIZE) orelse { goto fail; };
    *opaque irq = request_irq(IRQ) orelse { goto fail_irq; };
    dev_buf = buf;                   // success: the driver keeps both
    dev_irq = irq;
    return 0;

fail_irq:
    kfree(buf);
fail:
    return 1;
}

// Backward goto — retry loop:
void retry_loop() {
    u32 count = 0;
retry:
    count += 1;
    if (count < 5) { goto retry; }
}

// Forward goto — break out of nested loops:
void search(u32 n, u32 m, bool found) {
    for (u32 i = 0; i < n; i += 1) {
        for (u32 j = 0; j < m; j += 1) {
            if (found) { goto done; }
        }
    }
done:
    return;
}
```

**ERRORS**
```zer
goto nowhere;              // COMPILE ERROR — label 'nowhere' not found
goto inside defer block    // COMPILE ERROR — cannot use goto inside defer
duplicate labels           // COMPILE ERROR — label 'x' already defined
```

**NOTES**
- Labels are function-scoped — cannot goto between functions. There is no fixed
  limit on the number of labels in a function.
- A `goto` may not jump PAST a declaration into its scope when the code after
  the label reads that variable: it would hold whatever an earlier pass left
  there, not its declared value (for a non-null pointer, a function pointer or
  an enum without a 0 variant, not even a value of its type). Declare it before
  the goto. Skipping a declaration nothing after the label reads — the cleanup
  chain — is fine.
- A **forward** `goto` fires EVERY defer pending at the goto, in LIFO order —
  including the defers of scopes the label is still inside — and those defers do not
  fire again later. So after `goto out;`, code at `out:` runs with the function's
  cleanup already done: a use of a resource a pending `defer` released is a compile
  error (use after free), and a `defer x = 77;` has already written x. Put the label
  code that needs the resource before the goto, or move the defer after the label.
  (Measured 2026-09-24; the scope-based wording this note used to have described a
  rule the compiler does not implement — see docs/limitations.md.)
- A **backward** goto (a loop) fires only the defers registered after its label; a
  defer registered before the label stays pending and runs once, at scope exit.
- Labels work inside switch arms. A label inside a `defer` body is a compile
  error ("cannot place a label inside a defer body") — goto is banned there, so it
  could never be a jump target.
- A label inside a `@critical` or `@once` block is also a compile error. `goto` is
  banned inside both, so the only jump that could reach such a label comes from
  OUTSIDE — it would enter the section without disabling interrupts, or run the
  `@once` body again without its one-time guard.
- Backward goto is just a loop — same as `while(true)` with condition.

```zer
u32 rels;
void rel() { rels += 1; }

u32 leave(u32 k) {
    {
        defer rel();
        if (k == 1) { goto out; }   // LEAVES the inner scope: fires rel() first
    }
    rels += 10;
out:
    return rels;
}

u32 retry() {
    u32 n = 0;
    defer rel();
again:
    n += 1;
    if (n < 3) { goto again; }      // stays inside the defer's scope: does not fire it
    return n;                       // fires rel() once, here
}

u32 main() {
    if (leave(1) != 1) { return 1; }
    rels = 0;
    if (leave(0) != 11) { return 2; }
    rels = 0;
    if (retry() != 3 || rels != 1) { return 3; }
    return 0;
}
```

**SEE ALSO**
defer, break, continue

---

## OPTIONAL UNWRAPPING

### orelse

**DESCRIPTION**
Unwrap an optional value. If null, execute the fallback.

**SYNTAX**
```zer
?u32 get_value() { return 7; }
void log_error() { }

void demo() {
    u32 a = get_value() orelse 0;           // default value
    u32 b = get_value() orelse return;      // bare return (NO value!)
    for (u32 i = 0; i < 4; i += 1) {
        u32 c = get_value() orelse break;       // exit loop
        u32 d = get_value() orelse continue;    // skip iteration
    }
    u32 e = get_value() orelse {            // block fallback
        log_error();
        return;
    };
}
```

**ERRORS**
<!-- audit: expect-error: expected ';' after variable declaration -->
```zer
u32 val = get_value() orelse return 1;    // PARSE ERROR — orelse return is bare
```

**NOTES**
- `orelse return` has no value. The return value comes from the function's return type.
- For bool-returning functions, restructure to avoid orelse in return path.

**SEE ALSO**
?T, ?*T, if-unwrap

---

### if-unwrap

**DESCRIPTION**
Unwrap an optional in an if-condition. If non-null, the captured variable
holds the unwrapped value inside the body.

**SYNTAX**
```zer
?Point optional = null;

if (optional) |val| {
    // val is the unwrapped value (immutable)
}

if (optional) |*val| {
    // val is a mutable pointer to the unwrapped value
    val.x = 5;
}
```

**EXAMPLE**
```zer
?u32 safe_divide(u32 a, u32 b) {
    if (b == 0) { return null; }
    return a / b;
}
void use(u32 v) { }
void handle_error() { }

u32 main() {
    ?u32 result = safe_divide(10, 3);

    if (result) |val| {
        use(val);              // val is u32, guaranteed non-null
    } else {
        handle_error();
    }
    return 0;
}
```

**NOTES**
- `|val|` is a COPY of the payload. `|*val|` is a pointer INTO the optional the
  condition names, so a write through it changes that optional in place —
  whether it is a local, a global, a struct field (also through a pointer
  parameter), or an array element (the index is evaluated once).
- `|*val|` on an optional that is a field of a `packed struct` is a compile
  error ("mutable capture '|*v|' of a packed struct field would be a misaligned
  pointer"): capture by value and assign the field back.
- `|*val|` on an optional inside a `shared struct` is a compile error ("cannot
  capture an optional inside a shared struct by pointer"): the auto-lock covers
  only the condition, so writes through the capture would race. Capture by
  value and assign the field back as its own statement.
- On a `?*T` (or a nullable function pointer) `|*pp|` is a `**T` pointing at the
  optional itself: `*pp = &other` re-points the optional.

```zer
struct S { ?u32 w; }
struct P { u32 x; }
?u32 g;
?P gs;

void set(*S p) { if (p.w) |*v| { *v = 3; } }   // writes through the pointer

u32 main() {
    ?u32[2] arr;
    arr[1] = 5;
    if (arr[1]) |*v| { *v = 4; }     // array element, in place
    S s;
    s.w = 5;
    set(&s);
    g = 5;
    if (g) |*v| { *v = 6; }          // global, in place
    P one = { .x = 1 };
    gs = one;
    if (gs) |*v| { v.x = 8; }        // a field of the payload
    u32 a = arr[1] orelse 99;
    u32 b = s.w orelse 99;
    u32 d = g orelse 99;
    P dflt = { .x = 99 };
    P pe = gs orelse dflt;
    if (a != 4 || b != 3 || d != 6 || pe.x != 8) { return 1; }
    return 0;
}
```

**SEE ALSO**
orelse, ?T, ?*T

---

## BUILTIN ALLOCATORS

### alloc / free — Universal Heap Allocation (the default)

**DESCRIPTION**
The brainless, malloc-equivalent surface — `alloc` for allocation, `free` to
release. No `Slab`/`Pool`/`Arena` declaration, no `Handle`. It works for **any**
element type (structs and primitives), returns a **typed** pointer or slice
(never an untyped `void*`), and is fully tracked by zercheck at compile time
(use-after-free, double-free, and leak all caught). Reach for this first;
`Pool`/`Slab`/`Handle`/`Arena` (below) are the explicit-control options for when
you specifically want a named pool.

**SYNOPSIS**
<!-- audit: fragment -->
<!-- audit: fragment -->
```zer
u32 n = 16;
*Task  t  = alloc(Task) orelse return;      // one object      (like malloc(sizeof(Task)))
free(t);                                     // release a *T
[*]u32 xs = alloc(u32, n) orelse return;    // n objects, zeroed (like calloc(n, sizeof(u32)))
free(xs);                                    // release a [*]T
```

**FORMS**
- `alloc(T)` → `?*T` — one heap object of a **struct** type `T`.
- `alloc(T, n)` → `?[*]T` — a runtime-sized array of `n` `T` (T = struct **or**
  primitive: `alloc(u8, n)`, `alloc(u32, n)`, `alloc(Node, n)`). Memory is
  auto-zeroed (calloc semantics).
- `free(x)` → `void` — releases a `*T` or a `[*]T`. Dispatches on the shape.
  `x` must be the pointer `alloc` handed out: freeing a VIEW inside the
  allocation — a sub-slice that does not start at 0 (`s[1..4]`), or the address
  of an element / field (`&s[2]`) — is a compile error, directly or through a
  callee that frees its parameter (BUG-1230). A view reaching the free through a
  branch (`if (c) { s = b[2..6]; } free(s);`), an assignment, or the result of a
  call that returns such a view of its argument (`free(tail(b))`) counts too
  (BUG-1491).
- A pointer that names DIFFERENT allocations on different paths
  (`*T p = a; if (c) { p = b; }`) may be either after the join: freeing
  through it makes both "maybe freed", so a later use or free of `a` or `b` is
  refused (BUG-1490). The free-then-replace idiom
  (`if (c) { free(p); p = alloc(T) orelse return; }`) is unaffected.
- A freed pointer is dead wherever it is carried: handing a callee a struct
  (by value or `&`) whose field still holds a freed pointer is refused like
  passing the pointer itself (BUG-1225) — reset the field (`h.p = null;`) after
  the free. The same holds for a field of an array element (`arr[i].p`), a
  factory-returned struct, a value stored through an out-parameter, and a
  `move struct` handed to a callee that frees its field (BUG-1226..1229).
- A callee that frees a parameter must not be able to reach that allocation
  another way: passing it twice (`use_it(t, t)`), passing a `get()` view of the
  handle it frees, passing a pointer that is also a field of another argument,
  or while a global still holds it (`g = t; destroy(t);` — reset `g = null;`
  first) is refused at the call (BUG-1264). It must also be handed memory
  `alloc` gave out — not `&local`, a local array view, or an arena allocation
  (BUG-1258).
- `*u32 p = s.ptr;` is a view of the slice `s`: after `free(s)`, `p` is dead
  (BUG-1256). `&call()` — the address of a call's result — is refused; bind the
  result to a local first (BUG-1254).
- A program may `free(p)` a `*T` without ever calling `alloc(T)` itself (a
  release helper in a library) (BUG-1261).
- A store or read THROUGH a pointer that can only name one object is that
  object's store or read: `*?*T lp = &loc; *lp = a;` makes `loc` hold `a`, and
  `if (*lp) |q|` reads what `loc` holds — so a freed allocation is seen through
  either spelling (BUG-1366). The same holds for a global pointer initialised
  `&g` and never re-aimed. A pointer re-aimed between several objects (`lp =
  &l2;` on some path) stores into each of them MAYBE: a read of any of them after
  the free is refused until it is reset (`l1 = null;`).

<!-- audit: expect-error: designates the same allocation as argument -->
```zer
struct T { u32 v; }
u32 use_it(*T a, *T b) { free(b); return a.v; }   // b freed, then a read
u32 main() {
    *T t = alloc(T) orelse return;
    return use_it(t, t);                           // ERROR — a IS b inside the callee
}
```

<!-- audit: expect-error: use of freed value 'loc' -->
```zer
struct T { u32 v; }
u32 main() {
    ?*T loc = null;
    *?*T lp = &loc;                 // lp can only name loc
    *T a = alloc(T) orelse return;
    *lp = a;                        // the store `loc = a`
    free(a);
    if (loc) |q| { return q.v; }    // ERROR — loc holds the freed a
    return 0;
}
```
- Neither may run inside an `interrupt` handler or a `@critical` block — the
  libc heap lock may deadlock there — and the ban is TRANSITIVE: a helper that
  allocates or frees cannot be called from either context (BUG-1036: the
  `alloc(T, n)` / `free(slice)` forms were missed through a helper while the
  direct spelling and the `alloc(T)` form were caught).

<!-- audit: expect-error: cannot allocate inside interrupt handler -->
```zer
void helper() { ?[*]u8 b = alloc(u8, 16); if (b) |bb| { free(bb); } }
interrupt IRQ1 { helper(); }        // COMPILE ERROR — alloc reachable from an ISR
u32 main() { return 0; }
```

**EXAMPLE**
```zer
struct KvEntry { u32 key; u32 value; ?*KvEntry next; }
struct Bucket  { ?*KvEntry head; }
struct KvTable { u32 size; [*]Bucket buckets; }   // [*]T — no bound in the type

?*KvTable kv_table_create(u32 n) {
    *KvTable ht = alloc(KvTable) orelse return;         // one table
    ht.size = n;
    ht.buckets = alloc(Bucket, n) orelse {              // runtime-sized array
        free(ht);
        return null;
    };
    return ht;                                          // escapes in the returned struct
}

void kv_table_free(*KvTable ht) {
    free(ht.buckets);
    free(ht);
}
```

**ERRORS**
```zer
[*]u32 x = alloc(u32, 4) orelse return;
free(x);
x[0] = 1;              // COMPILE ERROR — use-after-free

free(x);
free(x);               // COMPILE ERROR — double free

[*]u32 y = alloc(u32, 4) orelse return;
return 0;              // COMPILE ERROR — 'y' never freed, never escaped (leak)

*u8 p = alloc(u8) orelse return;   // COMPILE ERROR — alloc(T) needs a STRUCT;
                                    // use alloc(u8, n) for a primitive array
```

**NOTES**
- `alloc(T)` is exactly `T.alloc_ptr()` under the hood (sugar); `alloc(T, n)` and
  the slice `free` are new. Prefer the `alloc`/`free` spelling in new code.
- A slice from `alloc(T, n)` **escapes** — you can store it in a returned struct
  and free it later (a runtime-sized collection that outlives the function that
  built it). This is what plain fixed arrays and `Arena` slices cannot do.
- Custom allocators (a bump allocator or object pool over one `alloc(T, N)`
  region) are ordinary ZER code — hand out slot **indices**, or hand out `*T`
  interior pointers (`*T p = &region[i]; return p;` where `region` is a heap
  slice or a slice param is allowed; `&local_array[i]` is still rejected).
- Uses `calloc` internally — same ISR restriction as `Slab` (`alloc` inside an
  interrupt handler → compile error; use `Pool` there).
- `free` needs a `*T` or `[*]T` — a cinclude `free(ptr)` on a raw C pointer is
  left alone (routes to C's `free`).
- A callee may free an **optional** parameter, or an optional field of a parameter,
  by unwrapping it: `void drop(?*T p) { *T q = p orelse return; free(q); }`. The
  caller sees that free — `drop(mp)` discharges `mp`, and a later unwrap of `mp`
  or a second free is an error. The `orelse return` path is the null path: nothing
  was there to free. The capture form `if (p) |q| { free(q); }` counts too — its
  else path is the null path. A free under an unrelated branch
  (`if (c) { free(q); }`) is still "may not be freed on all paths".
- After a free, `p = null;` / `h.p = null;` is a RESET of the variable or slot, not a
  use of the freed pointee. Re-unwrapping it after the reset is still refused.

**AN ALLOCATION HELD IN A GLOBAL**
A global that receives an allocation is tracked exactly like a local: a use
after `free(g)`, a second `free(g)`, and a read through a local ALIAS of it
(`g = s; free(g); s[0]`) are all compile errors. A global must also not be left
DANGLING when the function that freed it returns — reset it with `g = null;`
after the free. Only an OPTIONAL global can hold `null`, so a global that owns
an allocation should be declared `?*T` / `?[*]T`; for a non-optional one the
error says so ("a non-optional '[*]u32' global cannot be reset; declare it
'?[*]u32 g' …" — the diagnostic currently spells the type with the older `[]`).

```zer
struct W { u32 v; }
?[*]u32 gs;                        // optional, so it can be reset
?*W gp;

void init() { gs = alloc(u32, 4) orelse return; }
u32 fini() {
    [*]u32 s = gs orelse return;
    s[0] = 5;
    u32 v = s[0];
    free(s);
    gs = null;                     // reset: the global no longer dangles
    return v;
}

u32 main() {
    init();
    if (fini() != 5) { return 1; }
    gp = alloc(W);
    *W q = gp orelse return;
    q.v = 7;
    u32 r = q.v;
    free(q);
    gp = null;
    return r - 7;
}
```

<!-- audit: expect-error: use after free: 'g' is freed -->
```zer
[*]u32 g;
u32 run() {
    g = alloc(u32, 4) orelse return;
    free(g);
    return g[0];                 // ERROR — use after free through a global
}
u32 main() { return run(); }
```

**SEE ALSO**
Slab(T), Pool(T,N), Handle(T), Arena, alloc_ptr

---

### Pool(T, N) — Fixed-Slot Allocator

**DESCRIPTION**
Pre-allocated array of N slots with generation counters. Must be global.
Usable in an interrupt handler — no heap, no malloc, no locking; fixed at compile time.
Shared between one handler and main code only when every main-side operation is
inside `@critical` (see Ring(T, N)).

Every slot has a generation counter. When freed, the generation increments.
Accessing a freed slot with an old handle traps (generation mismatch).
Each pool (and slab) starts its generations at a value derived from its own
address, so a handle used with a DIFFERENT pool than the one that issued it —
`pb.get(h)` on an `h` from `pa`, even across a function call, a global or a Ring
— also traps, at `get` and at `free`, instead of returning the other pool's object.

**SYNOPSIS**
```zer
Pool(Task, 8) tasks;       // 8 slots for Task, global only
```

**METHODS**
- `.alloc()` → `?Handle(T)` — Allocate a slot (Handle). Returns null if all slots used.
- `.alloc_ptr()` → `?*T` — Allocate a slot (pointer). Returns null if all slots used.
- `.get(h)` → `*T` — Access by handle. Traps if gen mismatch.
- `.free(h)` → `void` — Free slot by handle, increment generation.
- `.free_ptr(p)` → `void` — Free slot by pointer. The pointer must be a slot start
  this pool handed out and still in use; anything else traps at run time (a double
  free, a foreign or interior pointer). Before BUG-1576 it never freed the slot.

A RECYCLED slot is zeroed before it is handed back, so the auto-zero guarantee
holds for the second and every later allocation of a slot, not only the first.
(It did not until BUG-861: a fresh page is calloc-clean, so the divergence only
appeared after the first free/alloc cycle — and a `?*T` field came back non-null
and dangling, which safe ZER could unwrap and dereference.) `Slab` behaves
identically, and `Arena.alloc` always has.

**EXAMPLE**
```zer
struct Task { u32 id; u32 priority; }
Pool(Task, 8) tasks;

u32 main() {
    Handle(Task) t = tasks.alloc() orelse { return 1; };
    tasks.get(t).id = 42;
    tasks.get(t).priority = 3;

    tasks.free(t);
    // tasks.get(t).id = 1;   // rejected at compile time: use-after-free
    return 0;
}
```

**ERRORS**
- Pool on stack → COMPILE ERROR — must be global
- `tasks.get(t)` after free → COMPILE ERROR (zercheck: use-after-free)
- `tasks.free(t)` twice → COMPILE ERROR (zercheck: double free)
- `tasks.alloc();` → COMPILE ERROR (ghost handle — must assign result)

**NOTES**
- Pool does NOT use heap. Safe for ISR and bare metal.
- `.get(h)` result is non-storable: `*Task t = tasks.get(h)` is a compile error.
  Must use inline: `tasks.get(h).field`. The rule sees through wrappers — a
  launder, a field that still carries a pointer, a struct-literal field
  (`W w = { .p = tasks.get(h) };`) and a `return` are all refused. A SCALAR read
  out of the slot (`u32 v = tasks.get(h).v;`) is a value and stays legal.
- N must be a compile-time constant.

**SEE ALSO**
Slab(T), Handle(T), Arena

---

### Slab(T) — Dynamic Growable Allocator

**DESCRIPTION**
Dynamic slab allocator. Grows on demand via calloc. Same Handle API as Pool
but not limited to a fixed count. Must be global.

NOT ISR-safe — calloc may use a global mutex that deadlocks in interrupt context.

**SYNOPSIS**
```zer
Slab(Task) heap;           // global only
```

**METHODS**
- `.alloc()` → `?Handle(T)` or `?*T` — target type picks the variant (see note below).
- `.alloc_ptr()` → `?*T` — explicit pointer form.
- `.get(h)` → `*T` — Access by handle. Traps if gen mismatch.
- `.free(x)` → `void` — Handle or `*T` — arg type picks the variant.
- `.free_ptr(p)` → `void` — explicit pointer form.

**Target-type routing:** `slab.alloc()` returns a Handle when the target
variable is `Handle(T)` / `?Handle(T)`, and a pointer when the target is
`*T` / `?*T`. `slab.free(x)` dispatches on the argument type. Explicit
`_ptr` forms remain supported.

**EXAMPLE**
```zer
struct Task { u32 id; const [*]u8 name; ?*Task next; }
Slab(Task) heap;

u32 main() {
    Handle(Task) t1 = heap.alloc() orelse { return 1; };
    defer heap.free(t1);    // released on EVERY exit — including `return 2` below
    heap.get(t1).id = 1;
    heap.get(t1).name = "first";

    Handle(Task) t2 = heap.alloc() orelse { return 2; };
    defer heap.free(t2);
    heap.get(t2).id = 2;
    return 0;
}
```

**ERRORS**
- `Slab.alloc()` in interrupt handler → COMPILE ERROR (calloc may deadlock)
- Same zercheck errors as Pool (UAF, double-free, ghost handle)

**NOTES**
- Use Pool for ISR-safe allocation with fixed count.
- Use Slab for dynamic allocation when count is unknown.
- Slab uses calloc internally — requires a heap (OS, RTOS, or custom allocator).

**SEE ALSO**
Pool(T,N), Handle(T), Arena

---

### Handle(T) — Slot Reference

**DESCRIPTION**
A 64-bit value: index (32 bits) + generation (32 bits). NOT a pointer.
Used to safely reference slots in Pool and Slab. Generation counter
prevents use-after-free with 100% detection (ABA-safe).

**SYNOPSIS**
<!-- audit: fragment -->
```zer
Handle(Task) h = pool.alloc() orelse { return 1; };
pool.free(h);
```

**EXAMPLE**
```zer
Pool(Task, 8) tasks;

u32 main() {
    Handle(Task) h = tasks.alloc() orelse { return 1; };
    tasks.get(h).id = 42;         // gen checked on every access

    Handle(Task) saved = h;        // copy the handle
    tasks.free(h);                 // gen incremented

    // Runtime: saved has old gen → mismatch → trap
    // Compile: zercheck catches this as use-after-free
    return 0;
}
```

**NOTES**
- Handle is a value type (u64). Can be copied, stored in structs, passed to functions.
- **Auto-deref:** `h.field` works — compiler auto-inserts `slab.get(h).field` with gen check. No need to write `.get()` explicitly.
- **const Handle:** `const Handle(Task) h` allows data mutation through auto-deref. Handle is a key (like `const int fd`), const key does NOT mean const data. You can't reassign `h`, but you CAN write to `h.field`.
- **if-unwrap:** `if (maybe) |t| { t.id = 42; }` works — immutable capture `|t|` still allows data mutation through Handle auto-deref.
- **Arrays:** `Handle(T)[N]` works — array of handles with auto-deref on elements.
- `?Handle(T)` is an optional handle — used as return type of `.alloc()`.
- For direct pointer access without Handle, use `alloc_ptr()` instead.

**EXAMPLE (array of handles)**
```zer
struct Task { u32 id; }
Slab(Task) heap;

u32 main() {
    Handle(Task)[4] tasks;
    for (u32 i = 0; i < 4; i += 1) {
        tasks[i] = heap.alloc() orelse { return 1; };
        tasks[i].id = i;          // auto-deref on array element
    }
    for (u32 i = 0; i < 4; i += 1) {
        heap.free(tasks[i]);
    }
    return 0;
}
```

**SEE ALSO**
Pool(T,N), Slab(T), alloc_ptr

---

### alloc_ptr / free_ptr — Direct Pointer from Slab/Pool

**DESCRIPTION**
Alternative to Handle that returns `*T` directly. Same Slab/Pool, but you get a
real pointer instead of a Handle. Tracked by zercheck at compile time — UAF, double-free,
cross-function free, and return-freed all caught. 100% compile-time safe for pure ZER code.

**SYNOPSIS**
```zer
*Task t = heap.alloc_ptr() orelse { return 1; };
t.id = 1;          // direct pointer deref — no gen check overhead
heap.free_ptr(t);   // zercheck marks t as FREED
```

**EXAMPLE**
```zer
struct Task { u32 id; u32 priority; }
Slab(Task) heap;

u32 main() {
    *Task t = heap.alloc_ptr() orelse { return 1; };
    defer heap.free_ptr(t);   // released on EVERY exit — including `return 2` below
    t.id = 42;
    t.priority = 3;

    *Task t2 = heap.alloc_ptr() orelse { return 2; };
    defer heap.free_ptr(t2);
    t2.id = 99;
    return 0;
}
```

**ERRORS**
```zer
heap.free_ptr(t);
t.id = 1;            // COMPILE ERROR — use-after-free

heap.free_ptr(t);
heap.free_ptr(t);     // COMPILE ERROR — double free

// Cross-function:
void destroy(*Task t) { heap.free_ptr(t); }
destroy(t);
t.id = 1;             // COMPILE ERROR — the compiler knows destroy() frees its parameter
```

**NOTES**
- `alloc_ptr()` returns `?*T` (null sentinel). Use `orelse` to unwrap.
- `free_ptr(*T)` finds the slot by pointer address and frees it. Argument type must match pool/slab element type — `*Motor` to `Task` pool is a compile error.
- Interior pointers tracked: `*u32 p = &t.id; free_ptr(t); *p` → compile error. A pointer to a field shares the parent's allocation.
- Can mix Handle and alloc_ptr on the same Slab/Pool.
- `const Handle(Task)` is a const KEY, not const data: `h.id = 42` through a const
  Handle compiles (like writing through a `const int fd`). See Handle(T).

```zer
struct Task { u32 id; }
Slab(Task) heap;
u32 main() {
    Handle(Task) h0 = heap.alloc() orelse { return 1; };
    const Handle(Task) h = h0;
    h.id = 42;                 // OK — const KEY, not const data
    u32 v = h.id;
    heap.free(h0);
    return v - 42;
}
```

- For `*opaque` (C interop), runtime checks (~1ns) cover the remaining cases the compiler can't track.
- GLOBALS: storing an `alloc_ptr` pointer in a global then
  freeing it requires resetting the global (`g = null;`) immediately after
  the free — before the function returns or calls another ZER function.
  Reading back a freed global, returning while it dangles, or calling ZER
  code in the free→reset window are all compile errors.
- INDIRECT CALLS: handles/pointers passed to a funcptr call are
  consume-maybe — after `fp(h)`, freeing or using `h` is a compile error.
  Pass data (`pool.get(h).field`) if the caller keeps ownership, or hand
  ownership entirely (caller stops touching `h`).
- VARIABLE-INDEX FREES: `heap.free(arr[k])` may free any tracked
  element of `arr` — mixing literal- and variable-index frees on the same
  array is a compile error in both orders.

**SEE ALSO**
Handle(T), Pool(T,N), Slab(T)

---

### Task.alloc() / Task.free() — Auto-Slab Allocation

**DESCRIPTION**
Allocate a struct without declaring a Slab. The compiler auto-creates a global
Slab per struct type behind the scenes. Same safety as explicit Slab. The
target type (or argument type for `free`) picks between Handle and `*T`
automatically — you write the same method name in both cases.

**SYNOPSIS**
```zer
struct Task { u32 id; }

u32 main() {
    // Handle path — target is Handle(T), routes to auto-Slab alloc:
    Handle(Task) h = Task.alloc() orelse { return 1; };
    h.id = 42;           // auto-deref
    Task.free(h);        // arg is Handle → free

    // Pointer path — target is *T, routes to auto-Slab alloc_ptr:
    *Task t = Task.alloc() orelse { return 1; };
    t.id = 42;           // direct deref
    Task.free(t);        // arg is *T → free_ptr

    // Explicit forms still work (same result as target-type routing):
    *Task p = Task.alloc_ptr() orelse { return 1; };
    Task.free_ptr(p);
    return 0;
}
```

**METHODS**
- `T.alloc()` → `?Handle(T)` or `?*T` — variant picked from target type
- `T.free(x)` → `void` — Handle or `*T` — variant picked from arg type
- `T.alloc_ptr()` → `?*T` — explicit pointer form (same as `T.alloc()` with `*T` target)
- `T.free_ptr(p)` → `void` — explicit pointer form (same as `T.free(p)` when p is `*T`)

**EXAMPLE**
```zer
struct Task { u32 id; u32 priority; }
struct Node { u32 value; }

u32 main() {
    // No Slab declaration needed — auto-created per struct type.
    // One method name for both forms; target type picks the variant.
    Handle(Task) t = Task.alloc() orelse { return 1; };
    defer Task.free(t);   // Handle arg — released on every exit, `return 2` included
    t.id = 42;

    *Node n = Node.alloc() orelse { return 2; };
    defer Node.free(n);   // *T arg
    n.value = 99;
    return 0;
}
```

**NOTES**
- One auto-Slab per struct type, program-wide (shared across modules like C's malloc heap).
- Uses `calloc` internally — same ISR restriction as Slab.
- `T.free()` type-checks argument — `*Motor` passed to `Task.free()` is a compile error.
- Can mix with explicit Slab/Pool in the same program.
- Uniform allocator vocabulary across ZER: Pool / Slab / Arena / Task sugar all use `alloc` / `free` (no `new` / `delete`).
- **Preferred spelling:** the free-standing `alloc(T)` / `free(x)` (see "alloc / free — Universal Heap Allocation" above) is the recommended surface for auto-slab allocation, and adds `alloc(T, n)` for runtime-sized arrays. `Type.alloc_ptr()` / `Type.free_ptr()` remain as equivalents.

**SEE ALSO**
alloc / free, Slab(T), Pool(T,N), Handle(T), alloc_ptr

---

### Ring(T, N) — Circular Buffer

**DESCRIPTION**
Fixed-size circular buffer. Must be global. Used for producer-consumer patterns
(e.g., UART RX/TX). Its head/tail/count bookkeeping is updated in several steps, so a
Ring shared between an interrupt handler and main code is accepted only when EVERY
main-side operation is inside `@critical` and only ONE interrupt handler uses it (the
handler cannot be interrupted by main; main's operation cannot be split by the
interrupt while interrupts are off). Any other sharing is a compile error.

**SYNOPSIS**
```zer
Ring(u8, 256) rx_buf;      // 256-byte circular buffer, global only
```

**METHODS**
- `.push(val)` → `void` — Push value. Overwrites oldest if full.
- `.push_checked(val)` → `?void` — Push value. Returns null if full.
- `.pop()` → `?T` — Pop oldest. Returns null if empty.

The pushed value must FLOW into `T` like any assignment: `Ring(u8, 4).push(k)` with a
`u32 k` is a compile error (no silent truncation), and a struct literal is typed
against `T` (`rq.push({ .v = 1 })`).

Discarding a `push_checked` result is a compile error: reporting overflow is its
entire purpose, so throwing the report away makes it identical to `push`. Write
`rb.push_checked(x) orelse { ... };`, or call `push` if dropping on overflow is
what you mean. Discarding a `pop()` result is allowed — that is a "drop one".

**EXAMPLE**
<!-- audit: compile-only: an interrupt handler (GCC refuses ISRs on hosted x86-64) -->
```zer
struct UartRegs { u32 DR; }
mmio 0x40011000..0x4001103F;
Ring(u8, 256) rx_buf;

// Producer (the one interrupt handler that touches rx_buf):
interrupt USART1 {
    volatile *UartRegs uart = @inttoptr(*UartRegs, 0x40011000);
    u8 byte = @truncate(u8, uart.DR);
    rx_buf.push_checked(byte) orelse {
        // buffer full — drop the byte
    };
}

// Consumer (main loop) — every main-side operation inside @critical:
u32 drain() {
    u32 sum = 0;
    bool more = true;
    while (more) {
        more = false;
        @critical {
            if (rx_buf.pop()) |byte| {
                sum += (u32)byte;
                more = true;
            }
        }
    }
    return sum;
}

u32 main() {
    return drain();
}
```

**NOTES**
- N must be a compile-time constant.
- Shared with an interrupt handler: every main-side `push`/`pop` inside `@critical`,
  and one handler only — two handlers could preempt each other mid-update. The same
  rule covers `Pool`, `Slab` and `Arena` (and `Slab` / `alloc` are refused inside an
  interrupt handler anyway).
- A spawned thread may not use a global Ring at all (its head / tail / count are
  plain fields, so two threads would corrupt them), and a Ring cannot be a field of
  a `shared struct` either (no Pool / Ring / Slab / Arena can). To pass data between
  threads, put a plain array plus its indices in a `shared struct` (every access is
  auto-locked), or use `@atomic_*` on the indices.
- `pop()` returns `?T` — null when the Ring is empty. For an OPTIONAL element that is a
  nested optional, unwrapped one level at a time; for a pointer or funcptr element the
  result is a nullable pointer:
  ```zer
  Ring(?u32, 4) q;
  u32 X = 7;
  Ring(*u32, 4) ptrs;
  u32 main() {
      ?u32 none = null;
      q.push(5);
      q.push(none);                              // a null ELEMENT
      ?u32 a = q.pop() orelse { return 1; };     // the element: 5
      ?u32 b = q.pop() orelse { return 2; };     // the element: null
      if (q.pop()) |e| { return 3; }             // empty
      if (a) |v| { if (v != 5) { return 4; } } else { return 5; }
      if (b) |v| { return 6; }
      ptrs.push(&X);
      *u32 p = ptrs.pop() orelse { return 7; };
      if (*p != 7) { return 8; }
      return 0;
  }
  ```
- The element type cannot be a unique resource — `Arena`, `Pool`, `Slab`, `Ring`,
  `Barrier`, `Semaphore`, an async task, or an aggregate carrying one. A Ring copies
  elements in and out by value, and a copy of those is a second owner of one state.
  Queue a pointer or a `Handle` instead.

**SEE ALSO**
Pool(T,N)

---

### Arena — Bump Allocator

**DESCRIPTION**
Bump allocator over developer-owned memory. No heap.
Allocates forward, frees everything at once with `.reset()`.
Cannot free individual allocations.

**SYNOPSIS**
```zer
u8[4096] backing;                        // the storage is a global array
Arena g_ar;                              // a global arena is ASSIGNED in a function
u8[4096] g_backing;

u32 main() {
    Arena ar = Arena.over(backing);      // local arena
    g_ar = Arena.over(g_backing);        // global arena
    return 0;
}
```

`Arena.over(...)` is a call, so it cannot appear in a global initializer — declare
the arena at global scope and assign it inside a function (this is what every
firmware example does).

`over` is a CONSTRUCTOR: it RETURNS an arena, it does not mutate one. Writing
`ar.over(buf);` as a bare statement is a compile error — it would build an arena
into a discarded temporary and leave `ar` at capacity 0, so every later
allocation would return null forever. Allocating from an arena that never
received a backing store anywhere in the program is a compile error too.

**The backing store belongs to the arena.** Once a buffer is handed to
`Arena.over(buf)`, every other mention of `buf` in that function (for a global,
anywhere in the program) is a compile error — a write through it would overwrite
what the arena handed out, e.g. forge a slice's `.len`. The only permitted
mentions are `Arena.over(buf)` and `free(buf)` (for a heap backing store; the
free invalidates every allocation made from the arena). A second arena over the
same buffer is refused. So that this rule can see every name the buffer has, the
backing store must be a named array (`buf`, `buf[0..32]`), a fresh
`alloc(u8, n)` slice that is never reassigned, or a slice PARAMETER — not a
field, an element, a path through a pointer, or a slice that views another
buffer. A function that builds an arena over its parameter consumes the caller's
argument: the caller may not mention that buffer again.

The backing store must be WRITABLE (the arena writes every allocation into it):
a string literal or a `const` buffer is refused. An arena over a function's
LOCAL buffer must not outlive the function — storing it in a global
(`g_ar = Arena.over(local_buf);`) or returning it (`return Arena.over(b);`, or a
local `Arena a = Arena.over(b); return a;`) is a compile error.

<!-- audit: expect-error: cannot return an Arena over this function's local memory -->
```zer
Arena make_scratch() {
    u8[256] buf;
    return Arena.over(buf);      // ERROR — buf dies when make_scratch returns
}
u32 main() { return 0; }
```

Passing an arena allocation to a function that RESETS an arena is refused at
the call: inside the callee the pointer dangles from the reset on.

**METHODS**
- `Arena.over(buf)` → `Arena` — Create arena over an array or slice.
- `.alloc(T)` → `?*T` — Allocate one T (aligned). T is a struct / enum / union name,
  a primitive keyword (`u32`) or a container stamp (`Box(u32)`).
- `.alloc_slice(T, n)` → `?[*]T` — Allocate n elements of any of those types.
- `.reset()` → `void` — Reset offset to 0 (frees everything).
- `.unsafe_reset()` → `void` — Reset without warning.

**EXAMPLE**
```zer
struct Node { u32 id; ?*Node next; }

u8[4096] backing;

u32 main() {
    Arena ar = Arena.over(backing);
    defer ar.reset();      // free everything at scope exit

    *Node a = ar.alloc(Node) orelse { return 1; };
    a.id = 1;

    *Node b = ar.alloc(Node) orelse { return 2; };
    b.id = 2;
    a.next = b;            // linking two allocations from the SAME arena is fine

    if (a.next) |n| { if (n.id != 2) { return 3; } }
    return 0;
}
```

**LINKING.** Storing an arena pointer into another object from the SAME arena is
allowed — reaching the stored pointer requires dereferencing the container, and
the container is invalidated by the same `reset()`. Storing one into an object
from a DIFFERENT arena is a compile error, because their lifetimes are not tied
together (a local arena's buffer dies with the frame). Storing one into a
global/static remains a compile error.

**PRIMITIVE AND STAMPED ELEMENT TYPES.** `T` may be a primitive keyword or a
container stamp, as well as a struct/enum name (BUG-1556 — both used to be parse
errors):
```zer
container Box(T) { T v; u32 n; }
u8[256] backing;

u32 main() {
    Arena ar = Arena.over(backing);
    [*]u8 bytes = ar.alloc_slice(u8, 64) orelse { return 1; };
    bytes[0] = 7;
    *u32 one = ar.alloc(u32) orelse { return 2; };
    *one = 5;
    *Box(u32) b = ar.alloc(Box(u32)) orelse { return 3; };
    b.v = bytes[0] + *one;
    if (b.v != 12) { return 4; }
    return 0;
}
```

**NOTES**
- Arena-derived pointers cannot be stored in global/static variables (compile error).
- Two allocations from the SAME arena may point at each other; from DIFFERENT
  arenas they may not.
- `alloc_slice(T, n)` refuses any request whose byte count `sizeof(T) * n`
  overflows, so a slice can never report a length the arena does not hold.
- No individual free — arena is all-or-nothing.
- Use `defer ar.reset()` to ensure cleanup on all exit paths.
- An Arena is not copyable: `b = a;` (and every other value-flow spelling) is a compile
  error, because the two would hand out the same bytes. Build a fresh one with
  `Arena.over(buf)` instead.
- **Re-initialising an arena by assignment is a reset.** `a = Arena.over(buf);` puts the
  bump offset back to 0, so everything `a` handed out before is invalid afterwards — a
  later use of such a pointer is the same compile error as a use after `a.reset()`. Only
  the allocations from THAT arena are affected. (This holds even when `buf` is a different
  buffer: whether two backings overlap is not decidable in general.)

<!-- audit: expect-error: use after free -->
```zer
struct Rec { u32 v; }
u8[256] mem;
u32 main() {
    Arena a = Arena.over(mem);
    *Rec x = a.alloc(Rec) orelse return;
    x.v = 7;
    a = Arena.over(mem);          // a reset: x's bytes are handed out again
    *Rec y = a.alloc(Rec) orelse return;
    y.v = 9;
    return x.v;                   // COMPILE ERROR — x was invalidated by the re-init
}
```

**SEE ALSO**
Pool(T,N), Slab(T)

---

## INTRINSICS

All intrinsics start with `@`.

### @truncate(T, val)

**DESCRIPTION**
Keep the low bits of val to fit into type T. For big-to-small conversions.

**EXAMPLE**
```zer
u8 low = @truncate(u8, 0x1234);    // 0x34
```

---

### @saturate(T, val)

**DESCRIPTION**
Clamp val to the min/max of type T. No data loss — just capped.

**EXAMPLE**
```zer
i8 clamped_hi = @saturate(i8, 200);   // 127 (i8 max)
u8 clamped_lo = @saturate(u8, -5);    // 0 (u8 min)
```

**NOTES**
- The clamp is exact for every source and target width, `u128` / `i128` and
  `uN` / `iN` included. An unsigned source is never compared against a negative
  bound (BUG-1060: `@saturate(i32, s.len)` used to give `-2147483648`, because C
  made `u64 < -2147483648LL` an unsigned comparison).
- A FLOAT source is the same operation as the `(T)x` cast: NaN becomes 0, and the
  boundaries are exact (`@saturate(i64, 9223372036854775808.0)` is `i64` max, not
  min). See *Converting a float to an integer*.

**SAFETY**
- Cannot be used in a GLOBAL variable initializer, even with a constant
  argument — it does not produce a compile-time-constant value at file scope.
  Use a literal, or compute it inside a function body. The same restriction
  applies to `@addc`, `@subb` and `@mulw`.
<!-- audit: expect-error: initializer cannot use @saturate -->
```zer
u8 sat = @saturate(u8, 300);       // COMPILE ERROR — global initializer
u32 main() {
    u8 ok = @saturate(u8, 300);    // OK — inside a function body
    return ok;
}
```

---

### @bitcast(T, val)

**DESCRIPTION**
Reinterpret the bits of val as type T. Same bit width required.
Checks qualifier preservation (const, volatile).

**EXAMPLE**
```zer
i32 my_i32 = -1;
u32 bits = @bitcast(u32, my_i32);  // same bits, different type
```

---

### @cast(T, val)

**DESCRIPTION**
Convert between a distinct typedef and its base type. Only works for
distinct typedefs — not general-purpose.

**EXAMPLE**
```zer
distinct typedef u32 Celsius;

u32 main() {
    Celsius c = @cast(Celsius, 100);   // wrap
    u32 raw = @cast(u32, c);          // unwrap
    return 0;
}
```

---

### @inttoptr(*T, addr)

**DESCRIPTION**
Convert integer address to pointer. Used for MMIO registers.
Requires `mmio` range declaration (compile error without it).
Address must be aligned to T's alignment.

**SYNOPSIS**
```zer
@inttoptr(*T, address)
```

**EXAMPLE**
```zer
mmio 0x40020000..0x40020FFF;       // declare valid MMIO range
volatile *u32 reg = @inttoptr(*u32, 0x40020014);
```

**ERRORS**
```zer
@inttoptr(*u32, 0x12345678)        // COMPILE ERROR — no mmio range declared
@inttoptr(*u32, 0x40020001)        // COMPILE ERROR — misaligned for u32
```

**NOTES**
- A CONSTANT address is checked at compile time: outside every range, misaligned,
  or too wide for the target pointer (`--target-bits 32` and `0x1_0000_0010` →
  "@inttoptr address 0x100000010 does not fit in a 32-bit pointer") is an error.
- A VARIABLE address is checked at run time, in full 64-bit width before it is
  narrowed to a pointer: it traps if it does not fit in a pointer, and traps if
  the whole access (`sizeof(T)` bytes from the address) is not inside one declared
  range. The address operand must be at most 64 bits wide — a `u128` is rejected
  ("narrow it explicitly with @truncate").
- The result of `@inttoptr` is a **volatile** pointer — for a constant address
  (BUG-1195) and, in strict mode, for a computed one too (BUG-1343: it passes the
  same run-time range check, so it is just as much a peripheral). Under
  `--no-strict-mmio` a computed address is not range-checked and only the
  constant form is promoted. So `volatile *Regs u = @inttoptr(*Regs, base + n *
  0x100);` — a plain `*Regs u` is refused. Previously (constant address,
  BUG-1195) wherever it flows: binding it to a plain `*T` through a return, an assignment
  or a call argument is refused ("cannot assign volatile pointer to non-volatile"),
  and a direct `@inttoptr(*R, A).field = x` emits a volatile access. Before, only
  the var-decl sink checked, and GCC could delete one of two register writes or
  turn a poll loop into an infinite loop.
- A PACKED register block is checked field by field: a multi-byte field at an
  offset its alignment does not divide (`packed struct R { u8 a; u32 b; }` puts `b`
  at offset 1) is a compile error — an unaligned access to device memory faults on
  Cortex-M and is split into byte accesses elsewhere. Lay the block out with
  naturally aligned fields and explicit padding. The address itself must be aligned
  for the widest field inside the packed struct (at compile time for a constant, by
  a run-time trap for a variable) — the packed struct's own alignment is 1.
- An index into an MMIO pointer is bounds-guarded, and the guard evaluates the
  index a second time. An index with a side effect (`r[f()]`, `r[vs.k]` with `vs`
  volatile) is therefore refused (BUG-1194: `f()` returned 3 to the guard and 4
  to the store — a write past the declared range). Read it into a local first.
- `--no-strict-mmio` flag allows @inttoptr without mmio declarations —
  it relaxes the RANGE strictness only. The runtime ALIGNMENT trap is
  still emitted for variable addresses (alignment is a property of the
  target pointer type, not of mmio declarations), and constant
  addresses are alignment-checked at compile time regardless.
- For tests: `mmio 0x0..0xFFFFFFFFFFFFFFFF;` (allow all addresses).

<!-- audit: expect-trap: @inttoptr: address outside mmio range -->
```zer
mmio 0x40000000..0x400000FF;
u64 wild() { return 0xFFFFFFFFFFFFFFFE; }
u32 main() {
    volatile *u32 r = @inttoptr(*u32, wild());   // TRAPS — outside the range (no wrap-around)
    return *r;
}
```

**SEE ALSO**
@ptrtoint, mmio

---

### @ptrtoint(ptr)

**DESCRIPTION**
Convert pointer to usize integer.

**EXAMPLE**
<!-- audit: fragment -->
```zer
u32 value;
*u32 my_ptr = &value;
usize addr = @ptrtoint(my_ptr);
```

**NOTES**
- The integer is TRACKED like the pointer it came from: `@ptrtoint(&local)`
  cannot be stored in a global or through a pointer parameter, and neither can
  any arithmetic or cast on it — `g = a + 0`, `g = 0 - a`, `g = -a`,
  `g = (usize)a` and `g = f(a)` are all refused (BUG-1039 closed the direct
  arithmetic spellings). Store the DATA, not the address.

<!-- audit: expect-error: integer derived from @ptrtoint of a local -->
```zer
usize g;
u32 main() {
    u32 l = 5;
    usize a = @ptrtoint(&l);
    g = 0 - a;               // COMPILE ERROR — a frame address, laundered
    return 0;
}
```

---

### @ptrcast(*T, ptr)

**DESCRIPTION**
Cast pointer to a different pointer type. Provenance-tracked: the compiler
remembers what type went in through `*opaque` round-trips.

**EXAMPLE**
<!-- audit: expect-error: source has provenance '*Sensor' but target is '*Motor' -->
```zer
struct Motor { u32 speed; }
Sensor sensor;

void demo() {
    *opaque ctx = @ptrcast(*opaque, &sensor);  // provenance = *Sensor
    *Sensor s = @ptrcast(*Sensor, ctx);        // OK — matches
    *Motor m = @ptrcast(*Motor, ctx);          // COMPILE ERROR — wrong provenance
}
```

**NOTES**
- Checks qualifier preservation (const, volatile cannot be stripped).
- Unknown provenance (function params, cinclude) → check skipped.
- `@ptrcast` between two DIFFERENT struct/union pointee types is a compile
  error — "type confusion — use @pun(...)". Identity casts,
  primitive byte-views (`*u32 → *u8`), and `*opaque` round-trips stay allowed.

**SEE ALSO**
*opaque, @pun, @container

---

### @pun(*T, src)

**DESCRIPTION**
Ergonomic explicit type-punning intrinsic. Casts a pointer to a different
pointer type with a runtime type_id check that traps on mismatch.
Equivalent to `@ptrcast(*T, @ptrcast(*opaque, src))` inlined as a single
intrinsic call.

Direct C-style cast `(*T)src` between different pointer types is rejected
at compile time. `@pun` is the audit-visible escape: the user explicitly
opts in to the type-erasure event, the runtime check catches genuine
type confusion before any memory read.

**EXAMPLE**
<!-- audit: expect-trap: @pun type mismatch -->
```zer
struct Motor { u32 speed; }
Sensor sensor;

u32 main() {
    *Sensor s = &sensor;
    *Sensor back = @pun(*Sensor, s);   // identity — type_id matches, no trap

    *Motor m = @pun(*Motor, s);        // type_id mismatch — runtime trap
                                       // "@pun type mismatch" before m is used
    return 0;
}
```

**THE RUNTIME CHECK ONLY EXISTS BETWEEN struct / enum / union TYPES**
Only those three carry a runtime `type_id`. When either pointee is anything
else — `u32`, `f64`, a slice, a funcptr — the emitted check compares against
`0` ("unknown provenance") and can never fire. So `@pun` is checked between
two named aggregate types, and **unchecked** in every other combination. Two
compile-time rules cover what the runtime check cannot:

- **Widening is rejected.** A target pointee LARGER than the source pointee
  reads past the source object:
  <!-- audit: expect-error: @pun widens the pointee -->
  ```zer
  struct Big { u64 a; u64 b; }
  void f() {
      u32 small = 7;  *u32 sp = &small;
      *Big bp = @pun(*Big, sp);      // ERROR — 16-byte target, 4-byte source
  }
  ```
- **Forging is rejected.** If the runtime check cannot fire, the pointee types
  differ, and the TARGET carries a value whose validity the rest of the program
  trusts — a pointer, slice, funcptr, enum, `bool`, optional, `Handle`, or any
  struct/array containing one — the pun is refused:
  <!-- audit: expect-error: @pun cannot forge 'P' from 'u64' -->
  ```zer
  struct P { *u32 p; }
  void f() {
      u64 addr = 0x1000;  *u64 ap = &addr;
      *P pp = @pun(*P, ap);          // ERROR — would forge a pointer from an integer
  }
  ```
  This is what keeps `@inttoptr` (with its mandatory `mmio` declaration) the
  only way an integer becomes a pointer, and keeps a forged enum out of an
  exhaustive `switch`. Use `@inttoptr` for an address, a `[*]u8` slice to parse
  bytes, or pun between two struct types (which IS runtime-checked).

The same holds in the other direction: a **writable** primitive view over a source that
carries such a value is refused, because a store through the view forges it
(`*u32 p = @pun(*u32, &state); *p = 200;` would put a non-variant in an enum). A **const**
view is a read-only byte view and stays allowed:

```zer
enum State { idle, run }
struct Node { *u32 p; State s; }
u32 g = 7;
u32 main() {
    Node n;
    n.p = &g;
    n.s = State.run;
    const *u64 raw = @pun(const *u64, &n);   // OK — read-only view
    if (*raw == 0) { return 1; }
    return 0;
}
```

Reinterpreting bits as plain integers or floats forges nothing — every bit
pattern is a legal `u32` — so those puns still compile in both directions:

```zer
struct A { u32 x; }
struct Plain { u32 y; }
A a;
u32 raw = 9;
u32 main() {
    *A pa = &a;
    *u8 bytes = @pun(*u8, pa);       // OK — byte view of a struct
    *u32 rp = &raw;
    *Plain pl = @pun(*Plain, rp);    // OK — target carries no invariant
    if (pl.y != 9) { return 1; }
    *bytes = 0;
    return 0;
}
```

**NOTES**
- Compile-time: target must be a pointer, source must be a pointer,
  const stripping rejected, volatile stripping rejected, plus the widening
  and forging rules above.
- Runtime: traps on type_id mismatch via `_zer_trap("@pun type mismatch")` —
  only between struct/enum/union pointees, see above.
- For raw byte access (parsing, serialization), use `[*]u8` slices —
  not pointer casting. Slices are bounds-checked, len-carrying, and the
  right tool for byte-level data.
- For direct `(*T)src` where types match (identity), no `@pun` needed —
  the compiler allows the cast directly with zero overhead.
- A cast is **transparent to lifetime and ownership**. `(*T)p`, `@pun`,
  `@ptrcast`, `@cast`, `@container` and `@cstr` all name the SAME object as
  their source, so the escape, arena, `keep` and use-after-free rules see
  straight through them. Writing a cast to quiet a lifetime error will not
  work — and should not: the emitted C for an identity cast is byte-identical
  to the code without it.

**WHEN TO USE**
- You have a `*T` and genuinely need to view its bits as `*U` (different
  type) and you accept the runtime check.
- Audit visibility matters: `grep '@pun'` finds every type-erasure event
  in the codebase.

**WHEN NOT TO USE**
- Identity casts (`*T → *T`) — just assign directly.
- Byte parsing — use `[*]u8` slices.
- Passing data through opaque APIs — use `*opaque` round-trip directly.

**SEE ALSO**
@ptrcast, *opaque, [*]u8

---

### @container(*T, ptr, field)

**DESCRIPTION**
Container-of: given a pointer to a struct field, get a pointer to the
containing struct. Field existence is validated at compile time.

**EXAMPLE**
```zer
struct Device { u32 id; ListHead list; }
Device dev;

u32 main() {
    *ListHead ptr = &dev.list;
    *Device d = @container(*Device, ptr, list);   // OK
    return 0;
}
```

**THE POINTER MUST POINT AT A FIELD**
`@container` subtracts the field's offset. The compiler tracks where a pointer
came from and knows three answers, not two:

| where the pointer came from | verdict |
|---|---|
| `&outer.field` — a field of the named struct | OK |
| `&outer.other` / a field of a *different* struct | compile error (wrong field / wrong struct) |
| `&wholeObject`, `&arr[i]` — a complete object that is nobody's field | compile error |
| `alloc(T)`, `arena.alloc(T)`, `pool.alloc_ptr()` — a fresh allocation (also through `orelse`) | compile error |
| a parameter, a `cinclude` pointer — unknown | allowed (cannot be proven wrong) |

<!-- audit: expect-error: the pointer is the address of a whole object -->
```zer
struct Inner { u32 a; }
struct Outer { u64 pad; Inner in; }

void demo() {
    Inner i;
    *Inner ip = &i;
    *Outer o = @container(*Outer, ip, in);   // ERROR — `i` is nobody's field;
                                             // this would read BEFORE the object
}
```

The whole-object case is rejected because subtracting the field offset from the
address of a complete object produces a pointer *before* it — every read through
it is out of bounds. The fact rides through aliases (`*Inner b = a;`) and is
cleared when the pointer is re-pointed at a real field, so the correct program
still compiles. An element of an array (`&arr[i]`) is a complete object too, and
is rejected for the same reason.

---

### @size(T)

**DESCRIPTION**
Returns the size of type T in bytes as usize. Like C's sizeof.

**EXAMPLE**
```zer
usize s = @size(Task);     // e.g., 12
```

**NOTES**
- The operand may be a type name, a container stamp (`@size(Box(u32))`, also
  `@offset(Box(u32), n)` and `alloc(Box(u32))` — BUG-1556), a `uN`/`iN`
  spelling, or a VARIABLE — for a
  variable it is the size of the variable's type (BUG-1038: `@size(x)` used to
  be spelled `sizeof(struct x)` and `@size(u21)` was an undefined identifier).
  A `uN` reports its CARRIER: `@size(u21)` is 4, `@size(u3)` is 1.

```zer
struct Job { u32 id; u64 pad; }
u32 main() {
    u21 x = 5;
    Job t;
    usize a = @size(Job);    // 16
    usize b = @size(t);      // 16 — a variable: the size of its type
    usize c = @size(u21);    // 4  — the carrier of a uN
    usize d = @size(x);      // 4
    if (a != b || c != 4 || d != 4) { return 1; }
    return 0;
}
```

- `@size` is a compile-time constant wherever the compiler knows the layout —
  scalars (a `uN` at its carrier), structs, unions, arrays, optionals, and
  pointer-family types at the TARGET's pointer width. It can size an array, feed a
  `const`, and take part in arithmetic, locally and globally; the value always
  equals the C `sizeof`:

```zer
struct Rec { u32 id; u21 tag; *u32 next; }
const usize REC = @size(Rec);
u32 main() {
    u8[REC] one;
    u8[@size(Rec) * 2] two;
    const usize P = @size(*u32);
    u8[P] ptr_bytes;
    if (one.len != @size(Rec) || two.len != 2 * REC || ptr_bytes.len != P) { return 1; }
    return 0;
}
```

- A type holding a member whose size is the PLATFORM's (a `Semaphore`,
  `Barrier` or allocator) has no compile-time size: `u8[@size(T)]` is a compile
  error there (`@size(T)` as a runtime value still works).

---

### @offset(T, field)

**DESCRIPTION**
Returns the byte offset of a field within struct T as usize. Like C's offsetof.

**EXAMPLE**
```zer
usize off = @offset(Task, priority);
```

**NOTES**
- The first argument must name a STRUCT — including through a `distinct
  typedef` of one. A non-struct type is rejected.
- A UNION is rejected with its own reason: ZER unions are TAGGED, so a variant
  has no fixed offset. Take the offset of the struct field that holds the union.
- The second argument must be a plain field NAME, not an expression.

---

### @trap()

**DESCRIPTION**
Intentional crash. Calls the ZER trap handler with a message.

**EXAMPLE**
```zer
bool should_never_happen = false;
if (should_never_happen) { @trap(); }
```

---

### @try_enum(EnumType, value)

**DESCRIPTION**
Checked integer-to-enum conversion. Returns `?EnumType` — the enum value if the
integer is a declared variant, `null` if it is not.

ZER has no implicit integer-to-enum conversion: `Color c = 99;` is a compile error,
and so is arithmetic on enum operands, because both can produce a value outside the
declared variant set. `@try_enum` is the route when the integer comes from outside
the program (a hardware register, a decoded message) and may legitimately hold a
reserved encoding — the failure lands in the type and is handled with the same
`orelse` / `if |v|` control flow as any other optional.

Use `@bitcast(EnumType, value)` instead when the value is certain to be a variant;
that route traps at runtime if it is not.

**EXAMPLE**
```zer
enum Mode { idle, running, halted }

u32 decode(u32 raw) {
    // supply a default for a reserved encoding
    Mode m = @try_enum(Mode, raw) orelse Mode.idle;

    // or branch on it
    if (@try_enum(Mode, raw)) |v| {
        switch (v) {
            .idle => { return 10; }
            .running => { return 11; }
            .halted => { return 12; }
        }
    }
    // reserved encoding — a state this build does not model
    return 90 + (u32)m;
}

u32 main() {
    if (decode(7) != 90) { return 1; }   // 7 is not a variant: the idle default, 90 + 0
    if (decode(1) != 11) { return 2; }   // 1 is Mode.running
    return 0;
}
```

---

### @probe(addr)

**DESCRIPTION**
Safe MMIO read. Returns `?u32` — null if the address faults (unmapped memory).
Uses a signal-based fault handler — which exists only on a HOSTED target.

**Where "null on fault" holds (2026-09-24, corrected).** On a hosted build
(`__STDC_HOSTED__`, any OS, or bare metal with a libc that delivers SIGSEGV/SIGBUS)
a faulting read returns null. On a FREESTANDING build there is no portable fault
recovery: `@probe` is a direct read, so a faulting address does NOT return null —
it takes the CPU's fault (a HardFault on Cortex-M) exactly as a plain read would.
`--probe-mode=raw` selects that direct read everywhere; `--probe-mode=disabled`
refuses `@probe` at compile time. On bare metal, treat `@probe` as "read this
register", not as "detect whether it exists" — see docs/limitations.md.

**EXAMPLE**
<!-- audit: fragment -->
```zer
?u32 val = @probe(0x40020000);
if (val) |v| {
    // hardware present
} else {
    // address faulted — hardware not present
}
```

---

### @barrier(), @barrier_store(), @barrier_load(), @barrier_acq_rel()

**DESCRIPTION**
Memory barriers. Full (seq_cst), store-only (release), load-only (acquire),
or combined (acquire+release).
Emits GCC `__atomic_thread_fence()`.

---

### @config(key, default)

**DESCRIPTION**

Build-configuration hook. Yields `default`, and takes its TYPE from `default`.

**STATUS — read this before using it.** The hook is wired through the checker and both
emitter paths, but there is no way to supply a value: the compiler has no `--config` flag,
so `@config` **always** yields the default today. It is a placeholder for build-time
configuration, not a working feature. `comptime` constants are the mechanism that works.

Both arguments are ordinary expressions and both are type-checked, so `key` must be a
literal or a declared identifier — a bare undeclared name is an "undefined identifier"
error, not a key.

```zer
u32 main() {
    u32 baud = @config("baud", 9600);   // yields 9600
    if (baud != 9600) { return 1; }
    return 0;
}
```

---

### @unreachable(), @expect(val, expected)

**DESCRIPTION**
Control-flow hints. `@unreachable()` marks a path that cannot execute (UB if reached).
`@expect(val, expected)` is a branch prediction hint; returns `val` unchanged.

**EXAMPLE**
```zer
bool valid = true;
if (@expect(valid, 1)) { }
else { @unreachable(); }
```

---

### @bswap16(x), @bswap32(x), @bswap64(x)

**DESCRIPTION**
Byte swap — reverse byte order. For host/network byte order conversion.
Emits GCC `__builtin_bswap*()`.

**EXAMPLE**
<!-- audit: fragment -->
```zer
u32 host = 0x12345678;
u32 net = @bswap32(host);          // 0x78563412
```

---

### @popcount(x), @ctz(x), @clz(x), @parity(x), @ffs(x)

**DESCRIPTION**
Bit query operations. All return `u32`, and all are TOTAL — every input has a
defined answer, `0` included.
- `@popcount(x)` — count 1-bits
- `@ctz(x)` — count trailing zeros; **`x = 0` gives the operand's WIDTH** (32 or 64)
- `@clz(x)` — count leading zeros; **`x = 0` gives the operand's WIDTH** (32 or 64)
- `@parity(x)` — 0=even / 1=odd
- `@ffs(x)` — position of lowest 1-bit, 1-indexed; `x = 0` gives 0

Input must be integer. Width-dispatched (ll suffix for 64-bit inputs). There are
only TWO widths: a `u8` / `u16` operand is widened and counted at 32 bits, so
`@clz((u8)0x80)` is 24, not 0 — shift it up first (`@clz((u32)b << 24)`) when you
want the count within the narrow width. `@ctz` / `@popcount` / `@parity` / `@ffs`
are unaffected by the widening.
Emits GCC `__builtin_*` / `__builtin_*ll` — but NOT bare: `__builtin_ctz(0)` and
`__builtin_clz(0)` are undefined in C, so ZER emits the zero test alongside
(`(x) == 0 ? 32 : __builtin_ctz(x)`). This entry used to say "UB if x=0",
describing the C builtin rather than what ZER emits; no guard of your own is
needed, and ZER has no undefined behavior here.

```zer
volatile u32 zero = 0;
volatile u64 wide = 0;

u32 main() {
    if (@ctz(zero) != 32) { return 1; }     // width, not UB
    if (@clz(zero) != 32) { return 2; }
    if (@ffs(zero) != 0)  { return 3; }
    if (@ctz(wide) != 64) { return 4; }     // 64-bit operand -> 64
    if (@popcount(zero) != 0) { return 5; }
    u8 b = 0x80;
    if (@clz(b) != 24) { return 6; }        // a u8 is counted at 32 bits
    if (@clz((u32)b << 24) != 0) { return 7; }
    if (@ctz(b) != 7) { return 8; }
    return 0;
}
```

---

### @addc(a, b, carry_in), @subb(a, b, borrow_in), @mulw(a, b)

**DESCRIPTION**
Safe carry primitives for multi-word integer arithmetic — the building blocks
for big integers (u128, u256, …). Pure value operations, no asm, same safety
class as `@popcount`. Each returns a spellable 2-field struct:
- `@addc(a, b, carry_in)` → `AddCarry64 { u64 sum; u8 carry; }` — add with carry
- `@subb(a, b, borrow_in)` → `SubBorrow64 { u64 diff; u8 borrow; }` — subtract with borrow
- `@mulw(a, b)` → `MulWide64 { u64 lo; u64 hi; }` — full 64×64 → 128 multiply

Lower to GCC builtins: `__builtin_add_overflow` / `__builtin_sub_overflow` /
`unsigned __int128` multiply (portable fallback where `__int128` is absent).
GCC emits the hardware carry-flag / wide-multiply instructions.

**EXAMPLE**
<!-- audit: fragment -->
```zer
u64 a_lo = 0xFFFFFFFFFFFFFFFF;  u64 a_hi = 1;
u64 b_lo = 1;                   u64 b_hi = 2;
// 128-bit add: chain @addc across two u64 limbs
AddCarry64 lo = @addc(a_lo, b_lo, 0);
AddCarry64 hi = @addc(a_hi, b_hi, lo.carry);
// result = { hi.sum : lo.sum }, carry-out = hi.carry
```

**NOTES**
- Plain `a + b` on a `u64` is `@addc(a, b, 0).sum` — the carry primitive is the
  general form; `+` is the restriction that discards the carry.
- For a fixed >64-bit integer, build `struct { u64[k] limb; }` and loop `@addc`
  across the limbs (how a library `U256` is written).

**SEE ALSO**
uN/iN, u64, @popcount

---

### @cpu_disable_int(), @cpu_enable_int(), @cpu_wait_int(), @cpu_save_int_state(), @cpu_restore_int_state(state)

**DESCRIPTION**
Privileged interrupt control. Per-arch inline asm (x86: cli/sti/hlt,
ARM: cpsid/cpsie/wfi, RISC-V: csrci/csrsi/wfi).
Faults with SIGSEGV in user mode — kernel code only.

**EXAMPLE**
<!-- audit: fragment -->
```zer
u64 saved = @cpu_save_int_state();
@cpu_disable_int();
// critical section
@cpu_restore_int_state(saved);
```

**NOTES**
- For scope-bounded application code, prefer `@critical { body }`.
- These intrinsics are for fine-grained kernel control.

---

### @cpu_save_context(buf), @cpu_restore_context(buf), @cpu_save_fpu(buf), @cpu_restore_fpu(buf)

**DESCRIPTION**
Scheduler primitives. Save/restore callee-saved GPRs and SIMD/FP state
to/from a user-provided u8 buffer. Per-arch inline asm.

**EXAMPLE**
```zer
u8[128] ctx;
u8[512] fpu;
@cpu_save_context(&ctx[0]);
@cpu_save_fpu(&fpu[0]);
// switch stacks here (naked function, kernel-specific)
@cpu_restore_fpu(&fpu[0]);
@cpu_restore_context(&ctx[0]);
```

**NOTES**
- Buffer size: 128+ bytes for context, 512+ (16-byte aligned) for FPU.
- Callee-saved only (rbx/r12-r15 x86; x19-x28 ARM64; s0-s11 RISC-V).
- Full RSP/RIP save-restore needs a naked function — kernel-integration scope.
- `fxsave` on x86-64 requires 16-byte aligned buffer.

---

### @port_in8(port), @port_in16(port), @port_in32(port), @port_out8(port, val), @port_out16(port, val), @port_out32(port, val)

**DESCRIPTION**
x86 port-mapped I/O. `in`/`out` instructions of the matching width.
Privileged on x86 (requires CPL <= IOPL) — SIGSEGV in ordinary user mode.
Non-x86 targets emit a no-op fallback (reads yield 0).

**SIGNATURE**
```
@port_in8(u64 port)  -> u8      @port_out8(u64 port, u64 val)  -> void
@port_in16(u64 port) -> u16     @port_out16(u64 port, u64 val) -> void
@port_in32(u64 port) -> u32     @port_out32(u64 port, u64 val) -> void
```

**EXAMPLE**
```zer
volatile u32 uart_ready;

void serial_write(u8 ch) {
    // 0x3F8 is the legacy COM1 data port.
    @port_out8(0x3F8, ch);
}

u8 serial_read() {
    return @port_in8(0x3F8);
}
```

**NOTES**
- The port argument is typed `u64` and truncated to 16 bits on emission;
  x86 port numbers are 16-bit, so a value above `0xFFFF` silently wraps.
- Kernel/bootloader code only. In user mode these fault.

**SEE ALSO**
@inttoptr, mmio

---

### @cpu_read_msr(msr), @cpu_write_msr(msr, val)

**DESCRIPTION**
x86 Model-Specific Register access (`rdmsr` / `wrmsr`). Privileged.
Non-x86 targets read 0 and ignore writes.

**SIGNATURE**
```
@cpu_read_msr(u64 msr) -> u64
@cpu_write_msr(u64 msr, u64 val) -> void
```

**EXAMPLE**
```zer
volatile u32 arm;

void enable_syscall() {
    if (arm == 0) { return; }        // guard: privileged, kernel only
    u64 efer = @cpu_read_msr(0xC0000080);
    @cpu_write_msr(0xC0000080, efer | 1);
}
```

**NOTES**
- Common MSRs: `0xC0000080` EFER, `0xC0000100` FS_BASE, `0xC0000101` GS_BASE.
- Prefer `@cpu_read_fsbase` / `@cpu_write_gsbase` where they apply — they use
  the FSGSBASE instructions and do not need CPL 0.

---

### @cpu_read_cr0(), @cpu_write_cr0(v), @cpu_read_cr2(), @cpu_read_cr3(), @cpu_write_cr3(v), @cpu_read_cr4(), @cpu_write_cr4(v)

**DESCRIPTION**
x86 control-register access. All privileged. `CR2` is read-only (it holds the
faulting linear address after a page fault), so there is no `@cpu_write_cr2`.
Non-x86 targets read 0 and ignore writes.

**SIGNATURE**
```
@cpu_read_cr0() -> u64      @cpu_write_cr0(u64 v) -> void
@cpu_read_cr2() -> u64      (read only — page-fault address)
@cpu_read_cr3() -> u64      @cpu_write_cr3(u64 v) -> void
@cpu_read_cr4() -> u64      @cpu_write_cr4(u64 v) -> void
```

**EXAMPLE**
```zer
volatile u32 arm;

u64 page_fault_address() {
    if (arm == 0) { return 0; }
    return @cpu_read_cr2();
}

void switch_address_space(u64 pml4_phys) {
    if (arm == 0) { return; }
    @cpu_write_cr3(pml4_phys);        // also flushes non-global TLB entries
}
```

**NOTES**
- `@cpu_write_cr3` implicitly flushes non-global TLB entries.
- CR0 bit 16 is WP, bit 31 is PG; CR4 bit 7 is PGE, bit 20 is SMEP.

---

### @cpu_read_xcr0(), @cpu_write_xcr0(v), @cpu_read_dr(idx), @cpu_write_dr(idx, v), @cpu_read_pmc(idx)

**DESCRIPTION**
XSAVE feature mask (`xgetbv`/`xsetbv`), debug registers DR0-DR3/DR6/DR7, and
the performance counter read (`rdpmc`). All x86; all privileged except
`@cpu_read_pmc`, which needs `CR4.PCE = 1` to be usable from user mode.

**SIGNATURE**
```
@cpu_read_xcr0() -> u64          @cpu_write_xcr0(u64 v) -> void
@cpu_read_dr(u64 idx) -> u64     @cpu_write_dr(u64 idx, u64 v) -> void
@cpu_read_pmc(u64 idx) -> u64
```

**EXAMPLE**
```zer
volatile u32 arm;

void enable_avx() {
    if (arm == 0) { return; }
    u64 mask = @cpu_read_xcr0();
    @cpu_write_xcr0(mask | 7);       // x87 | SSE | AVX state
}

u64 hw_breakpoint0() {
    if (arm == 0) { return 0; }
    return @cpu_read_dr(0);
}
```

**NOTES**
- `idx` for `@cpu_read_dr` / `@cpu_write_dr` is a runtime value dispatched by a
  switch; valid indices are 0-3, 6 and 7.

---

### @cpu_read_fsbase(), @cpu_read_gsbase(), @cpu_write_fsbase(v), @cpu_write_gsbase(v)

**DESCRIPTION**
x86-64 FS/GS segment-base access via the FSGSBASE instructions.
Requires `CR4.FSGSBASE = 1`; with that bit set they run at any privilege level.
Non-x86 targets read 0 and ignore writes.

**SIGNATURE**
```
@cpu_read_fsbase() -> u64    @cpu_write_fsbase(u64 v) -> void
@cpu_read_gsbase() -> u64    @cpu_write_gsbase(u64 v) -> void
```

**EXAMPLE**
```zer
volatile u32 arm;

u64 tls_base() {
    if (arm == 0) { return 0; }
    return @cpu_read_fsbase();
}
```

**NOTES**
- `@cpu_read_tp()` is the portable way to read the thread pointer; prefer it
  unless you specifically need the x86 segment base.

---

### @cpu_xsave(buf, mask), @cpu_xrstor(buf, mask), @cpu_fxsave(buf), @cpu_fxrstor(buf), @cpu_fpu_init()

**DESCRIPTION**
Extended processor-state save/restore. `xsave`/`xrstor` take a component mask
(AVX, AVX-512, …); `fxsave`/`fxrstor` are the legacy pre-XSAVE pair.
`@cpu_fpu_init` issues `fninit`.

**SIGNATURE**
```
@cpu_xsave(*u8 buf, u64 mask) -> void     @cpu_xrstor(*u8 buf, u64 mask) -> void
@cpu_fxsave(*u8 buf) -> void              @cpu_fxrstor(*u8 buf) -> void
@cpu_fpu_init() -> void
```

**EXAMPLE**
```zer
volatile u32 arm;

void save_fpu_state() {
    u8[512] area;
    if (arm == 0) { return; }
    @cpu_fxsave(&area[0]);
    @cpu_fxrstor(&area[0]);
}
```

**NOTES**
- `fxsave` needs a 512-byte, 16-byte-aligned buffer; `xsave` needs 64-byte
  alignment and a size that depends on the enabled components.
- The buffer argument accepts `*u8` or `u8[N]`.

---

### @cpu_cpuid(leaf, subleaf), @cpu_cpuid_ecx(leaf, subleaf), @cpu_vendor_id(), @cpu_feature_bits(), @cpu_model_id()

**DESCRIPTION**
x86 CPUID. `@cpu_cpuid` returns `(EBX << 32) | EAX` and `@cpu_cpuid_ecx`
returns `(EDX << 32) | ECX` for the same leaf, so the two together give all
four result registers. The three no-argument forms are fixed-leaf shorthands.
Non-privileged.

**SIGNATURE**
```
@cpu_cpuid(u64 leaf, u64 subleaf) -> u64        // (EBX << 32) | EAX
@cpu_cpuid_ecx(u64 leaf, u64 subleaf) -> u64    // (EDX << 32) | ECX
@cpu_vendor_id()    -> u64      // leaf 0 EBX — first 4 vendor chars
@cpu_feature_bits() -> u64      // leaf 1, ECX:EDX packed
@cpu_model_id()     -> u32      // leaf 1 EAX — family/model/stepping
```

**EXAMPLE**
```zer
i32 main() {
    u64 lo = @cpu_cpuid(1, 0);
    u64 hi = @cpu_cpuid_ecx(1, 0);
    u32 eax = @truncate(u32, lo);
    if (eax == 0 && hi == 0) { return 1; }
    return 0;
}
```

**NOTES**
- Leaf/subleaf are `u64` in ZER and truncated to 32 bits on emission.
- On non-x86 targets every form returns 0.

---

### @cpu_read_sp(), @cpu_read_tp(), @cpu_read_flags(), @cpu_get_pc(), @cpu_read_counter(), @cpu_id(), @cpu_core_id(), @cpu_num_cores(), @cpu_cache_line_size(), @cpu_current_mode(), @cpu_get_priv_level()

**DESCRIPTION**
Non-privileged CPU-state reads. Safe to call from ordinary user code.

**SIGNATURE**
```
@cpu_read_sp()           -> u64   stack pointer
@cpu_read_tp()           -> u64   thread pointer / TLS base
@cpu_read_flags()        -> u64   RFLAGS (x86) / NZCV (ARM)
@cpu_get_pc()            -> u64   current instruction pointer
@cpu_read_counter()      -> u64   cycle/time counter (rdtsc / cntvct_el0 / rdtime)
@cpu_id()                -> u32   current core number
@cpu_core_id()           -> u32   physical core id
@cpu_num_cores()         -> u32   logical core count
@cpu_cache_line_size()   -> u32   L1 line size in bytes
@cpu_current_mode()      -> u32   privilege mode
@cpu_get_priv_level()    -> u32   privilege level (0 = user)
```

**EXAMPLE**
```zer
i32 main() {
    u64 t0 = @cpu_read_counter();
    u64 sp = @cpu_read_sp();
    u32 line = @cpu_cache_line_size();
    if (sp == 0) { return 1; }
    u64 t1 = @cpu_read_counter();
    if (t1 < t0) { return 2; }
    if (line == 0) { return 3; }
    return 0;
}
```

**NOTES**
- `@cpu_core_id`, `@cpu_current_mode`, `@cpu_num_cores` and
  `@cpu_cache_line_size` are stubs on targets where the value is not readable
  without a syscall — they return 0, 0, 1 and 64 respectively. Treat them as
  hints, not facts.
- `@cpu_read_counter` is a free-running counter, not wall-clock time.

---

### @cpu_rdrand(), @cpu_rdseed()

**DESCRIPTION**
Hardware random-number instructions. Both return `?u64` — **null when the
instruction reports failure**, which is a real and expected outcome
(`rdseed` in particular fails under load). Non-privileged.

**SIGNATURE**
```
@cpu_rdrand() -> ?u64
@cpu_rdseed() -> ?u64
```

**EXAMPLE**
```zer
u64 random_or(u64 fallback) {
    return @cpu_rdrand() orelse fallback;
}

i32 main() {
    if (@cpu_rdrand()) |v| { if (v == v) { return 0; } }
    return 0;
}
```

**NOTES**
- The optional is the point: a bare `u64` return would silently hand back a
  non-random value on failure. Unwrap it, and retry or fall back.
- Not available on every x86 part and absent on most non-x86 targets, where the
  result is null.

---

### @cpu_pause(), @cpu_wfe(), @cpu_sev(), @cpu_idle_hint(), @cpu_deep_sleep(), @cpu_monitor_addr(p), @cpu_mwait(), @cpu_umonitor(p), @cpu_umwait(hint, deadline)

**DESCRIPTION**
Spin-wait and idle hints.
`@cpu_pause` is the spin-loop hint (`pause` / `yield` / Zihintpause).
`@cpu_wfe` / `@cpu_sev` are the ARM wait-for-event pair (on x86 `wfe` degrades
to `pause` and `sev` to a full fence).
`@cpu_monitor_addr` + `@cpu_mwait` are the privileged x86 MONITOR/MWAIT pair;
`@cpu_umonitor` + `@cpu_umwait` are their user-mode WAITPKG equivalents.
`@cpu_deep_sleep` enters the deepest idle state and is privileged.

**SIGNATURE**
```
@cpu_pause() -> void          @cpu_idle_hint() -> void
@cpu_wfe()   -> void          @cpu_sev() -> void
@cpu_deep_sleep() -> void
@cpu_monitor_addr(*u8 p) -> void   @cpu_mwait() -> void
@cpu_umonitor(*u8 p) -> void       @cpu_umwait(u64 hint, u64 deadline) -> void
```

**EXAMPLE**
```zer
volatile u32 flag;

void spin_until_set() {
    while (flag == 0) {
        @cpu_pause();
    }
}
```

**NOTES**
- `@cpu_pause` and `@cpu_idle_hint` are non-blocking and safe anywhere.
- MONITOR/MWAIT require the monitored line to be written by another agent;
  they are not a general sleep.
- `@cpu_umwait` hint: 0 = C0.2 (deeper), 1 = C0.1 (faster wake).

---

### @wait_on_address(addr, expected)

**DESCRIPTION**
Spin until the 32-bit word at `addr` differs from `expected`, using the
platform pause hint between polls. This is a **spin**, not a futex — the thread
is never descheduled.

**SIGNATURE**
```
@wait_on_address(*T addr, <integer> expected) -> void
```

**EXAMPLE**
```zer
volatile u32 ready;

void wait_for_ready() {
    @wait_on_address(&ready, 0);   // returns once `ready` becomes non-zero
}
```

**NOTES**
- The load is an acquire load, so a value published by another thread with a
  release store is visible after this returns.
- Burns a core while waiting. For anything longer than a few microseconds use a
  condvar (`@cond_wait`) instead.

---

### @cpu_syscall(), @cpu_sysret(), @cpu_iret(), @cpu_set_priv_stack(sp), @cpu_hypercall(), @cpu_sbi_call(), @cpu_smc_call()

**DESCRIPTION**
Privilege-mode transitions. Every one of these requires the surrounding system
registers to be set up first (CS/RIP/RFLAGS on x86, ELR/SPSR on ARM,
sepc/sstatus on RISC-V); they are the instruction, not the sequence.

**SIGNATURE**
```
@cpu_syscall()  -> void    user -> kernel trap   (syscall / svc #0 / ecall)
@cpu_sysret()   -> void    kernel -> user return (sysretq / eret / sret)
@cpu_iret()     -> void    interrupt return      (iretq / eret / mret)
@cpu_set_priv_stack(u64 sp) -> void   kernel stack for syscall entry
@cpu_hypercall() -> void   guest -> hypervisor   (vmcall / hvc #0 / ecall)
@cpu_sbi_call()  -> void   RISC-V ecall to M-mode firmware
@cpu_smc_call()  -> void   ARM TrustZone smc #0
```

**EXAMPLE**
```zer
volatile u32 arm;

void enter_user_mode(u64 kernel_sp) {
    if (arm == 0) { return; }
    @cpu_set_priv_stack(kernel_sp);
    @cpu_sysret();
}
```

**NOTES**
- All privileged. Calling any of them from user code faults.
- ZER checks the *call*; it cannot check that the system-register context is
  correct — that is hardware-consequence, outside the language boundary.

---

### @cpu_eoi(), @cpu_endbr(), @cpu_breakpoint(), @cpu_flush_pipeline(), @cpu_reset(), @cpu_cache_disable(), @cpu_cache_enable()

**DESCRIPTION**
Interrupt-lifecycle, control-flow-integrity and machine-control primitives.

**SIGNATURE**
```
@cpu_eoi()            -> void   end-of-interrupt to LAPIC / GICv3 (privileged)
@cpu_endbr()          -> void   ENDBR64 landing pad; a multi-byte NOP without CET-IBT
@cpu_breakpoint()     -> void   debug trap (int3 / brk #0 / ebreak)
@cpu_flush_pipeline() -> void   instruction-pipeline flush (mfence+lfence / isb / fence.i)
@cpu_reset()          -> void   halt forever — a real reset is platform-specific
@cpu_cache_disable()  -> void   CR0.CD = 1 plus WBINVD (privileged)
@cpu_cache_enable()   -> void   CR0.CD = 0 (privileged)
```

**EXAMPLE**
```zer
volatile u32 arm;

void isr_epilogue() {
    if (arm == 0) { return; }
    @cpu_eoi();
}

void after_patching_code() {
    @cpu_flush_pipeline();
}
```

**NOTES**
- `@cpu_flush_pipeline` is required after writing instructions you are about to
  execute; a data-cache flush alone is not enough.
- `@cpu_breakpoint` traps unconditionally — it is not a conditional assert.

---

### @mmu_enable(), @mmu_disable(), @mmu_is_enabled(), @mmu_set_pt(v), @mmu_get_pt(), @mmu_set_kernel_pt(v), @mmu_get_kernel_pt(), @mmu_get_fault_addr(), @mmu_get_fault_status(), @mmu_sync()

**DESCRIPTION**
Memory-management-unit control. On x86 the page-table root is CR3 and
`@mmu_enable` sets CR0.PG; on ARM64 they map to `SCTLR_EL1` / `TTBR0_EL1` /
`TTBR1_EL1`; on RISC-V to `satp`. All privileged.

**SIGNATURE**
```
@mmu_enable()  -> void        @mmu_disable() -> void
@mmu_is_enabled() -> bool
@mmu_set_pt(u64 root) -> void          @mmu_get_pt() -> u64
@mmu_set_kernel_pt(u64 root) -> void   @mmu_get_kernel_pt() -> u64
@mmu_get_fault_addr()   -> u64   faulting address (CR2 / FAR_EL1 / stval)
@mmu_get_fault_status() -> u64   fault cause     (ESR_EL1 / scause)
@mmu_sync() -> void              barrier making table writes visible to the walker
```

**EXAMPLE**
```zer
volatile u32 arm;

void install_page_tables(u64 root) {
    if (arm == 0) { return; }
    @mmu_set_pt(root);
    @mmu_sync();
    @tlb_flush_all();
    if (!@mmu_is_enabled()) { @mmu_enable(); }
}

u64 fault_address() {
    if (arm == 0) { return 0; }
    return @mmu_get_fault_addr();
}
```

**NOTES**
- `@mmu_set_kernel_pt` is the ARM64 `TTBR1_EL1` (high-half) root; on x86 there
  is one root, so it aliases `@mmu_set_pt`.
- Always `@mmu_sync()` after writing page-table entries and before relying on
  them — the table walker is not coherent with ordinary stores on every arch.

---

### @tlb_flush_all(), @tlb_flush_global(), @tlb_flush_addr(a), @tlb_flush_asid(a), @tlb_flush_range(start, len)

**DESCRIPTION**
TLB invalidation. Privileged.

**SIGNATURE**
```
@tlb_flush_all()    -> void        non-global entries
@tlb_flush_global() -> void        including global entries
@tlb_flush_addr(u64 addr)  -> void single page
@tlb_flush_asid(u64 asid)  -> void one address-space id
@tlb_flush_range(u64 start, u64 len) -> void
```

**EXAMPLE**
```zer
volatile u32 arm;

void unmap_page(u64 va) {
    if (arm == 0) { return; }
    // ... clear the PTE ...
    @mmu_sync();
    @tlb_flush_addr(va);
}
```

**NOTES**
- Flush *after* the table write and the `@mmu_sync()`, never before.
- On a multi-core system a local flush is not enough — a TLB shootdown IPI to
  the other cores is the caller's responsibility.

---

### @cache_flush_line(p), @cache_flush_range(p, len), @cache_clean_range(p, len), @cache_invalidate_range(p, len), @cache_invalidate_icache(p, len), @cache_zero_line(p), @cache_flushopt(p), @cache_writeback(p), @nt_store(p, val), @barrier_dma()

**DESCRIPTION**
Cache maintenance and non-temporal stores — the DMA and persistent-memory
primitives.

- **clean** = write dirty lines back, keep them valid.
- **invalidate** = drop lines without writing back (data loss if dirty).
- **flush** = clean + invalidate.

**SIGNATURE**
```
@cache_flush_line(*u8 p)                  -> void  clean+invalidate one line
@cache_flush_range(*u8 p, u64 len)        -> void
@cache_clean_range(*u8 p, u64 len)        -> void  writeback only
@cache_invalidate_range(*u8 p, u64 len)   -> void  discard only
@cache_invalidate_icache(*u8 p, u64 len)  -> void  instruction cache
@cache_zero_line(*u8 p)                   -> void  zero a whole line (ARM `dc zva`)
@cache_flushopt(*u8 p)                    -> void  CLFLUSHOPT — ordered flush
@cache_writeback(*u8 p)                   -> void  CLWB — writeback, keep valid
@nt_store(*u8 p, u64 val)                 -> void  MOVNTI — bypass cache
@barrier_dma()                            -> void  ordering barrier for device DMA
```

**EXAMPLE**
```zer
u8[64] dma_buf;

void publish_to_device() {
    dma_buf[0] = 1;
    @cache_clean_range(&dma_buf[0], 64);   // make the write visible to the device
    @barrier_dma();
}

void consume_from_device() {
    @cache_invalidate_range(&dma_buf[0], 64);  // drop stale lines before reading
    @barrier_dma();
    if (dma_buf[0] == 0) { return; }
}
```

**NOTES**
- Before a device READS your buffer: clean. After a device WROTE your buffer:
  invalidate. Getting this backwards loses data silently.
- `@cache_invalidate_icache` is required after writing code you will execute;
  pair it with `@cpu_flush_pipeline()`.
- `@cache_writeback` (CLWB) is the persistent-memory primitive — it keeps the
  line valid, so a following read is still a cache hit.
- Several of these are ARM/RISC-V concepts with no x86 instruction; on a target
  that lacks one, ZER emits the nearest available barrier or evaluates the
  arguments and does nothing. `@cache_zero_line` and `@tlb_flush_asid` are the
  two where the no-op is most likely to surprise — check the emitted C if you
  depend on the effect.

---

### @cstr(buf, slice)

**DESCRIPTION**
Copy a `[*]u8` slice into a fixed buffer and append NUL terminator.
For C interop (C functions expect NUL-terminated strings).

**EXAMPLE**
```zer
u32 main() {
    u8[64] cbuf;
    const [*]u8 name = "hello";
    *u8 cname = @cstr(cbuf, name);    // "hello\0" in cbuf, returns &cbuf[0]
    if (cbuf[5] != 0) { return 1; }
    if (*cname != 'h') { return 2; }
    return 0;
}
```

**NOTES**
- Returns a pointer to the start of the buffer. If the slice plus its NUL does
  not fit, it TRAPS at run time with `@cstr buffer overflow` — it never
  truncates silently.

- Takes exactly TWO arguments, and their shapes are an ALLOW-list, not a
  deny-list. The destination must be a fixed array `u8[N]`, a slice `[*]u8`, or
  a `volatile`/`*opaque` pointer at a hardware boundary; the source must be a
  slice (a string literal is one — slice an array with `arr[0..]`). Anything
  else is rejected. Before this was an allow-list, `@cstr(some_u32, sl)` was
  accepted BY DEFAULT and memcpy'd through an address taken from an integer:
  no mmio range, no alignment check, no bounds check.
- The destination may not be `const`.

<!-- audit: expect-trap: @cstr buffer overflow -->
```zer
u32 main() {
    u8[4] small;
    const [*]u8 name = "hello";          // 5 bytes + NUL does not fit in 4
    *u8 c = @cstr(small, name);          // TRAPS
    return *c;
}
```

---

### (Type)expr — C-Style Cast

**DESCRIPTION**
Explicit type conversion using C-style syntax. Narrowing truncates by default.

**SYNTAX**
```zer
(TargetType)expression
```

**EXAMPLE**
```zer
struct Motor { u32 speed; }
Motor motor;

u32 main() {
    u8 small = 42;
    u32 big = (u32)small;          // widening
    u16 trunc = (u16)big;          // narrowing (truncate)
    f32 ratio = (f32)big;          // int → float value convert
    *Motor motor_ptr = &motor;
    *opaque opaque_ctx = (*opaque)motor_ptr;   // type erase
    *Motor m = (*Motor)opaque_ctx;             // pointer cast (provenance checked)
    return 0;
}
```

**THE TARGET MUST BE A KEYWORD TYPE — a bare user type name is NOT a cast**
`(Name)expr` is parsed as the parenthesised expression `(Name)` followed by
`expr`, because `(x)` has to keep meaning "the variable x". Only these start a
cast: the primitive keywords (`u8`..`u64`, `i8`..`i64`, `usize`, `f32`, `f64`,
`bool`, `void`, `opaque`), `?`, `const`, `volatile`, and `*`. (`(?T)x` parses as a
cast but is always refused — "invalid cast from 'u32' to '?u32'": a `T` already
converts to `?T` implicitly, so write `?u32 o = x;`.) So a POINTER to a
user type works and a bare user type does not:

```zer
(*Motor)ctx        // OK — the `*` makes it unambiguous
(Motor)x           // NOT a cast — the compiler reports a syntax error at `x`
(State)n           // NOT a cast — and int -> enum needs a checked door anyway
(Meters)n          // NOT a cast — use @cast for a distinct typedef
```

Use the named intrinsic for each of these: `@cast(Meters, n)` for a distinct
typedef, `@bitcast(State, n)` for an enum (checked at runtime against the
variant set), `@ptrcast` / `@pun` between pointer types, `@inttoptr` for an
address.

**NOTES**
- Widening: always safe, no data loss.
- Narrowing: always truncates (keeps low bits). Use `@saturate` for clamping.
- `@bitcast` required for raw bit reinterpretation (e.g., u32 bits → f32).
- `@truncate`, `@ptrcast`, `@inttoptr` still work — `(Type)expr` is sugar.

---

### @atomic_load, @atomic_store, @atomic_cas

**DESCRIPTION**
Atomic load, store, compare-and-swap. Sequential consistency.
Uses GCC `__atomic_load_n` / `__atomic_store_n` / `__atomic_compare_exchange_n`.

**EXAMPLE**
```zer
u32 counter;
u32 lock;

void demo() {
    u32 val = @atomic_load(&counter);
    @atomic_store(&counter, 42);
    bool swapped = @atomic_cas(&lock, 0, 1);
}
```

Every VALUE operand (the stored value, the operand of an arithmetic atomic, the
expected and desired values of a cas) flows into the CELL like an assignment does
(BUG-1586): `@atomic_store(&u16cell, some_u32)`, a negative constant into an
unsigned cell, a float or a pointer are compile errors — convert explicitly
(`@truncate(u16, x)`). A literal that fits the cell is fine.

---

### @atomic_add, @atomic_sub, @atomic_or, @atomic_and, @atomic_xor, @atomic_nand, @atomic_xchg

**DESCRIPTION**
Atomic read-modify-write. Returns value BEFORE the operation.
`@atomic_xchg` swaps the value. All sequential consistency.

**EXAMPLE**
```zer
u32 counter;
u32 lock;
u32 main() {
    u32 old = @atomic_add(&counter, 1);
    u32 old_lock = @atomic_xchg(&lock, 1);
    return old + old_lock;
}
```

**TARGETS (BUG-1197)**: an integer cell of exactly 8, 16, 32 or 64 bits. A
`uN` / `iN` of another width is refused (the hardware operation acts on the whole
carrier and would leave a value outside `uN`). An `enum` or `bool` cell may be
read with `@atomic_load` and nothing else — an arithmetic or bitwise atomic can
produce a value that is not a variant (`@atomic_add` stored 5 into a 3-variant
enum). Keep such state in an integer and convert with `@try_enum`.

---

### @atomic_add_fetch, @atomic_sub_fetch, @atomic_or_fetch, @atomic_and_fetch, @atomic_xor_fetch

**DESCRIPTION**
Atomic read-modify-write. Returns value AFTER the operation (new value).

**EXAMPLE**
```zer
u32 counter;

void bump() {
    u32 new_count = @atomic_add_fetch(&counter, 1);  // returns counter + 1
}
```

---

**Atomic restrictions (all `@atomic_*` intrinsics):**
- The target must be SHARED-CAPABLE storage. A **stack local** is rejected — an
  atomic on private frame memory is meaningless, since no other thread can hold a
  stable reference to it. Use a global, a global struct field, or take the address
  as a parameter (`void bump(*u32 p) { @atomic_add(p, 1); }`)
- First argument must be the address of an INTEGER global or struct field —
  `@atomic_add(&counter, 1)`, `@atomic_store(&s.flag, 1)`. Width must be 1, 2, 4
  or 8 bytes; `u128`, a non-native width like `u24`, a float, or a struct is
  rejected. The target does NOT need to be a `shared struct` — `shared` is a
  mutex, and taking a lock to perform a lock-free operation would defeat the
  point. Atomics on a plain global are the intended lock-free idiom
- Width must be 1, 2, 4, or 8 bytes
- Not allowed on packed struct fields (alignment)
- 64-bit atomics on 32-bit targets warn about libatomic dependency

---

---

### @critical { }

**DESCRIPTION**
Interrupt-disabled block. Disables interrupts on entry, re-enables on exit.
Per-architecture interrupt disable/enable.

`return`, `break`, `continue`, and `goto` are **banned** inside `@critical` blocks — jumping out would skip the interrupt re-enable, leaving the system with interrupts permanently disabled.

`yield`, `await`, and `spawn` are also **banned** inside `@critical` — both directly and transitively (calling a function that yields/spawns is also rejected). Yield/await would suspend with interrupts disabled (system hang). Spawn would create a thread with interrupts disabled (hardware-unsafe).

Turning interrupts back on inside the block — `@cpu_enable_int()`, `@cpu_restore_int_state(...)`, or waiting for one with `@cpu_wait_int()` / `@cpu_deep_sleep()`, directly or in a called function — is **banned** too: code after that point would run unprotected while the compiler still treats it as inside `@critical` (and a wait with interrupts off never wakes on x86).

`@cond_wait` / `@cond_timedwait` are **banned** inside `@critical`, directly or in a
called function (the wait would release and re-take a mutex with interrupts off), and
every `@cond_*` / `@sem_*` / `@barrier_wait` that BLOCKS is banned in an interrupt
handler the same two ways. Signalling (`@cond_signal`, `@sem_release`) is allowed.

The interrupt-disable sequence is chosen per target (ARM M-profile PRIMASK, AArch64
DAIF, ARM A/R CPSR, AVR SREG, RISC-V `mstatus`, x86 `cli`). In user mode (hosted
Linux/macOS/Windows) no interrupt can preempt the program and the block is a full
fence. A bare-metal build for an architecture with no sequence (MSP430, Xtensa, MIPS,
PowerPC, …) is a **compile error** (`#error`) rather than a block that silently masks
nothing.

**EXAMPLE**
```zer
u32 shared_counter;

void tick() {
    @critical {
        // interrupts disabled here
        shared_counter += 1;
    }
    // interrupts re-enabled
}
```

### Converting a float to an integer — DEFINED, and it SATURATES

C leaves a float-to-integer conversion UNDEFINED when the value does not fit, and the
result really does vary: the same emitted C gave `4294967295` at `-O0` and `0` at `-O2`.
ZER defines it. **The conversion SATURATES to the target's range, and NaN becomes 0.**

```zer
i32 printf(const *u8 fmt, ...);

u32 main() {
    f64 big  = 1e20;
    f64 neg  = -1.5;
    f64 frac = 3.7;

    if ((u32)frac != 3)          { return 1; }   // in range — plain truncation toward zero
    if ((u32)neg  != 0)          { return 2; }   // below the range — clamps to 0
    if ((u32)big  != 4294967295) { return 3; }   // above the range — clamps to the max
    if ((i32)big  != 2147483647) { return 4; }
    if ((i32)(-1e20) != -2147483648) { return 5; }
    if ((u8)300.0 != 255)        { return 6; }

    printf("float->int saturates\n");
    return 0;
}
```

The rule matches Rust's `as`, and it follows ZER's existing split: a **memory** violation
halts (slice OOB, misaligned `@inttoptr`, a bad `@pun`), while an **arithmetic** result
gets a defined value — which is already why integer overflow wraps rather than trapping.

`@saturate(T, x)` is the same operation under its own name, so both spellings agree:

```zer
u32 main() {
    f32 over = 2147483648.0;
    if (@saturate(i32, over) != 2147483647) { return 1; }
    if ((i32)over            != 2147483647) { return 2; }
    return 0;
}
```

**NaN is tested first, deliberately.** Every comparison against NaN is false, so a range
check written the obvious way falls straight through to the raw cast — the exact UB being
removed. This holds at EVERY width, `u128` / `i128` and `u65`..`u127` included — those
used to keep only a NaN trap followed by a raw cast (undefined for an infinity or an
out-of-range value); they saturate like every other width since BUG-1064.

**It works in a global initializer too**, where the value is a compile-time constant:

```zer
u32 gbig = (u32)1e20;      // 4294967295
u32 gneg = (u32)(-1.5);    // 0
i8  gmin = (i8)(-1e20);    // -128
u32 main() {
    if (gbig != 4294967295) { return 1; }
    if (gneg != 0)          { return 2; }
    if ((i32)gmin != -128)  { return 3; }
    return 0;
}
```

A literal that does not fit is a **warning**, not an error — rejecting `(u32)(-1.5)` while
the same value through a variable is defined would be two spellings disagreeing.

**`@truncate` on a float is a compile error.** `@truncate` means "keep the low bits" and a
float has none; giving one primitive two unrelated meanings by operand type is the kind of
overload this language avoids. Use the cast or `@saturate`, which already say it:

<!-- audit: skip -->
```zer
u32 bad(f32 x) {
    return @truncate(u32, x);   // ERROR — @truncate has no meaning on a float
}
```

### Forging an enum traps at the point of forgery

ZER has no int-to-enum cast, so the only way to produce a value outside an enum's declared
variants is a bit-level conversion. Those are legitimate — reading an enum out of a
hardware register is a real firmware idiom — so ZER **tracks** rather than bans: the
conversion compiles, and a guard traps if the value is not a declared variant. Without it
an exhaustive `switch` silently runs its last arm on a value that matches none.

There are exactly **three** doors, and each carries the guard:

| conversion | guarded |
|---|---|
| `@bitcast(Enum, n)` | yes |
| `@truncate(Enum, n)` | yes |
| `@saturate(Enum, n)` | yes |

`@cast` is **not** a fourth door: it requires a distinct typedef and cannot name a bare
enum. The guard also recurses through struct fields, optional payloads and array elements,
so `@bitcast(Box, 7)` where `struct Box { State s; }` is checked too — at ANY nesting depth
and for an array of ANY length (checked by a run-time loop; BUG-1449 — the walk used to stop
at 8 structs deep and skip arrays over 4096 elements).

The same `@bitcast` guard covers a **bool** (a byte other than 0 / 1) and the presence byte
of a value optional (`?T`), wherever they sit in the target (BUG-1448):

```zer
struct Flags { bool on; u8 pad; u16 rest; }

u32 main() {
    u32 w = 1;
    Flags f = @bitcast(Flags, w);   // byte 0 is 1 — a real `true`, no trap
    if (!f.on) { return 1; }
    return 0;
}
```

`@bitcast(Flags, (u32)2)` compiles and traps with
`@bitcast produced a bool that is neither true nor false`.

```zer
enum State { idle, running, done }

u32 main() {
    State s = @bitcast(State, 2);   // 2 IS a declared variant — no trap
    switch (s) {
        .idle    => { return 1; }
        .running => { return 2; }
        .done    => { return 0; }
    }
}
```

`@bitcast(State, 7)` compiles and traps at run time with
`@bitcast produced a value that is not a declared variant of this enum`.

### Argument counts are checked

An intrinsic that takes nothing used to accept anything and silently discard it, which
makes a typo look purposeful — the reader's reasonable belief is that the arguments do
something. Every intrinsic now reports its own arity, and so does `spawn`:

<!-- audit: skip -->
```zer
void worker(u32 v) { }

u32 bad() {
    @trap(1, 2, 3);        // ERROR — @trap takes no arguments, the message is fixed
    @barrier(1);           // ERROR — a fence takes no arguments
    spawn worker();        // ERROR — spawn target 'worker' expects 1 argument, got 0
    spawn worker(1, 2, 3); // ERROR — expects 1 argument, got 3
    return 0;
}
```

`spawn` is worth calling out: the direct call `worker(1,2,3)` was always rejected, but the
`spawn` spelling of the same program used to reach the C compiler instead — extra arguments
dropped, missing ones reading an auto-zeroed slot.

---

## HARDWARE SUPPORT

### mmio

**DESCRIPTION**
Declare valid MMIO address ranges. Required for @inttoptr (unless --no-strict-mmio).
Multiple ranges allowed. Checked at compile time for constants, runtime for variables.

**SYNTAX**
```zer
mmio 0x40020000..0x40020FFF;
mmio 0x40011000..0x4001103F;
```

---

### volatile

**DESCRIPTION**
Prevents compiler from optimizing away reads/writes. Required for MMIO registers.

**SYNTAX**
```zer
volatile *u32 reg = @inttoptr(*u32, 0x40020014);
```

**NOTES**
- Shared globals accessed from interrupt handlers must be volatile. This holds
  even when the ISR reaches the global INDIRECTLY — through a helper, or through
  a function bound to a local function pointer (`*() fp = bump; fp();`).
- A read-modify-write (`reg |= 1`, `g = g + 1`) of a volatile global shared with an
  interrupt handler is a compile error OUTSIDE `@critical` (non-atomic RMW) — see
  `interrupt` for the full set of ISR rules, and for the one exception (a single
  handler updating a counter that the rest of the program only reads).
- INDEXING a volatile `*T` (`reg[i]`) is bounds-checked against the `mmio`
  declaration, but only when the compiler can DERIVE the bound — which it can do
  only for a pointer obtained directly from `@inttoptr(*T, <const addr>)` inside
  a declared range AND never reassigned or address-taken afterwards (for a local,
  anywhere in its function; for a global, anywhere in the program — a remap in
  another function counts, and so does a reassignment later in a loop body, which
  reaches an earlier index on the next iteration). A parameter, alias, struct
  field or reassigned pointer carries no bound, so indexing one is a compile
  error rather than an unguarded access. The element may be a struct: a register
  BLOCK `volatile *Regs r` indexes as `r[i].sr`, bounded by `sizeof(Regs)`.

<!-- audit: expect-error: no compile-time MMIO bound is known for this pointer -->
```zer
mmio 0x40020000..0x40020FFF;

u32 ok() {
    volatile *u32 base = @inttoptr(*u32, 0x40020000);
    return base[2];                       // OK — bound derived, range-checked
}

u32 bad(volatile *u32 reg, u32 i) {
    return reg[i];                        // COMPILE ERROR — no bound for a param
}
```

```zer
mmio 0x40000000..0x400000FF;
struct Regs { u32 cr; u32 sr; u32 dr; u32 pad; }   // one 16-byte register block

u32 status(u32 i) {
    volatile *Regs r = @inttoptr(*Regs, 0x40000000);
    return r[i].sr;          // bound: 256 / 16 = 16 blocks; an unproven i is guarded
}
```

<!-- audit: expect-error: never reassigned -->
```zer
mmio 0x40000000..0x400000FF;
u32 main() {
    volatile *u32 r = @inttoptr(*u32, 0x40000000);
    r = @inttoptr(*u32, 0x400000F0);      // reassigned: the declaration's bound is gone
    return r[10];                         // ERROR — would read 0x40000118, outside the range
}
```

- A SLICE over an array that lives in volatile or const memory keeps the
  qualifier. For a volatile register block's array field the view must be
  `volatile [*]T`, and for a const object's array field `const [*]T` — at every
  place a view is formed (a var-decl, an assignment, a call argument, a
  sub-slice `r.arr[0..2]`, a return). Dropping it is a compile error ("cannot
  form a non-volatile slice over a volatile array field …"): without `volatile`
  the C compiler may merge or delete the device accesses through the view, and
  without `const` the view could write to read-only memory.

```zer
struct Fifo { u32[4] slot; }
volatile Fifo gdev;
struct Tab { u32[4] v; }

void kick(volatile [*]u32 s) { s[0] = 1; s[0] = 2; }     // both stores happen
u32 sum(const [*]u32 s) {
    u32 t = 0;
    for (u32 i = 0; i < s.len; i += 1) { t += s[i]; }
    return t;
}

u32 main() {
    kick(gdev.slot);                  // volatile field -> volatile [*]u32
    volatile [*]u32 w = gdev.slot;
    w[1] = 3;
    const Tab ct;
    if (gdev.slot[0] != 2 || gdev.slot[1] != 3) { return 1; }
    if (sum(ct.v) != 0) { return 2; }  // const field -> const [*]u32
    return 0;
}
```

<!-- audit: expect-error: cannot form a non-volatile slice over a volatile array field -->
```zer
mmio 0x40000000..0x400000FF;
struct Uart { u32[4] fifo; }
void kick([*]u32 s) { s[0] = 1; s[0] = 2; }   // a plain view: the first store may vanish
u32 main() {
    volatile *Uart u = @inttoptr(*Uart, 0x40000000);
    kick(u.fifo);                              // ERROR — drops volatile
    return 0;
}
```

---

### interrupt

**DESCRIPTION**
Interrupt handler declaration. Emits `__attribute__((interrupt))`.

**SYNTAX**
```zer
interrupt USART1 {
    // handler body
}

interrupt UART_1 as "USART1_IRQHandler" {   // explicit symbol name
    // handler body
}
```

**NOTES**
- The handler's C symbol is `NAME_IRQHandler`, or exactly the `as "SYMBOL"`
  string (which must be a C identifier) — match it to your vector table.
  `section("...")` before `interrupt` places the handler (e.g. `.ramfunc`).
- `@critical` masks interrupts on bare metal: ARM M-profile (PRIMASK), A/R
  (CPSR), AArch64 (DAIF), RISC-V (mstatus.MIE — only that bit is restored), AVR,
  and x86 when the build is freestanding. It falls back to a memory fence only in
  USER MODE — a hosted C library AND an operating system (`__linux__`, `_WIN32`,
  `__APPLE__`, …); a newlib bare-metal toolchain that reports `__STDC_HOSTED__ ==
  1` still gets the real instruction. `-DZER_FREESTANDING` forces bare metal.
- Slab.alloc() inside interrupt → compile error (calloc may deadlock).
- A global touched from an interrupt handler AND from other code must be
  `volatile` ("global 'g' is accessed from both interrupt and main code — must
  be declared volatile"). Reaching it INDIRECTLY counts: through a helper, a
  function pointer, or a global pointer whose initializer is `&g` (the ISR
  writing `*gp` and main reading `g` touch the same global). A helper that ONLY
  interrupt handlers call (directly, never through a function pointer, a spawn or
  from regular code) is part of the handler, not main code: its accesses count on
  the interrupt side only. That needs the helper to be `static`, or the program to
  have its own `main` (in a `--lib` build C could call it).
  <!-- audit: compile-only: an interrupt block does not build on hosted x86-64 -->
  ```zer
  u32 count;
  void bump() { count = count + 1; }      // only TIMER0 reaches it
  interrupt TIMER0 { bump(); }
  u32 main() { return 0; }                // compiles: main never touches count
  ```
- A `const` global needs none of this — it cannot change, so reading it from a
  handler and from main cannot race (`const u32 LIMIT = 10;` read on both sides
  compiles). A `const` POINTER / slice is different: the constant is the pointer,
  and what it points at is still shared data under the rules above.
- A read-modify-write (`g += 1`, `g = g | 4`) of such a global must run inside
  `@critical` (or use `@atomic_*`) on EVERY side that does one — an interrupt can
  land between the read and the write. A plain single-word read or store needs
  neither.
- **The tick-counter exception.** ONE handler may read-modify-write a volatile
  single-word global with no `@critical` when the rest of the program only READS
  it: the handler is then the cell's single writer, nothing can run between its
  load and its store that writes the cell, and a reader sees the old or the new
  word. The compiler accepts this only when it can see all of it: exactly one
  handler reaches the global (helpers that only that handler calls count as the
  handler), no other code assigns it — whole, compound, or a bit-slice
  (`g[3..0] = 1`) — and its address (`&g`) is taken nowhere in the program.
  Reading it, including a bit extract `g[3..0]`, is free. Anything else is the
  rule above. (Like `@critical`, this assumes a handler never runs concurrently
  with itself; a per-CPU instance of one handler on an SMP system is two writers
  and needs `@atomic_*`.)
- TWO interrupt handlers sharing a global are treated exactly like an ISR and
  main: with nested priorities one handler preempts the other mid-update.
- The same rule covers a peripheral REGISTER reached through a pointer bound to a
  constant `@inttoptr` — even when each side forms its own pointer (`volatile *Regs
  u = @inttoptr(*Regs, 0x40000000); u.ctrl |= 1;` in the handler and in main): the
  register is identified by the BYTES it occupies (BUG-1480), so `u[1]` through a
  `*u32` at the base and `r.status` through a `*Regs` are the same register, and a
  non-constant index `u[i]` counts as every register from the base to the end of
  its `mmio` range. A write made by a helper THROUGH a pointer parameter
  (`void setb(volatile *Regs p) { p.ctrl |= 2; }`, called with a register pointer)
  lands on the register its argument points at (BUG-1481). Both sides'
  read-modify-writes must sit inside `@critical`.
- `Pool`, `Ring`, `Slab` and `Arena` cannot be shared between an interrupt
  handler and other code — their bookkeeping is updated in several non-atomic
  steps, and `volatile` cannot fix that. Give each context its own, or hand
  values across in a volatile single-word variable or an `@atomic_*` cell.
- `@once` must not be reachable from an interrupt handler ("@once is reachable
  from an interrupt handler"): its state flag is not interrupt-safe, so the body
  can run twice or be observed half-done.
- A hosted x86-64 GCC refuses `__attribute__((interrupt))`, so a program with an
  `interrupt` block builds only for a bare-metal target; the checker still
  checks every rule above on any host.

<!-- audit: compile-only: an interrupt handler only builds for a bare-metal target -->
```zer
volatile u32 ticks;               // touched by an ISR and by main: must be volatile

interrupt TIM2 {
    @critical { ticks += 1; }     // a read-modify-write: inside @critical
}

u32 main() {
    @critical { ticks += 4; }     // ...on BOTH sides
    u32 now = ticks;              // a plain single-word read needs no @critical
    return now - now;
}
```

<!-- audit: compile-only: an interrupt handler only builds for a bare-metal target -->
```zer
volatile u32 ticks;               // the tick counter: ONE handler writes it...

interrupt TIM2 { ticks += 1; }    // ...so its read-modify-write needs no @critical

u32 elapsed(u32 since) { return ticks - since; }   // everyone else only reads

u32 main() {
    u32 start = ticks;
    while (elapsed(start) < 10) { }
    return 0;
}
```

<!-- audit: expect-error: is read-modify-written and is shared between interrupt and main code -->
```zer
volatile u32 ticks;
interrupt TIM2 { ticks += 1; }    // ERROR — main writes it too (see below)
u32 main() {
    ticks = 0;                    // a second writer: put BOTH updates in @critical
    return 0;
}
```

<!-- audit: expect-error: shared between interrupt and another interrupt handler code -->
```zer
volatile u32 g;
interrupt TIM2 { g += 1; }        // ERROR — TIM3 can preempt TIM2 mid-update
interrupt TIM3 { g += 1; }
u32 main() { return 0; }
```

---

### asm

**DESCRIPTION**
Inline assembly. Escape hatch for operations not covered by verified intrinsics.
Allowed only inside `naked` functions.

**SYNTAX**
```zer
naked void idle() {
    asm("cpsid i");        // disable interrupts
    asm("wfi");             // wait for interrupt
}
```

Operands are written in the STRUCTURED form below. The GCC-style inline
`asm("mov %0, %1" : "=r"(out) : "r"(in))` is a compile error: its operands are raw
text, so the race, lock, lifetime and move analyses could not see the ZER values
they name. The inline form's argument must be ONLY string literals (adjacent ones
concatenate, `asm("nop\n" "nop")`): no comments, names or colons between them
(BUG-1580 — a `/* " */` comment used to hide the operand list from the check).

**STRUCTURED FORM**
Besides the GCC-style string, a structured `asm { }` block names every operand
by register. `instructions:` is one string, `outputs:` / `inputs:` map a
register name to a ZER lvalue / value, `clobbers:` is a list, and **`safety:`
is MANDATORY and must be at least 30 characters** — the audit trail; shorter is a
compile error. Like the string form it is allowed only in a `naked` function.

An OUTPUT is a raw register value, so its destination must be a type every bit
pattern is a valid value of: an integer, or a nullable `?*T` (unwrap it before use).
A non-null `*T` (the register may hold 0), an enum and a bool are refused — output
into an integer and convert it (`@try_enum`, or a comparison).

```zer
u64 out_val;
const u64 in_val = 42;

naked void copy_reg() {
    asm {
        instructions: "mov %1, %0"
        outputs: { "rax" = out_val }
        inputs:  { "rdi" = in_val }
        clobbers: [ "memory" ]
        safety: "plain register move — no memory access, no flags consumed"
    }
}

u32 main() {
    volatile u32 never = 0;
    if (never == 42) { copy_reg(); }    // compiled, not executed on the host
    return 0;
}
```

**STRUCTURAL RULES (both forms)**
A block holds **at most 16 instructions** and **no label**. Both rules read the text
the assembler will see — the string literals' contents with their escapes decoded —
so the separator may be a `;`, a line break, or an escape (`\n`, `\x0a`), in the
structured `instructions:` string and in the inline `asm("...")` form alike. An asm string
takes the escapes of any ZER string (`\n \t \r \\ \" \0 \xHH`); it is written into the
generated C so that C reads the same bytes.
A trailing separator or a blank line is not an instruction. A label is a statement's
first token followed by `:`, in any assembler spelling (`again:`, `.L1:`, `1:`).
These are audit rules over a block's shape, not a control-flow guarantee: split a
longer sequence into several blocks, and express branching in ZER (`if` / `while`).

**WHEN TO USE**
- Prefer `@intrinsic()` calls — verified, safe, portable across archs.
- Use `asm` only for operations not yet covered by intrinsics (new vendor extensions, experimental hardware, niche use cases).
- For external asm code, use `cinclude "foo.S"` instead.

**AUDIT**
```bash
grep -rnE "\basm\s*[(]" src/
```

---

### naked functions

**DESCRIPTION**
A function whose body is pure `asm(...)` statements plus `return` — the only
place `asm` is allowed.

**The `naked` attribute itself is NOT emitted today.** The compiler says so
("'naked' is accepted for asm permission but the attribute is NOT emitted: GCC
will still generate a prologue/epilogue"): you do not get your own frame layout,
your own `ret` / `iret` / `eret`, or untouched callee-saved registers. For true
naked semantics, write the function in C or assembly and bring it in with
`cinclude`.

**SYNTAX**
```zer
naked void reset_handler() {
    asm("ldr sp, =_stack_top");
    asm("b main");
}
```

---

### section attribute

**DESCRIPTION**
Place a global variable or a function in a named linker section. Emits
`__attribute__((section("...")))`. `section(...)` comes first, before the type.

```zer
section(".data.fast") u32 counter;          // a variable
section(".text.hot") u32 hot(u32 x) {       // a function
    return x + 1;
}

u32 main() {
    counter = hot(1);
    if (counter != 2) { return 1; }
    return 0;
}
```

**NOTES**
- Any global declaration form takes it — `volatile`, `const`, `static`,
  `threadlocal`, an array, a `Pool`/`Ring` — and so does an `interrupt` handler
  (`section(".ramfunc") interrupt TIM2 { ... }`). On a declaration that cannot
  carry it (a `struct`, an `enum`, a `typedef`) it is an error, not a no-op.
- Whether the named section exists, is placed at the right address, and is
  loaded/zeroed at boot is the linker script's job (a hardware-consequence
  fact, outside the checker).

```zer
section(".dma") volatile u8[64] dmabuf;     // a DMA buffer in DMA-reachable RAM
section(".noinit") static u32 boot_count;   // survives a reset (linker script permitting)
u32 main() { dmabuf[0] = 1; boot_count += 1; return 0; }
```

---

## MODULES

### import

**DESCRIPTION**
Import another ZER file. Functions are visible by default.
`static` functions are not exported.

**SYNTAX**
```zer
import uart;               // imports uart.zer from same directory
import gpio;
```

**EXAMPLE**
```zer
// uart.zer:
void uart_init(u32 baud) { }
static void internal_helper() { }   // not visible to importers

// main.zer:
import uart;
u32 main() {
    uart_init(9600);       // OK
    // internal_helper();  // COMPILE ERROR — static
    return 0;
}
```

**WHOLE-PROGRAM CHECKS**
The rules that need to see the whole program run over EVERY module, not just
the main file (BUG-1037): the per-statement deadlock check on `shared` structs,
`--stack-limit` (an imported function's frame counts in main's chain), the
Arena / Barrier "never initialised" check (an arena declared and used in a
module may receive its backing store in main), and `*opaque` call-site
provenance. A container global (`Pool`, `Ring`, `Slab`, `Arena`) declared in a
module is addressable from its importers like any other global — `scratch =
Arena.over(mem);` in main for a module's `Arena scratch;` compiles (BUG-1040).

A module's `static` globals are part of those whole-program checks too
(BUG-1199): a thread, an interrupt handler and main reaching one through the
module's functions is checked exactly like a shared global — a data race, a
missing `volatile`, an allocator shared with an ISR, a plain access to an atomic
cell.

**Two modules, one name (BUG-1200).** When two imported modules each declare the
same top-level name (function, global or type), code that owns neither may not
use the bare name — it is reported as ambiguous instead of silently binding to
the first-registered one. A qualified `mod.name` works when `mod` owns the
first-registered declaration, and is refused (not silently retargeted) when it
names the second. Each module's own body always sees its own. Give such names
distinct spellings, or make them `static` — see `docs/limitations.md`.

**QUALIFIED CALLS**
Both unqualified and module-qualified calls work:
```zer
import config;
u32 a = MAX_SIZE();           // unqualified — OK
u32 b = config.MAX_SIZE();    // qualified — also OK
```

**NOTES**
- Circular imports are a compile error.
- No header files needed.

---

### cinclude

**DESCRIPTION**
Include a C header file. Passes through to `#include` in emitted C.
Does NOT register C symbols — you must declare every C function you want
to call as a ZER function signature.

**SYNTAX**
```zer
cinclude "<stdlib.h>";
cinclude "my_header.h";
```

**EXAMPLE**
```zer
cinclude "<stdlib.h>";

i32 abs(i32 x);                  // declare every C function you call
i64 labs(i64 x);

u32 main() {
    if (abs(-5) != 5) { return 1; }
    if (labs(-7) != 7) { return 2; }
    return 0;
}
```

**NOTES**
- The ZER declaration is emitted next to the header's own, so it must agree with
  it in C terms or GCC rejects the pair. `u8` is `unsigned char`, not `char`, so a
  C `const char *` parameter cannot be redeclared as `const *u8` beside its header
  (`atoi`, `strlen`), and `*opaque` is ZER's tracked pointer, not `void *`, so
  `*opaque malloc(usize)` beside `<stdlib.h>` does not build either. A function
  that is a MACRO in the header (`toupper` at `-O2`) cannot be redeclared at all.
  For those, put a small wrapper with ZER-friendly types in your own header and
  declare the wrapper — or use ZER's own `alloc` / `free` instead of `malloc`.
- C macros (stderr, stdout, etc.) are NOT accessible. Wrap in a C helper function.
- `_zer_` prefix is reserved — name helpers `zer_get_stderr`, not `_zer_stderr`.
- Names are emitted into C verbatim, so a name C cannot carry is refused (BUG-1446):
  a C keyword (`int`, `char`, `long`, `register`, `sizeof`, …) anywhere; a macro of
  the headers the generated code includes (`NULL`, `EOF`, `stdin`, `UINT32_MAX`,
  `SIGSEGV`, `PTHREAD_*`, …) anywhere, fields included; a C type name (`FILE`,
  `size_t`, any `*_t`) and C's reserved namespace (`__x`, `_X`) for anything but a
  field; and a C library function name (`memcpy`, `abort`, `exit`, `sched_yield`,
  `pthread_*`, …) for a DEFINITION — a function with a body or a global, which
  would replace the C function the runtime calls. A bodyless declaration of the C
  function itself (`i32 printf(const *u8 fmt, ...);`, `i32 abs(i32 x);`) is
  exactly how interop works and stays allowed, as does a local or parameter named
  like a libc function the function body does not call (`u32 time`, `u32 div`).

### Variadic `...` — and how to print

ZER has no built-in `print`. Formatted output is C's `printf`, declared as a bodyless
extern and called normally. That is what `...` exists for.

**SYNTAX**
```zer
i32 printf(const *u8 fmt, ...);      // declare it once, bodyless

u32 main() {
    printf("x=%d y=%s\n", 42, "ok");  // prints: x=42 y=ok
    printf("no args needed\n");        // fixed params alone are fine
    return 0;
}
```

No `cinclude` is required for `printf` — the declaration alone is enough, because the
emitted C is compiled by GCC which already has it. Use `cinclude "<stdio.h>";` when you
want the header's other declarations too.

Any C library function can be declared this way, including ones whose standard header
spells the types differently (`i32 strcmp(const *u8 a, const *u8 b);` against C's
`const char *`). Without a `cinclude`, ZER binds its declaration to the C symbol under a
private C name, so it never conflicts with a header the runtime includes. With a
`cinclude`, the header is the authority and your declaration must agree with it.

String literals are `[*]u8` and auto-coerce to `const *u8` at an extern call site, so
`"hello"` can be passed directly. Passing a literal to a NON-const `*u8` parameter is
rejected — that would allow a write into `.rodata`.

**RULES**
- `...` is allowed **only** on a bodyless extern declaration. A ZER function with a body
  cannot be variadic — it would read untyped, unverified arguments, which is the
  unchecked-boundary ban:
<!-- audit: expect-error: variadic '...' is only allowed on bodyless extern declarations -->
```zer
void g(const *u8 s, ...) { }   // ERROR: variadic '...' is only allowed on bodyless
                               //        extern declarations, not on a ZER function
                               //        with a body
```
- `...` must be the final parameter, and at least one named parameter must precede it:
  <!-- audit: expect-error: '...' requires at least one named parameter before it -->
  ```zer
  void f(...);                   // ERROR: '...' requires at least one named parameter before it
  ```
- A call must supply at least the fixed parameters; the variadic tail may be empty.
- A variadic argument has no parameter type to be converted to, so it must already be
  a **C scalar**: an integer (any width, `bool`, an enum, a `Handle`), a float, a typed
  pointer `*T`, a null-sentinel `?*T`, or a function pointer. A **string literal** is
  passed as its NUL-terminated pointer (`"ok"` crosses as `"ok".ptr`). Everything else is
  refused, because C would receive it as a struct — before this rule
  `printf("%s %d", "ok", 5)` printed `ok 2`: `%d` read the literal's hidden length.
  <!-- audit: expect-error: has no C scalar representation -->
  ```zer
  i32 printf(const *u8 fmt, ...);
  u32 main() {
      const [*]u8 s = "hi";
      printf("%.*s\n", (i32)s.len, s.ptr);  // OK — a slice crosses as its fields
      printf("%s\n", s);                    // ERROR: type 'const [*]u8' has no C scalar
      return 0;                             //        representation — pass '.ptr'
  }
  ```
  A slice variable is not known to be NUL-terminated, so pass `.ptr` with a length
  (`%.*s`); a struct or a value-optional passes its fields / its unwrapped value; an
  `*opaque` (which C sees as a 16-byte tagged value) passes `@ptrtoint(p)` or a typed `*T`.
- A variadic declaration cannot have an `*opaque` parameter or return: the `void *`
  bridge below cannot wrap a variadic call.
- Arguments in the variadic tail are **not type-checked against the format string.** This is
  C's contract, not ZER's — a `%d` paired with a `f64` is undefined behaviour exactly as it
  is in C. Everything else about the call (the pointer's validity, the slice's bounds, the
  lifetime of what you pass) is still verified normally.

**PRINTING WITHOUT VARIADICS**
For a single string, `puts` needs no variadic declaration at all:
```zer
i32 puts(const *u8 s);

u32 main() { puts("hello"); return 0; }
```

**NOTES**
- `stdout` / `stderr` are C **macros**, not variables, so they cannot be declared in ZER.
  To use `fprintf`, wrap them in a C helper:
  ```c
  /* my_io.h */
  static inline FILE *zer_get_stderr(void) { return stderr; }
  ```
  then `cinclude "my_io.h";` and declare `*opaque zer_get_stderr();` in ZER. Name it
  `zer_*`, never `_zer_*` — the `_zer_` prefix is reserved.

### Safe C Library Interop — `cinclude` + `*opaque` + `shared struct`

Two keywords make ANY C library fully safe from ZER:

These two examples name a C library's own header (`sensor.h`, `event_lib.h`), so
they are checked but cannot be built without that library.

**Memory safety** — wrap C pointers in `*opaque`:
<!-- audit: compile-only: needs the C library's sensor.h -->
```zer
cinclude "sensor.h";
*opaque sensor_open(const *u8 path);   // a string literal coerces to `const *u8`
void sensor_close(*opaque dev);
u32 sensor_read(*opaque dev);

u32 main() {
    *opaque dev = sensor_open("/dev/spi0");
    defer sensor_close(dev);          // zercheck: leak prevented
    u32 val = sensor_read(dev);       // zercheck: dev is ALIVE
    return 0;
}
// sensor_close(dev) fires via defer
// sensor_read(dev) after close = COMPILE ERROR (use after free)
```

**Concurrency safety** — wrap shared data in `shared struct`:
<!-- audit: compile-only: needs the C library's event_lib.h -->
```zer
cinclude "event_lib.h";
void event_register(void (*cb)());

shared struct State { u32 counter; *opaque handle; }
State g;

void on_event() {
    g.counter += 1;    // auto-locked — safe from ANY thread
}

u32 main() {
    g.counter = 0;
    event_register(on_event);    // C library calls on_event from its own thread
    return 0;
}
```

The auto-lock fires regardless of which THREAD calls the function — ZER `spawn`, C `pthread_create`, an OS callback thread. The lock is on the DATA (the `shared struct`'s mutex), not on the thread creation mechanism.

A `*opaque` field of a `shared struct` is for a C handle: pass it to C functions. Casting
it back to a ZER pointer — `@ptrcast(*T, g.handle)`, `(*T)h` or `@pun(*T, h)`, directly
or through a local copy or an `if (g.mh) |h|` capture — is a compile error, because the
resulting `*T` outlives the per-statement lock and two threads would write the object
unlocked. Keep ZER data in the shared struct itself.

An `interrupt` handler is not a thread, and a mutex is the wrong tool there (the
interrupted code may hold it). A `shared struct` global touched from an ISR and
from main is rejected with the ISR rules instead: it must be `volatile`, and a
read-modify-write of it must be done inside `@critical` or with `@atomic_*` (see
`interrupt`).

**The complete safety model:**
| Tool | Protects | Mechanism |
|---|---|---|
| `*opaque` | Pointer lifecycle (UAF, double-free, leak) | zercheck compile-time + runtime type_id |
| `shared struct` | Data race prevention | Auto-lock (recursive pthread_mutex) |
| `spawn` checker | Thread creation safety | Compile-time arg validation |

**How `*opaque` crosses into C (BUG-1594).** Inside ZER an `*opaque` is a tagged value
`{ptr, type_id}` (the runtime half of provenance); in C it is a `void *`. For a C function
declared in ZER (a bodyless declaration no module defines), every `*opaque` / `?*opaque`
parameter and return is passed as `void *` — so the header above may declare
`void *sensor_open(const char *path); uint32_t sensor_read(void *dev);` exactly as C does,
and a separately compiled `.c` file works too. A value coming back from C has unknown
provenance (type_id 0), which `@ptrcast` accepts. Two rules follow: a C function with an
`*opaque` parameter cannot be variadic, and its ADDRESS cannot be taken into a ZER function
pointer (the C function's signature uses `void *`) — wrap it in a ZER function instead.
A slice parameter (`[*]u8`) is a `{ptr, len}` struct C cannot spell: declare a C function's
string parameter as `const *u8` (a string literal or `s.ptr` passes to it). A slice or a
value-optional (`?u32`) anywhere in a C function's signature is a compile error; `?*T` is a
C pointer and is fine.

**What ZER cannot protect:** C library internal bugs. If the C library itself has data races or UAF in its own code, ZER can't fix that — same boundary as Rust's `unsafe extern`.

**SEE ALSO**
import, *opaque

---

### Standard library (`lib/`)

The repository ships three modules: `str.zer` (byte-slice helpers), `fmt.zer` (printing,
imports `str`) and `io.zer` (files through libc, hosted only). Imports resolve from the
ENTRY file's directory, so copy `lib/*.zer` and `lib/zer_helpers.h` next to your program.
`make check` builds and runs a program importing all three (`tests/test_lib.sh`).

| module | functions |
|---|---|
| `str` | `bytes_equal`, `bytes_equal_ci`, `bytes_compare`, `bytes_find`, `bytes_find_last`, `bytes_find_byte`, `bytes_contains`, `bytes_starts_with`, `bytes_ends_with`, `bytes_copy`, `bytes_fill`, `bytes_zero`, `bytes_trim_left`, `bytes_trim_right`, `bytes_trim`, `u8_is_space` / `_alpha` / `_digit` / `_alnum` / `_hex` / `_upper` / `_lower`, `u8_to_lower`, `u8_to_upper`, `parse_u64`, `parse_i64`, `fmt_u64`, `fmt_i64`, `fmt_hex` |
| `fmt` | `print`, `println`, `print_char`, `print_nl`, `print_u64` / `_u32` / `_i64` / `_i32` / `_usize`, `print_hex`, `print_hex_prefix`, `print_bool`, `eprint`, `eprintln`, `print_kv`, `print_kv_u32`, `print_progress` |
| `io` | `io_open` (returns `?*opaque`), `io_close`, `io_read`, `io_write`, `io_writeln`, `io_read_file_buf` (into a caller buffer, returns the filled view), `io_write_file` |

<!-- audit: skip -->
```zer
import fmt;
import io;
import str;
u8[64] buf;
u32 main() {
    println("hello");                       // stdout
    print_u32(42); print_nl();
    if (!io_write_file("out.txt", "data")) { return 1; }
    if (io_read_file_buf("out.txt", buf)) |s| {
        if (!bytes_equal(s, "data")) { return 2; }
    }
    return 0;
}
```

---

## COMPTIME

### comptime functions

**DESCRIPTION**
Compile-time evaluated functions. Replaces C `#define` macros.
All arguments must be compile-time constants. Zero runtime cost.

**SYNTAX**
```zer
comptime u32 BIT(u32 n) { return 1 << n; }
comptime u32 MAX(u32 a, u32 b) {
    if (a > b) { return a; }
    return b;
}
```

**EXAMPLE**
<!-- audit: expect-error: requires all arguments to be compile-time constants -->
```zer
comptime u32 BIT(u32 n) { return 1 << n; }
comptime u32 MAX(u32 a, u32 b) { if (a > b) { return a; } return b; }

void demo() {
    u32 mask = BIT(3);         // → 8 at compile time
    u32 big = MAX(10, 20);     // → 20 at compile time

    u32 x = 5;
    u32 y = BIT(x);            // COMPILE ERROR — x is not compile-time constant
}
```

**LIMITS**
- Recursive comptime call chains have a depth cap of 16. Exceeding it
  produces a clear compile error: `comptime call chain exceeded
  recursion depth (16) — split the computation, hoist constants, or
  reduce recursion depth`. Restructure to use iteration or split into
  multiple smaller comptime functions.
- A comptime body may use variable declarations, assignments (including
  compound and array-element forms), `if` / `else`, `for` / `while` /
  `do-while` with `break` and `continue`, `switch`, nested blocks and
  `return`. `goto`, labels, `defer`, `@critical`, `@once`, `spawn`, `asm`,
  a call to a run-time (non-comptime) function, and any condition or
  return value that does not fold to a constant are compile errors that
  name the construct (`... is not supported in a comptime body`). The
  interpreter never skips a statement it cannot model.
- A divisor that folds to zero (`x / 0`, `x /= 0`, `x %= 0`) is a compile
  error, not a folded 0.
- A comptime body sees its PARAMETERS, its own locals, and integer `const`
  GLOBALS (resolved at global scope — a same-named local of the caller does not
  capture them). Casts `(T)x` between integer types fold with the wrap the
  run-time conversion performs. A division needs no zero guard in a comptime
  body — a zero divisor makes the call a compile error instead.

```zer
const u32 SCALE = 4;
comptime u32 MUL(u32 x) { return x * SCALE; }
comptime u8 LOW(u32 x) { return (u8)x; }           // 300 -> 44
comptime u32 PER(u32 total, u32 n) { return total / n; }
u32 main() {
    if (MUL(3) != 12 || LOW(300) != 44 || PER(12, 4) != 3) { return 1; }
    return 0;
}
```

```zer
comptime u32 FIRST_OVER(u32 limit) {
    u32 x = 0;
    while (x < 100) {
        x += 3;
        if (x > limit) { break; }
    }
    return x;
}
u32 main() { return FIRST_OVER(10) - 12; }   // 0
```

---

### comptime if

**DESCRIPTION**
Conditional compilation. Replaces C `#ifdef`. Condition must be compile-time constant.
Only the taken branch is type-checked — dead branch is ignored entirely.

`comptime if` is a STATEMENT: it goes inside a function body. It cannot appear
at file scope to choose between two top-level declarations (that is a parse
error, "expected type at 'if'"); put the `comptime if` inside the function
instead, as below.

**SYNTAX**
<!-- audit: skip -->
```zer
comptime if (DEBUG) {
    // only compiled when DEBUG is true
} else {
    // only compiled when DEBUG is false
}
```

**CONDITIONS**
Accepted: `true` / `false` and integer literals, `const bool` and `const`
integer globals, comptime function calls with constant arguments (a
`comptime bool` function included), and expressions combining these with
`!`, `&&`, `||`, comparisons and arithmetic. A non-zero integer is taken as
true. `static_assert` accepts exactly the same conditions.

**EXAMPLE**
```zer
i32 puts(const *u8 s);
const bool DEBUG = true;
const u32 LEVEL = 2;
comptime bool VERBOSE(u32 lvl) { return lvl > 1; }

void log(const [*]u8 msg) {
    comptime if (DEBUG) {
        puts(msg.ptr);          // compiled only when DEBUG is true
    } else {
        // release: the call vanishes; this branch is not even type-checked
        no_such_function(msg);
    }
}

u32 main() {
    comptime if (VERBOSE(LEVEL)) { log("verbose"); }   // comptime call, const argument
    comptime if (LEVEL >= 2 && !DEBUG) { return 1; }   // expressions over consts
    log("hello");
    return 0;
}
```

---

### static_assert

**DESCRIPTION**
Compile-time assertion. Condition must evaluate to a compile-time constant. False → compile error with optional message.
Allowed at file scope and inside a function body; takes the same conditions as
`comptime if`.

**SYNTAX**
```zer
enum Color { red, green }
const u32 SIZE = 4;
const bool DEBUG = true;

static_assert(SIZE > 0, "size must be positive");
static_assert(Color.red == 0);
static_assert(DEBUG && SIZE == 4, "a const bool and an integer const");

u32 main() {
    static_assert(true, "inside a function too");
    return 0;
}
```

<!-- audit: expect-error: static_assert failed: buffer too small -->
```zer
const u32 SIZE = 4;
static_assert(SIZE > 8, "buffer too small");      // ERROR — prints the message
u32 main() { return 0; }
```

---

### Comptime Advanced Features

**DESCRIPTION**
Comptime functions support: local variables, loops (for/while), switch, arrays, struct return, float arithmetic, and enum values.

**SYNTAX**
```zer
// Locals and loops
comptime u32 SUM(u32 n) {
    u32 total = 0;
    for (u32 i = 0; i <= n; i += 1) { total += i; }
    return total;
}

// Array indexing
comptime u32 LUT(u32 i) {
    u32[4] t;
    t[0] = 10; t[1] = 20; t[2] = 30; t[3] = 40;
    return t[i];
}

// Struct return
comptime Point ORIGIN() { return { .x = 0, .y = 0 }; }

// Float arithmetic
comptime f64 DEG_TO_RAD(f64 deg) { return deg * 3.14159 / 180.0; }

// Enum values (compile-time evaluable)
enum Color { red, green, blue }
static_assert(Color.red == 0, "red is 0");
```

**What the fold guarantees (2026-09-24).** An INTEGER comptime function is
interpreted: locals, loops, `if`, `switch`, `break`/`continue`. Its answer is the
answer the same function gives at run time — every operation wraps at its type's
width, a `u64` above `2^63` divides, shifts and compares as unsigned (BUG-1207), a
`switch` compares in the subject's type (`-1 =>` on an `i32`, BUG-1208), a block
declaration shadows (`u32 x` inside `{ }` is a new `x`, BUG-1206), and an operation
the run time would TRAP on (division by zero, signed `MIN / -1`) is a compile error
rather than a constant. A STRUCT or FLOAT comptime result is folded from a single
`return <expr>;` — a body with any other shape is refused (BUG-1204; it used to take
the first `return` it found), and an `f32` result is rounded at every operation, as
the emitted `f32` code is (BUG-1205).

A `const`'s value is its initializer wrapped to its declared type, everywhere it is
used — `const u8 S3 = 200 + 200;` is 144, and `u8[S3]` has 144 elements (BUG-1209).

The integer conversions fold too: a C-style cast, `@truncate(T, x)` (keeps the low
bits) and `@saturate(T, x)` (clamps to T's range, reading `x` in its own signedness)
give the same constant the run-time conversion gives.

```zer
comptime u8 LOW(u32 x) { return @truncate(u8, x); }
comptime i8 CLAMP(i32 x) { return @saturate(i8, x); }
u32 main() {
    if (LOW(300) != 44) { return 1; }
    if (CLAMP(-300) != -128) { return 2; }
    if (CLAMP(5) != 5) { return 3; }
    return 0;
}
```

---

### Designated Initializers

**DESCRIPTION**
Initialize struct fields by name. Unmentioned fields auto-zero. Works in var-decl (local
AND global), assignment, call args, and return; a field that is itself a struct takes a
nested initializer.

**SYNTAX**
```zer
void func(Point q) { }
Point make() { return { .x = 0, .y = 0 }; }

u32 main() {
    Point p = { .x = 10, .y = 20 };
    p = { .x = 100, .y = 200 };
    func({ .x = 1, .y = 2 });
    return 0;
}
```

Field values are evaluated LEFT TO RIGHT in source order, in every one of those
positions (BUG-1210: an assignment `s = { .b = f(), .a = f() };` used to leave the
order to C, which does not define it).

**NOTES**
- An omitted field auto-zeroes — so a field whose zero is FORBIDDEN must be named. A
  non-null `*T` or function-pointer field (directly, or inside an omitted nested struct)
  would be NULL: compile error "designated initializer omits field '.p'". Initialize it,
  or declare the field `?*T`.
- A literal into an OPTIONAL struct (`?P o = { .x = 1 };`, `opt = { .x = 1 };`, a
  `?P` parameter, return or field) builds the struct and wraps it — the optional is
  present.
- An ARRAY value may initialize an array field (`{ .arr = local_arr }` copies it) or a
  `[*]T` field (`{ .s = buf }` views it, `len` = the array's size), in every form.
- A literal carrying a pointer into THIS frame (`{ .p = &x }`, a local array into a
  `[*]T` field, `{ .p = h.q }` of a local-derived `h`, `{ .p = maybe() orelse &x }`) may not
  outlive the frame — returning it, storing it to a global, passing it where the callee
  keeps it, or to a fire-and-forget `spawn` is a compile error, and so is assigning it to
  a local (`r = { .p = &x };`) that later escapes.

```zer
struct In { u32 a; u32 b; }
struct Cfg { In in; *u32 counter; ?u32 limit; }
u32 hits;
Cfg g = { .in = { .a = 1, .b = 2 }, .counter = &hits };   // global; .limit is null
u32 main() {
    *g.counter += 1;
    u32 lim = g.limit orelse 10;
    return g.in.a + g.in.b + hits + lim - 14;
}
```

---

### container — Parameterized Struct

**DESCRIPTION**
User-defined parameterized struct template. Stamps concrete struct per type argument (monomorphization). No methods — use free functions.

**SYNTAX**
```zer
container Stack(T) {
    T[64] data;
    u32 top;
}

Stack(u32) s;
void stack_push(*Stack(u32) s, u32 val) {
    s.data[s.top] = val;
    s.top += 1;
}
```

**NOTES**
- T substitution works in every field type that can mention it: `T`, `*T`, `?T`,
  `[*]T`, `T[N]`, `Handle(T)`, another container over T, and a function pointer
  whose parameters or return type mention T — `*(T) -> u32 cb;`,
  `?*(*T, u32) -> void fix;` (nested forms included).
- A container field obeys the rules of a struct field: no `void` field, no
  duplicate name, no async task held by value, and **`Pool`, `Slab`, `Ring` and
  `Arena` cannot be a field** ("cannot be container fields") — an allocator is
  storage with an identity, always a global. Declare it as a global and keep a
  `Handle(T)` (a `u64`: index + generation) or an index in the container.
- Instances cached — same `Stack(u32)` reuses cached stamp.
- NOT generics — no type constraints, no SFINAE.
- Type ARGUMENT must be a plain named type (primitive or struct/enum/union).
  Composite args — `Box(?u32)`, `Box(*u32)`, `Pair(Handle(Item))`, `Box([*]u8)`
  — are a clean compile error with a wrapper-struct hint: wrap the
  composite in a named struct and instantiate with that. NESTED containers
  work — `Stack(Stack(u32))` resolves inner-first to `Stack_Stack_u32`.
  `void` and `opaque` are not value types and are refused (BUG-1218).
- Two imported modules may not each declare a container of the same NAME
  (the stamp is program-wide, so the second module would get the first's
  layout) — see docs/limitations.md.
- SELF-REFERENCE through a pointer is supported — this is the canonical
  linked list / tree node:
```zer
container LNode(T) { T val; ?*LNode(T) next; }

LNode(u32) a; LNode(u32) b;

u32 main() {
    a.val = 10; b.val = 20; a.next = &b;
    return 0;
}
```
  `*LNode(T)`, `?*LNode(T)` and `[*]LNode(T)` self-fields are all fine.
- BY-VALUE self-reference is a compile error — it would be an infinite-size
  struct. Use a pointer field instead:
```zer
container BNode(T) { T val; BNode(T) child; }   // COMPILE ERROR
container BNode(T) { T val; ?*BNode(T) child; } // OK
```
- A by-value CYCLE through several containers is the same error, at any cycle
  length. Only the direct case used to be caught, and the two-container form
  crashed the compiler (BUG-864):
<!-- audit: expect-error: closes a containment cycle -->
```zer
container A(T) { B(T) x; }    // COMPILE ERROR — closes a containment cycle
container B(T) { A(T) y; }
A(u32) a;                     // (reported when the container is stamped)
```
  Make any one link a pointer and the cycle is finite and legal:
```zer
container A(T) { ?*B(T) x; }
container B(T) { ?*A(T) y; }
```

---

### --stack-limit N

**DESCRIPTION**
Compile error when estimated stack usage exceeds N bytes. Checks per-function frame size and entry-point call chain depth.

**SYNTAX**
```
zerc main.zer --run --stack-limit 2048
```

**NOTES**
- Recursive functions get a warning (their depth cannot be computed).
- A call through a function pointer whose target the compiler cannot pin down is
  an ERROR under `--stack-limit`, because the budget cannot be verified — this
  includes a call through a struct FIELD (`o.f(1)`) or array ELEMENT (`tbl[i](x)`),
  a local funcptr, and a GLOBAL funcptr that any function reassigns. An `interrupt`
  handler is an entry point like `main`, and gets the same error.
- Every function that nothing in the program calls is an entry point too (a
  vector-table `Reset_Handler`, a callback): its whole call chain must fit N.
- Frames are sized for the TARGET: a pointer local is 8 bytes by default on a
  64-bit host and 4 with `--target-bits 32`.
- Every stack diagnostic names the function's own source line
  (`main.zer:5: error: function 'big' local stack 200 bytes exceeds --stack-limit 64`).
- Imported modules count: an imported callee's frame is part of main's chain.

<!-- audit: expect-error: function 'big' local stack 200 bytes exceeds --stack-limit 64 -->
```zer
// zerc-flags: --stack-limit 64
u32 big() { u8[200] b; b[0] = 1; return b[0]; }    // ERROR — a 200-byte frame
u32 main() { return big() - 1; }
```

<!-- audit: expect-error: call chain contains function pointer call with unknown target -->
```zer
// zerc-flags: --stack-limit 4096
u32 small(u32 n) { return n + 1; }
struct Ops { *(u32) -> u32 f; }
u32 callit(Ops o) { return o.f(1); }       // ERROR — a funcptr FIELD: target unknown
u32 main() {
    Ops o = { .f = small };
    return callit(o) - 2;
}
```

---

## C INTEROP

### keep parameters (INFERRED — no annotation needed)

**DESCRIPTION**
`keep` marks a pointer parameter whose pointee the function retains beyond the
call (stores into a global/static, into another pointer-param's field, or
returns through a sink). Callers of a keep param may pass only static/global
(long-lived) pointers, never `&local`/arena/local-slice — otherwise the stored
pointer would dangle when the caller's frame dies.

**`keep` is now INFERRED — you never have to write it.** The compiler detects
the retention from the function body and infers keep automatically, including
*transitively* (a param forwarded to another function's keep param becomes keep
too). The `keep` keyword is still **accepted** as an optional explicit marker
(e.g. to document an API contract before the storing line exists), but it is
never *required*.

**SYNTAX**
```zer
struct Handler { u32 id; }
?*Handler global_handler;

void register_callback(*Handler h) {   // no `keep` needed — inferred from the store
    global_handler = h;                 // retention detected → h inferred keep
}
```

**EXAMPLE**
<!-- audit: expect-error: cannot satisfy 'keep' parameter -->
```zer
struct Handler { u32 id; }
?*Handler stored;
Handler global_handler;
void register_callback(*Handler h) { stored = h; }   // h inferred keep

void demo() {
    Handler local_handler;
    register_callback(&local_handler);   // COMPILE ERROR — local can't satisfy (inferred) keep
    register_callback(&global_handler);  // OK — global persists
}
```

**NOTES**
- Inference covers: direct store to global/static, store through a pointer-param
  field, store of an alias, a call-result launder (`g = idfn(p)`), and a
  by-value STRUCT/UNION param whose pointer fields are persisted. Also a store
  through a destination computed by a call (`*slot() = p`, `hp().p = p`) or
  reached through a slice / cast of a global, a `Ring.push` of a value carrying the
  param (a Ring is global storage), and an `Arena.over(p)` stored in a global — an
  Arena carries a pointer to its backing store.
- **Transitive (closes BH-15):** `void outer(*T p) { inner(p); }` where
  `inner`'s param is (inferred or explicit) keep → `outer`'s `p` is inferred
  keep, so `outer(&local)` is rejected. This is sound across forward references
  and modules (a dedicated post-body pass resolves keep before enforcing).
- **Struct fields:** storing a keep-derived borrow into a struct field no longer
  requires a `keep` field — the borrow is provably static, so it is always safe.
- **Function pointers:** a funcptr CALL worst-cases every REFERENCE-CARRYING
  parameter as keep, because the target is invisible and could retain what it is
  handed. "Reference-carrying" is the recursive property, not a spelling: `*T`,
  `*opaque`, `?*T`, an array of those, and a **by-value struct or union with a
  pointer field** all count. This applies both to passing `&local` *directly* to
  such a parameter AND to *forwarding* a parameter to a funcptr
  (`void fwd(*T p, *(*T) cb){ cb(p); }` infers `p` keep), so a stack pointer
  cannot reach a retaining callback through a funcptr indirection.
  Consequence: a read-only callback must be given a long-lived (global/static)
  context, not a stack-local one — the same rule that already applies to a direct
  funcptr call.
- **The one exemption, stated plainly:** a parameter whose own reference IS a
  SLICE (`[*]T`, or `?[*]T`) is NOT worst-cased, so passing a local array to a
  `[*]T` callback still compiles. That is a deliberate ergonomic carve-out for
  the read-only-view idiom and it is **not** sound: a target that stores the
  slice in a global leaves it dangling. If a `[*]T` callback may retain its
  argument, give it a global buffer. Tracked in `docs/limitations.md`.

---

### @cstr

**DESCRIPTION**
Convert a `[*]u8` slice to a NUL-terminated C string in a buffer.

**EXAMPLE**
```zer
?*opaque c_fopen(const *u8 path, const *u8 mode);   // C's fopen / fclose,
void c_fclose(*opaque f);                            // declared for ZER

u8[64] buf;
const [*]u8 name = "hello";

void open_file() {
    *opaque f = c_fopen(@cstr(buf, name), "rb") orelse return;
    c_fclose(f);
}
```

**SEE ALSO**
cinclude

---

### Type Mapping (ZER <-> C)

| ZER | C | Notes |
|-----|---|-------|
| `u8, u16, u32, u64` | `uint8_t, uint16_t, uint32_t, uint64_t` | Identical |
| `i8, i16, i32, i64` | `int8_t, int16_t, int32_t, int64_t` | Identical |
| `*T` | `T*` | Non-null on both sides |
| `?*T` | `T*` (nullable) | ZER forces unwrap |
| `*opaque` | `void*` | Provenance tracked |
| `[*]u8` | `struct { uint8_t *ptr; size_t len; }` | Fat pointer |
| `bool` | `uint8_t` | NOT integer in ZER |
| `Handle(T)` | `uint64_t` | index + generation |

---

## OPERATORS

### Arithmetic
`+  -  *  /  %` — All integer overflow wraps (never UB). Two exceptions TRAP at run
time rather than wrap: a zero divisor the compiler could not rule out (a divisor it
cannot prove nonzero is a compile error first), and a signed `MIN / -1` or `MIN % -1`
(the quotient does not fit; C leaves both undefined, so the remainder traps too even
though its value would be 0).

### Bitwise
`&  |  ^  ~  <<  >>` — Shift by >= width OR < 0 returns 0 (defined).
This covers negative shift counts too: a signed count that is negative
(e.g. `i32 n = -1; x << n`) returns 0 rather than falling into C
undefined behavior.

**The width is the RESULT type's, and a shift does not promote.** The result of
`a << n` has the common type of `a` and `n` (a literal count takes `a`'s type),
exactly like `+`; there is no C-style promotion to `int`. The left operand is
converted to that type FIRST, and "width" is that type's ZER width, not its C
carrier (`i5 x = -16; x >> 5` is 0 although an `i5` is stored in 8 bits). So
`u8 a = 200; u32 x = a << 4;` is a u8 shift — 3200 wraps to 128 — and `a << 8`
is 0, where C would give 3200 and 51200. Widen first when you want the wide
result: `u32 x = (u32)a << 4;` is 3200. A count of a WIDER type widens the shift
the same way: with `u8 b = 255; u32 n = 8;`, `b << n` is a u32 shift (65280), and
with `u32 c; u64 m;`, `c << m` is a u64 shift — `0xFFFFFFFF << (u64)4` is
`0xFFFFFFFF0` (BUG-1577: the emitted C used to shift in 32 bits while the
compiler's own constant folding used 64). The same rule folds at file scope: a global
`const u32 S = B << 4;` with `const u8 B = 200;` is 128, and a constant count at
or beyond the width (`const u32 Z = 1 << 200;`) folds to 0.

```zer
const u8 B = 200;
const u32 S = B << 4;           // 128 — a u8 shift, wrapped
const u32 Z = 1 << 200;         // 0 — over-width, folded at file scope
u32 main() {
    u8 a = 200;
    u32 x = a << 4;             // 128
    u32 y = (u32)a << 4;        // 3200 — widened first
    u32 n = 40;
    u32 z = 1 << n;             // 0 — count >= 32 at run time
    if (x != 128 || y != 3200 || z != 0 || S != 128 || Z != 0) { return 1; }
    return 0;
}
```

### Comparison
`==  !=  <  >  <=  >=` — Returns bool.

Not defined on AGGREGATES: struct, union, slice and array operands are rejected
for all six operators (compare the fields you care about individually). A value
OPTIONAL is rejected too — see `?T` above; only `opt == null` is allowed.

### Logical
`&&  ||  !` — Short-circuit evaluation.

The RIGHT operand of `&&` / `||` runs only when the left permits it, and the
bounds checker knows that: in `if (i < 4 && a[i] > 0)` — the canonical guarded
access — `a[i]` is PROVEN in range (no runtime check), because the right operand
of `&&` is checked under "the left is true" and that of `||` under "the left is
false". The same facts narrow the BODY of an `if`, `while` or `for` (BUG-1566):
`if (i < n && i < 4) { a[i] }`, `while (k < len && k < 8) { buf[k] = 0; k += 1; }`,
`if (!(i >= 4)) { a[i] }`, and the guard `if (i >= 4 || j >= 4) { return; }`
proves both `a[i]` and `a[j]` after it. Facts are taken only from a condition with
no side effect (no call, no assignment): in `if (i < 4 && (i = 9) > 0)` the left
fact is stale by the time the body runs. Putting the access on the LEFT
(`a[i] > 0 && i < 4`) runs it unconditionally and is still a hard error when the
index is provably out of range.

`!` also accepts an INTEGER operand: `!x` is `x == 0` and yields a `bool`. `&&` and
`||` do not — their operands must be `bool`.

```zer
u32[8] buf;
u32 fill(u32 len) {
    u32 k = 0;
    while (k < len && k < 8) { buf[k] = 1; k += 1; }   // proven: no runtime check
    if (k >= 8 || len == 0) { return 0; }
    return buf[k - 1] + buf[k];                        // k - 1 is not proven: checked
}
u32 main() {
    u32 n = 0;
    if (!n) { n = fill(3); }     // `!` on an integer: n == 0
    return n - 1;                 // fill(3) = buf[2] + buf[3] = 1 + 0
}
```

### Assignment
`=  +=  -=  *=  /=  %=  &=  |=  ^=  <<=  >>=`

An assignment is an expression whose value is the stored value, as in C, and the
target is evaluated once:
```zer
u32 main() {
    u32 x = 0;
    u32 y = (x += 1) + 2;          // x = 1, y = 3
    if ((x += 1) > 3) { return 1; } // x = 2
    u32 z = (x = 7) + 1;           // x = 7, z = 8
    return y + z - 11;             // 0
}
```
`x /= 0` and `x %= 0` with a divisor that folds to zero are compile errors, exactly
like `x / 0`; a divisor the compiler cannot prove nonzero is one too (see "SAFETY GUARANTEES").

The TARGET must be a place: a variable, a field, an element, a bit-slice, or `*p`.
A value — a cast `(u32)x`, an intrinsic result `@truncate(u32, x)`, `~x`, `x + 1`, a
call returning a value — is a compile error ("not an lvalue"), never a write that is
silently discarded. A field or element reached THROUGH a pointer, slice or Handle is a
place whatever produced the pointer (`get().v = 1` when `get` returns `*T`).
An enum variant `E.a` is a constant, not a place.

### Address-of

`&x` takes the address of a PLACE — the same places an assignment can write, minus
the bit-slice (`x[7..4]` has no address). The address of a VALUE is a compile error
("cannot take the address of this expression"): a literal, `&"text"` (a string
literal is a value — bind it to a `const [*]u8` and point at that), an arithmetic
result, a cast, an intrinsic result, `&(&x)`, a view `&a[0..2]`, a call result
(`&f()`, `&f().v` when `f` returns a struct by value), an enum variant.

The pointer carries the qualifiers of the storage it names: `&` of anything reached
through a `const` (or `volatile`) pointer or slice — a field, an element, `*p` itself —
is a `const *T` (`volatile *T`), and so is a `|*v|` capture of an optional or a union
reached that way.

```zer
struct P { u32 x; u32[2] w; }
u32 X = 5;
P gp;
u32 rd(*u32 p) { return *p; }
u32 main() {
    gp.w[1] = 9;
    *P pp = &gp;
    if (rd(&X) != 5) { return 1; }          // a variable
    if (rd(&gp.w[1]) != 9) { return 2; }    // an element of a field
    if (rd(&pp.w[1]) != 9) { return 3; }    // through a pointer
    return 0;
}
```

<!-- audit: expect-error: cannot take the address of this expression -->
```zer
*const [*]u8 name() { return &"hello"; }   // COMPILE ERROR — a literal is a value
```

`&arr` of a whole array is a pointer to the array; it can be handed on as `*opaque`,
compared, or turned into an address (`@ptrtoint(&arr)`), but not declared as a
variable — `*u32[4] p` is refused in favour of a slice.

### Precedence

Binary operators bind in the SAME order as C, loosest first. `orelse` sits
just above assignment — below `||` — so its right-hand side takes a whole
arithmetic expression.

| level (loosest → tightest) | operators | associativity |
|---|---|---|
| 1 | `=  +=  -=  *=  /=  %=  &=  \|=  ^=  <<=  >>=` | right |
| 2 | `orelse` | left |
| 3 | `\|\|` | left |
| 4 | `&&` | left |
| 5 | `\|` | left |
| 6 | `^` | left |
| 7 | `&` | left |
| 8 | `==  !=` | left |
| 9 | `<  >  <=  >=` | left |
| 10 | `<<  >>` | left |
| 11 | `+  -` | left |
| 12 | `*  /  %` | left |
| 13 | unary `-  !  ~  *  &`, casts `(T)x` | prefix |
| 14 | `.field  f()  a[i]  a[i..j]` | postfix |

C's classic trap is still there syntactically — `&`, `|`, `^` bind LOOSER than
`==` — but it cannot silently miscompile: `x & 1 == 0` parses as
`x & (1 == 0)`, and a `u32 & bool` is a compile error ("bitwise operators
require integers"). Parenthesise: `(x & 1) == 0`.

There is **no conditional operator** `c ? a : b`. Use `if`/`else`, a `switch`,
or `opt orelse fallback` for the optional case.

```zer
?u32 none() { return null; }

u32 main() {
    u32 a = none() orelse 2 + 3;          // orelse is looser than +: 5
    if (a != 5) { return 1; }
    u32 x = 6;
    if ((x & 1) == 0) { } else { return 2; }   // parenthesise the mask
    u32 s = 1 << 2 + 1;                   // + binds tighter than <<: 1 << 3
    if (s != 8) { return 3; }
    u32 m = 0xF0 | 0x0F ^ 0xFF & 0x3C;    // & then ^ then |
    if (m != (0xF0 | (0x0F ^ (0xFF & 0x3C)))) { return 4; }
    bool t = 1 + 2 * 3 == 7 && 4 > 3 || false;
    if (!t) { return 5; }
    u32 v = 0;
    if (a > 4) { v = 1; } else { v = 2; }     // no `a > 4 ? 1 : 2`
    return v - 1;
}
```

<!-- audit: expect-error: bitwise operators require integers -->
```zer
u32 main() { u32 x = 6; if (x & 1 == 0) { return 1; } return 0; }
```

<!-- audit: expect-error: expected ';' -->
```zer
u32 main() { u32 a = 3; u32 b = a > 2 ? 1 : 0; return b; }
```

---

### Evaluation Order

Operands are evaluated LEFT TO RIGHT, and every side effect happens exactly once — for
binary operators, comparisons, call arguments, struct-literal fields and array indices,
intrinsic arguments (`@saturate(u8, x + bump(&x))`), slice bounds (`a[0 .. x + bump(&x)]`),
bit-slice positions and the value of a Ring `push`, whether an operand is a local, a
global or a field. An assignment evaluates its TARGET
(including every index in it, and the bit positions of a bit-slice target such as
`a[i][hi..lo] = v`) before its value — also when the value is an `orelse`
expression and when the assignment is a `for` step — and yields the stored value.
A PLACE is evaluated from its root outward: in `m[f()][g()]`, `pick().a[k].b` or
`mk().v[k]`, the object (`m`, `pick()`, `mk()`) comes first, then each index in the
order written — for a read and for a write alike. The object a `shared struct` access
locks is evaluated exactly once: `pick().v += 1` calls `pick()` once, and the lock it
takes is the lock of the object it writes. A VOLATILE read counts as a side effect for
all of this: in `g[hv % 8] <<= 1`, `sl[hv % 2].v += 1` or `@ctz(hv)` the volatile is read
once, however many times the emitted code names the place.
A COMPOUND assignment `t op= v` evaluates `v` first and then reads `t`: with a
`setg()` that sets `g = 10` and returns 1, `g += setg()` is 11 while the written-out
`g = g + setg()` reads `g` first and is 2. Write the long form when the right side
changes the target.

```zer
u32 bump(*u32 p) { *p += 10; return 1; }
u32 pair(u32 a, u32 b) { return a * 100 + b; }
u32 main() {
    u32 x = 5;
    if (x + bump(&x) != 6) { return 1; }        // x is read (5) before the call
    u32 y = 5;
    if (pair(y, bump(&y)) != 501) { return 2; } // argument 1 before argument 2
    u32[4] a;
    u32 i = 0;
    a[i] = bump(&i);                            // the target a[0] is fixed first
    if (a[0] != 1 || i != 10) { return 3; }
    u32 z = 0;
    a[1] = (z = 2) * 3;                         // an assignment is a value
    if (z != 2 || a[1] != 6) { return 4; }
    return 0;
}
```

### Bit Extraction
```zer
u32 main() {
    u32 reg = 0x300;
    u32 field = reg[9..8];     // Extract bits 9:8   → 3
    reg[7..4] = 0x0F;          // Set bits 7:4       → 0x3F0
    reg[7..0] += 3;            // Compound assign — read-modify-write of the field → 0x3F3
    if (field != 3 || reg != 0x3F3) { return 1; }
    return 0;
}
```
Every compound operator works on a bit-slice target (`+= -= *= /= %= &= |= ^=
<<= >>=`): the current field value is read, the operation applied, the result
written back into those bits. This is the register read-modify-write idiom.

Positions may be runtime values (`reg[hi..lo]`). If a runtime position is at or
beyond the width of the target, the write is a **defined no-op** — the target is
unchanged — matching ZER's rule that a shift of at least the type width is `0`
rather than undefined. A position known at compile time to be out of range is a
compile error instead.

The rest of the contract (BUG-1196/1198):
- A runtime `hi < lo` is also a **no-op** on a write, and reads `0`.
- A READ whose field starts at or past the width reads `0`, for any runtime
  position (a position is never narrowed to a signed `int`).
- The target is read ONCE (a volatile register is not read twice), and the new
  bits are masked to the target's own width — a write into a `u12` never leaves a
  value outside `u12`. Writing the top bit of an `iN` makes the value negative.
- In a compound operator, a shift of 64 or more gives `0`, and `/=` / `%=` by
  zero TRAPS — the same rules as the plain operators.
- A `packed` struct field works as a bit-slice target (no misaligned pointer is
  formed); a packed target whose PATH has a side effect (`ps[f()].w[3..0] = 1`)
  is refused — hoist the index into a local.
- Refused: a bit-slice of an ENUM (`e[2..1] = x` could write a value that is no
  variant — use `@bitcast` / `@try_enum`), and a bit-slice of a type wider than
  64 bits (`u128`) — the field arithmetic is 64-bit.

### NOT in ZER
- `++  --` — Use += 1, -= 1
- `,` — Comma operator
- Pointer arithmetic (`p + 1`) — index instead (`p[1]` on a `[*]T`)
- Implicit narrowing or sign conversion — `(T)x` / `@truncate` / `@saturate` are
  the explicit routes (C-style casts ARE supported — see "Casts")
- `(*U)p` between two different pointer types — `@pun(*U, p)` is the audit-visible form

- No conditional operator `c ? a : b` (use `if`/`else`, `switch`, or `orelse`)
- No array literals `{1, 2, 3}` (see T[N] — "Initialising an array")
- No nested functions or closures (function pointer + `*opaque` context)
- No adjacent string-literal concatenation (`"ab" "cd"` is a syntax error)
- No nested block comments
- No leading-dot float literals (`.5` — write `0.5`)

(`goto` IS in ZER — see "goto + labels" above.)

---

## SAFETY RULES YOU WILL HIT

Rules that reject code most people expect to compile. Each is here because the
alternative is a wrong answer at run time rather than a message at compile time.

### Auto-zero happens every time a declaration RUNS

`u32 acc;` is zero each time control reaches it — inside a loop body that is
every iteration, and after a backward `goto` it is again (BUG-1221; before, a
loop-body declaration without an initializer kept the previous iteration's
value). A pointer or `?*T` declared that way starts every iteration as null.

### Bounds: four verdicts, not two

An index gets one of four verdicts:

| Verdict | When | Result |
|---|---|---|
| PROVEN SAFE | the whole range is inside the bound | no check emitted — zero overhead |
| PROVABLY OUT OF BOUNDS | no value in the range can be valid | **compile error** |
| LOOP RUNS PAST THE END | the index is the counter of a counted loop that *will* take a value past the bound (a fixed array, or an MMIO pointer's declared window — BUG-1202) | **compile error** |
| UNKNOWN | the range straddles the bound, or is unknown | auto-guard inserted (early return) |

An index the compiler can prove is *always* wrong is an error, not a runtime
check — including when it is reached through a variable, and including a range
that is entirely negative.

<!-- audit: skip -->
```zer
u32 past_end() {
    u32[4] arr;
    u32 i = 10;
    return arr[i];      // ERROR — proven range [10,10], always out of bounds
}

u32 negative() {
    u32[4] arr;
    i32 i = -1;
    return arr[i];      // ERROR — proven range [-1,-1], no valid index exists
}
```

An **empty** range is not an error. A range whose max is below its min (a
zero-trip loop, or a contradictory guard) says the access is unreachable, so it
is never a compile error — the index gets the ordinary "not proven in range"
warning and an auto-guard, which never fires:

```zer
u32 main() {
    u32[4] arr;
    for (u32 i = 0; i < 0; i += 1) { arr[i] = 9; }   // warning only — the body never runs
    return arr[0];
}
```

The third verdict is the off-by-N loop bound. A *range* only says which values a
variable MAY hold, which is why a straddling range alone is not an error. But the
counter of a `for` whose init, bound and step are constants, with a body that
cannot skip an iteration or change the counter, provably TAKES every value of its
sequence — so if one of them indexes past the end, the loop provably performs an
out-of-bounds access:

<!-- audit: expect-error: the loop provably performs an out-of-bounds access -->
```zer
u32 main() {
    u32[4] arr;
    for (u32 i = 0; i < 8; i += 1) { arr[i] = i; }   // ERROR — counter runs 0..7
    return 0;
}
```

<!-- audit: skip -->
```zer
u32[4] arr;
for (u32 i = 0; i <= 4; i += 1) { arr[i] = i; }  // ERROR — off by one
for (u32 i = 0; i < 4; i += 1) { arr[i] = i; }   // OK — and no check is emitted
```

`while` and `do-while` get the same treatment when the counter is bumped by a
constant in the LAST statement of the body — that position is what makes the
values at the access `lo, lo+step, ...`; with the increment first they are
`lo+step, ...` instead, so no certainty is claimed there.

Break any premise and it falls back to the auto-guard: a `break`/`return`/`goto`
or an `orelse` in the body, an assignment to the counter, a nested loop, a
non-constant bound, or an access nested inside an `if` (the offending values may
never reach it). When the range is KNOWN and straddles the end but no certainty
holds, the warning says so and says what the guard does at runtime.

Proven-safe really does mean no code: `u32 i = 2; arr[i]` emits a bare `arr[i]`. An
unprovable index emits `if ((size_t)(i) >= 4u) { return 0; }` in front of the access.

**Every position a loop evaluates is checked under the value the counter holds
THERE**, not the value it had before the loop. That means the body, the
condition, and the STEP — all three run once per iteration under the
loop-carried value:

```zer
u32 main() {
    u32[4] a;
    a[0] = 1; a[1] = 1; a[2] = 1; a[3] = 1;

    // the index in the STEP is checked against k in [0,7], not k in [0,0]:
    // warns, auto-guard inserted, so the loop returns early at k == 4
    for (u32 k = 0; k < 8; k += a[k] + 1) { }

    // the loop's own bound proves this one, so nothing is emitted:
    for (u32 j = 0; j < 4; j += a[j]) { }

    return 0;
}
```

  The init is the exception, and only because it genuinely runs once before the
  loop exists, so the pre-loop range is the right one there.

**The LOWER bound of a counter is trusted only while the counter is monotone.**
`for (i32 i = 2; i < 4; ...)` proves `i >= 2` only if the step is the counter's
sole writer and is a non-negative constant increment (`i += C`, `i = i + C`,
`i = C + i`). A body that writes the counter, or a decrementing step, drops the
lower bound to "unknown" and the index is guarded (BUG-1034 — before this the
range stayed `[2,3]` while `i` went negative, and the store landed BELOW the
array). An UNSIGNED counter is unaffected: its minimum is 0 by type. The upper
bound never depends on this — the condition is re-tested before every body entry.

```zer
u32 main() {
    u32[4] a;
    u32 n = 0;
    // a SIGNED counter the body LOWERS: i = 2, then -2, -6 ... — [2,3] is not
    // true any more, so a[i] is guarded (warning + auto-guard, returns early)
    for (i32 i = 2; i < 4; i += 1) { a[i] = 1; i -= 5; n += 1; if (n > 3) { break; } }
    // only a non-negative constant step writes the counter: proven, no code
    for (i32 j = 0; j < 4; j = j + 1) { a[j] = 2; }
    return 0;
}
```

**A `return` in an `orelse { ... }` block counts wherever the block sits** —
in a statement, or in a CONDITION (`if`, `while`, the `switch` subject, the for
init/cond/step, an `await` condition, a `spawn` argument). The callee's
return-range summary unions it in, so `arr[pick(k)]` keeps its check when
`pick` can return 9 from inside `if ((mb(x) orelse { return 9; }) > 0)`
(BUG-1035 — the condition positions were skipped and the index was emitted
with no check at all).

### A negative literal in an unsigned destination

`u32 x = -1;` is a compile error — ZER has no implicit sign conversion — and the
rule looks at the whole constant expression, not just a lone literal.

There is a second, less obvious half. Bare integer literals are `u32`, so `/`,
`%` and `>>` on a negated operand compute a DIFFERENT value than the same
expression read as signed arithmetic:

<!-- audit: expect-error: reads differently signed and unsigned -->
```zer
u32 main() {
    u32 x = -4 / -2;      // ERROR — signed this is 2, unsigned it is 0
    return x;
}
```

  Signed, `-4 / -2` is 2. Unsigned, it is `0xFFFFFFFC / 0xFFFFFFFE`, which is 0.
  ZER will not pick one silently. Write the signed reading with a signed type
  (`i32 y = -4; i32 z = -2; u32 x = (u32)(y / z);`), or `@bitcast(u32, ...)` for
  the unsigned bit pattern.

  Only those three operators are affected — they are the only ones whose result
  depends on the signedness of the operands. `+ - * & | ^ <<` produce the same
  bits either way and are untouched:

<!-- audit: skip -->
```zer
u32 a = -4 * -2;      // 8 — fine, one unambiguous answer
u32 b = -4 ^ -2;      // 2 — fine
u32 c = -4 + -2;      // ERROR — folds to -6, a negative constant
```

---

### A plain access races a SCOPED thread too, not just a fire-and-forget one

Once a global is touched with `@atomic_*` anywhere it is an ATOMIC CELL, and every other
access to it in a concurrent context must be atomic as well. "Touched" includes through a
pointer: `*u32 p = &g; @atomic_add(p, 1);`, and a helper `void add1(*u32 p) {
@atomic_add(p, 1); }` called with `&g`, both make `g` a cell. Handing `&g` to such a helper is
itself fine (it is an atomic use), unless the helper also uses that parameter non-atomically. The concurrent context of a
scoped spawn is the window between the `spawn` and its `join` — not nothing:

<!-- audit: expect-error: plain access to 'g_ctr' in a concurrent context -->
```zer
u32 g_ctr;
void worker() { u32 v = @atomic_add(&g_ctr, 1); }

u32 main() {
    g_ctr = 0;                         // OK — before the spawn, one thread
    ThreadHandle t = spawn worker();
    g_ctr = 5;                         // ERROR — races the running worker
    t.join();
    g_ctr = g_ctr + 1;                 // OK — after the join, one thread again
    return 0;
}
```

A `defer` body is judged by when it RUNS, not where it is written: it runs at the end
of its scope, so after any fire-and-forget `spawn` anywhere in the function (or in a
function it calls). A plain access to the cell inside it is in the concurrent context
even when the `defer` line comes first:

<!-- audit: expect-error: plain access to 'g_n' in a concurrent context -->
```zer
u32 g_n;
void worker() { u32 v = @atomic_add(&g_n, 1); }

u32 main() {
    defer { g_n += 1; }                // ERROR — runs after the spawn below
    spawn worker();
    return 0;
}
```

With two scoped threads live, one `join` does not close the window — the other thread is
still running.

A fire-and-forget spawn opens the window for the rest of the function, and it does not
have to be written there (BUG-1589): a call to a function that spawns one (directly or in
any callee) opens it after the call, a loop whose body spawns one is concurrent from its
first statement (the next iteration runs after the spawn), and a label is concurrent if a
spawn anywhere in the function can reach it through a backward `goto`. A helper that
spawns and JOINS before returning opens nothing. Bit-slice writes count as plain
accesses (`g[3..0] = 1` rewrites the whole word, BUG-1588).

The single-word `volatile` flag a thread may STORE without atomics (the flag idiom) has
the matching rule on the spawner's side (BUG-1591): inside the window, the spawner may
store or read it, but not READ-MODIFY-WRITE it (`vg |= 2`, `vg += 1`, `vg[3..0] = 1`) —
the write-back can erase the thread's store. Use `@atomic_*` on it, or join first.

### An out-of-bounds access inside `@critical` TRAPS

The auto-guard normally returns early. Inside `@critical` an early `return` would
leak the interrupt-disable, so there the guard **traps** instead (`SIGTRAP`, message
`out-of-bounds access inside a held lock, @critical block, @once body, semaphore hold
or defer cleanup — cannot return without leaking it`), aborting before both the access
and the leak. The same holds inside a `@once` body (returning would skip the
completion signal the other threads wait on) and between a `@sem_acquire` and its
`@sem_release` in the same function (the permit would never come back).

<!-- audit: expect-trap: cannot return without leaking it -->
```zer
volatile u32 g_idx = 9;
u32 out;
u32 main() {
    u8[4] a;
    u32 i = g_idx;
    @critical { out = a[i]; }     // unprovable index inside @critical -> TRAPS at run time
    return 0;
}
```

A `shared struct` statement does NOT trap: its lock is taken per statement, so the
guard is placed BEFORE the lock and returns early as usual, with no lock held.
Either way, an explicit check removes the guard entirely:

```zer
shared struct S { u32 v; }
S g;
volatile u32 g_idx = 9;

u32 main() {
    u8[4] a;
    u32 i = g_idx;
    if (i >= 4) { return 0; }   // explicit check — no guard is emitted at all
    g.v = a[i];
    return 0;
}
```

### A pointer into a `packed` field may not be dereferenced

`&packed.field` is not naturally aligned. Dereferencing it is a hard fault on ARMv7-M and
RISC-V, a silent split access on Cortex-M0+, and merely slow on x86 — so a hosted test
will never show you the problem. FORMING the pointer is allowed; USING it is not, and the
fact travels through an alias:

<!-- audit: skip -->
```zer
packed struct P { u8 a; u32 b; }
P g;

void poke(*u32 p) { *p = 7; }

u32 packed_misuse() {
    *u32 q = &g.b;      // forming it is fine
    *q = 7;             // ERROR — dereferencing a pointer into a PACKED struct field
    poke(&g.b);         // ERROR — argument 1 points into a PACKED struct field
    return 0;
}
```

Read and write the field directly (`g.b = 7;`) — that path knows the layout and emits a
correct unaligned access.

The same holds for every spelling of "use the misaligned address":
- a FIELD access through such a pointer is a dereference too — `*In q = &gp.inner;
  q.x` is rejected ("it points into a PACKED struct field");
- a `switch` on a UNION that is a field of a packed struct is rejected (the switch
  works through the union's address);
- a mutable capture `if (gp.opt) |*v|` of an optional packed field is rejected;
- a SLICE view of a packed array field whose elements need alignment
  (`[*]u32 s = gp.w;`) is rejected — a `u8` array field is fine.

Copy to an aligned local instead:

```zer
struct In { u32 x; u32 y; }
union U { u8 b; In s; }
packed struct P { u8 a; In inner; U u; }
P gp;

u32 main() {
    gp.inner.x = 5;             // direct field access: the layout-aware path
    In copy = gp.inner;         // or copy to an aligned local
    U uc = gp.u;                // a union field: copy it, then switch on the copy
    u32 r = 0;
    switch (uc) {
        .b => |v| { r = v; }
        .s => |s| { r = s.x; }
    }
    return copy.x + r - 5;
}
```

### The dereference identity rule

Reading a value out of a pointer dereference makes a COPY. For a scalar or a plain struct
that is what you want. For three kinds of value it destroys the identity the compiler
tracks, so BINDING the result is a compile error:

<!-- audit: skip -->
```zer
struct Node { u32 v; }
move struct Tok { u32 k; }
Pool(Node, 4) pl;

u32 bad_alias() {
    Node n; *Node p = &n; **Node pp = &p;
    *Node k = *pp;              // ERROR — pointer ALIAS: which allocation is k?
    return k.v;
}

u32 bad_handle() {
    Handle(Node) h = pl.alloc() orelse return;
    *Handle(Node) hp = &h;
    Handle(Node) g = *hp;       // ERROR — Handle: which pool slot does g own?
    pl.free(g);
    return 0;
}

u32 bad_move() {
    Tok t; t.k = 1; *Tok tp = &t;
    Tok b = *tp;                // ERROR — move struct: b is a second owner
    return b.k;
}
```

All three report `cannot bind a value obtained by dereferencing a pointer to a pointer`. Recovering the
identity would need points-to analysis over the dereferenced pointer, which ZER
deliberately does not have — whole-program analysis is outside the architecture — so the
rule is "cannot prove, therefore reject".

Copies with no identity to lose are fine:

```zer
struct S { u32 v; }

u32 main() {
    u32 x = 5;
    *u32 p = &x;
    u32 v = *p;             // OK — a scalar copy has no identity

    S s; s.v = 3;
    *S sp = &s;
    S c = *sp;              // OK — a plain struct VALUE copy

    if (v != 5) { return 1; }
    if (c.v != 3) { return 2; }
    return 0;
}
```

The fix is always to bind the POINTER the compiler can follow (`*Node k = p;`) or to take
the `Handle` by value rather than a pointer to it.

---

## SAFETY GUARANTEES

| Bug Class | How ZER Prevents It |
|-----------|-------------------|
| Buffer overflow | Bounds check on every array/[*]T access. Proven-safe indices skip check. |
| Use-after-free | Handle generation counter + zercheck compile-time analysis |
| Null dereference | `*T` non-null by type. `?*T` forces unwrap. |
| Double free | zercheck: compile error |
| Memory leak | zercheck: compile ERROR (an allocation neither freed nor escaped) |
| Uninitialized memory | Everything auto-zeroed |
| Integer overflow | Wraps (defined), never UB |
| Silent truncation | Must use @truncate or @saturate explicitly |
| Missing switch case | Exhaustive check for enums, bools, unions |
| Dangling pointer | Scope escape analysis on return, assign, keep, orelse — and BLOCK lifetimes: a pointer to an inner block's local cannot be stored in a variable of an outer block (`if (c) { u32 x; p = &x; }` is an error) |
| Union type confusion | Cannot mutate union variant during switch capture |
| Arena pointer escape | Arena-derived pointers cannot be stored in globals |
| Division by zero | Forced guard — compile error if divisor not proven nonzero. A float divisor is proven by `if (y == 0.0) { return; }` / `if (y != 0.0) { ... }` (BUG-1067) — float division follows the integer rule, not IEEE `inf` |
| Invalid MMIO address | mmio range declarations + alignment check + boot probe |
| ISR data race | Globals shared ISR↔main (or between two ISRs) without volatile → compile error; an RMW of one outside `@critical` → compile error |
| Thread data race | Spawn target body scanned for non-shared global access → error/warning |
| Dangling @ptrtoint | `return @ptrtoint(&local)` → compile error (direct + indirect via struct fields) |
| Stack overflow | `--stack-limit N` per-function + call chain check. Funcptr indirect calls flagged. |
| Division by zero (call) | `x / func()` where func() return range unknown → compile error |
| Wrong pointer cast | Provenance tracking through *opaque round-trips |

---

## COMPILER

### Usage

```bash
zerc source.zer                          # compile to source.exe (default — no .c visible)
zerc source.zer --run                    # compile + execute (no .c visible)
zerc source.zer --emit-c                 # emit C to source.c (kept)
zerc source.zer -o output.c              # emit C to specific file (kept)
zerc source.zer -o output                # compile to specific exe (no .c visible)
zerc source.zer --lib                    # library mode (no preamble/main)
zerc source.zer --no-strict-mmio         # allow @inttoptr without mmio ranges
zerc source.zer --target-bits 64         # set usize width
zerc source.zer --gcc arm-none-eabi-gcc  # cross-compile
zerc source.zer --target-arch=aarch64    # cross-compile to aarch64
zerc source.zer --target-arch=riscv64    # cross-compile to riscv64
zerc source.zer --target-features=avx512f         # enable AVX-512F SIMD
zerc source.zer --target-features=aes,sha,bmi1    # enable x86 CPU extensions (comma-separated)
zerc source.zer --probe-mode=hosted               # @probe with signal handler (default)
zerc source.zer --probe-mode=raw                  # @probe direct read, no fault recovery
zerc source.zer --probe-mode=disabled             # reject any @probe usage at compile time
zerc source.zer --stack-limit 2048                # error when a stack budget is exceeded (below)
zerc source.zer --emit-ir                         # print the lowered IR (per-function CFG) and exit
zerc source.zer --track-cptrs -o out.c            # keep the C-interop pointer tracking (the
                                                  # malloc/free header wrappers) in emitted C;
                                                  # always on for --run
zerc source.zer --trace                           # compiler phase trace on stderr (debugging zerc)
zerc source.zer --trace-calls                     # the same; the full compiler call graph
                                                  # needs the instrumented `make zerc-trace` build
zerc source.zer --release                         # accepted, currently a NO-OP (prints a warning)
zerc -h                                           # usage (also --help)
```

- Options may come before or after the input: `zerc --target-bits 32 source.zer` and
  `zerc source.zer --target-bits 32` are the same. The input is the one argument that
  is not an option or an option's value; a second one is an error ("more than one
  input file" — zerc takes one entry file and finds its imports from it).
- `-o path.c` (or `--emit-c`) emits C and stops; any other `-o` path — `/dev/null`
  included — builds an executable through GCC.

### Pipeline

```
source.zer → Lexer → Parser → AST → Checker → ZER-CHECK → Emitter → .c → GCC → binary
```

---

## CONCURRENCY

### shared struct — Auto-Locked Thread-Safe Data
```zer
shared struct Counter { u32 value; u32 total; }
Counter g;
u32 main() {
    g.value = 42;              // lock -> write -> unlock
    g.total = g.value + 1;     // a SEPARATE lock -> read+write -> unlock
    if (g.total != 43) { return 1; }
    return 0;
}
```
- Locking is **per statement**, not grouped: the lock is released between the two
  lines above, so a multi-statement check-then-act is NOT atomic against another
  thread. Put a read-modify-write that must be atomic in ONE statement
  (`g.value += 1;`). The per-statement model is also what makes cross-statement
  lock ordering deadlock-free (see Deadlock Detection).
- Copying a **whole shared struct by value** (`Counter c = g;`, an assignment, a
  return, or a by-value argument) is a compile error — the embedded lock would be
  cloned, so the copy would lock a different lock than the original, and the
  multi-field read is torn. Read individual fields (`u32 v = g.value;`, each
  auto-locked) or pass a pointer `*Counter`.
- `switch` over a **union field of a shared struct** is safe: the union is copied
  out under the lock, so a value capture `.v => |x| { ... }` reads a private
  snapshot. A **mutable pointer capture `|*x|` of a shared union variant** is a
  compile error (it would alias the shared bytes past the auto-lock) — copy the
  field into a local, mutate it, then assign it back as its own statement.
- A shared struct's fields may not hold a **pointer to non-shared data** (`*T`, `?*T`,
  `[*]T`, `*opaque`, also nested inside a field struct): the lock protects the field,
  not what it points at, so a copy of the pointer written through by two threads
  races. A pointer to another `shared struct` is allowed (that one locks itself),
  and so is a function pointer, and a top-level `*opaque` C-library handle (see
  "Safe C Library Interop").
- A shared struct cannot be OVERWRITTEN as a whole (`g = { .value = 5 };`), and
  neither can anything that CONTAINS one — a struct with a shared-struct field, an
  array of them, a union variant (BUG-1587): `outer = { .z = 1 };` would zero the
  embedded mutex while another thread may hold it. Assign the other fields one by one.

### shared(rw) struct — Reader-Writer Lock
```zer
shared(rw) struct Config { u32 threshold; u32 retries; }
Config cfg;

u32 main() {
    cfg.threshold = 100;       // auto write lock (exclusive)
    u32 t = cfg.threshold;     // auto read lock (multiple readers OK)
    return 0;
}
```

### spawn — Thread Creation
```zer
// Fire-and-forget (only shared ptr or value args):
spawn worker(&shared_state);    // OK — shared struct auto-locked
spawn handler(42, true);        // OK — value args copied

// Scoped spawn (allows *T — thread joined before scope exit):
ThreadHandle th = spawn compute(&local_data);
th.join();                      // MUST join — compile error if not
```

**SCOPED-BORROW RULES** — a local lent to a scoped spawn via `&x` is exclusively
borrowed by that thread until `.join()`:
- Reading or writing `x` before the join → compile error (data race)
- Passing `&x` to any call before the join → compile error (the callee could
  write through it while the thread holds it). Passing `x` **by value** is fine.
- Lending the same local to a **second** live scoped spawn → compile error. Join
  the first thread, then spawn the second.
- `&threadlocal` to a scoped spawn → compile error. Each thread has its own copy,
  so the child would write the parent's slot. Pass it by value instead.
- All `&` arguments are tracked, not just the first; `.join()` releases every one.
- The borrow follows the pointer, not the spelling: a pointer copied from `&x`, an
  `orelse` unwrap of it, a pointer FIELD read (`h.p`), a cast through `*opaque`, the
  result of a call it was passed to, an if-unwrap capture of it, a sub-slice written
  directly as the argument (`spawn w(a[1..3])`) and an array passed to a `[*]T`
  parameter all lend `x`. So does a by-value struct passed to a call whose field
  points into `x` (the callee could write through it).
- `defer th.join();` releases the borrow only when the defer RUNS, at scope exit —
  so the lent local stays borrowed for the rest of the function.
- A non-shared **global** lent by `&g` is borrowed the same way — and so is every
  function the parent calls before the join: a call whose body (or any function it
  calls) names `g` is a compile error, and so is a call through a function pointer,
  whose target is unknown. Calling a helper that touches only other globals is fine:
```zer
u32 counter;
u32 other;
void worker(*u32 p) { *p += 1; }
void bump() { counter += 1; }
void bump_other() { other += 1; }
u32 main() {
    ThreadHandle th = spawn worker(&counter);
    bump_other();        // OK — never names counter
    // bump();           // refused — bump() writes counter while the thread does
    th.join();
    bump();              // OK after the join
    return counter - 2;
}
```
- A `.join()` **inside a branch** does not release the borrow for code after that
  branch — the other path never joined, so the thread may still be running:
  <!-- audit: expect-error: cannot write to 'work' while it is borrowed by a scoped spawn -->
  ```zer
  struct Work { u32 x; }
  void worker(*Work w) { w.x = 1; }
  u32 run(bool err) {
      Work work;
      ThreadHandle th = spawn worker(&work);
      if (err) { th.join(); return 0; }
      work.x = 2;              // compile error — path 2 never joined
      th.join();
      return 0;
  }
  ```
  This also means joining on *every* arm is not recognised as unconditional.
  Hoist the join out of the branch instead: `if (err) { ... } th.join();`
- A function that lends one POINTER PARAM to a scoped spawn and uses another
  before the join cannot be called with ONE object as both —
  `void f(*u32 a, *u32 b) { ThreadHandle t = spawn w(a); *b = 5; t.join(); }`
  then `f(&v, &v)` is a compile error (the thread and the caller write `v` at once).
  The rule follows a local copy of either param and callees that forward them.
- What a scoped spawn argument lends is followed through every CARRIER
  (BUG-1331..1336): an async task handed as `&t` lends what its `_init` arguments
  point into; a struct handed as `&h` lends the heap object its pointer field
  holds (`free(p)` / `p.v = 1` before the join is refused); a global pointer
  lends what it is aimed at (`*u32 gp = &g; spawn w(gp)` lends `g`, and a
  callee writing `*gp` in the window is refused); a struct built by a factory
  lends the globals the factory takes the address of; and `@atomic_*` on a lent
  object is refused like a plain access — the thread's own access need not be
  atomic.

**SAFETY CHECKS**
- Non-shared `*T` to fire-and-forget spawn → compile error
- Optional pointer/slice (`?*T`, `?[*]T`) to a stack local → compile error (same
  rule as the bare pointer — the `?` wrapper does not exempt it)
- A local **array** passed where the parameter is `[*]T` → compile error (it
  coerces to a slice over stack memory)
- A by-value **struct/union carrying a pointer into a local** → compile error,
  including when the struct comes back from a call (`spawn w(mk(&loc))`)
- A by-value **struct/union carrying ANY non-shared pointer or slice** to a
  fire-and-forget spawn → compile error, whether the pointee is stack or heap.
  The thread receives a copy of the pointer, so parent and child both hold it.
  A pointer to a `shared struct` is exempt (auto-locked), and a struct with no
  pointers at all is always fine
- Handle to spawn → compile error (pool.get not thread-safe). This covers a
  Handle at **any nesting** — bare, inside a struct, inside a nested struct,
  behind `?`, in an array — not just a bare `Handle(T)` argument
- A Handle a thread obtains some other way (read out of a `shared struct`, say)
  cannot be dereferenced there either: `h.field` is `pool.get(h).field`, a use of
  the Pool / Slab, so a spawn target that does it is refused with "accesses
  non-shared global '<the pool>'" — the same error as naming the pool. The same
  holds in an `interrupt` handler ("used from both interrupt and main code").
  Hand the thread the DATA (copy the fields into a `shared struct`), not the handle
- Scoped spawn: freeing a payload the child still holds **before** `.join()` →
  compile error, including when the payload is carried inside a by-value struct
- A callback handed to the thread inside an ARGUMENT is covered whichever way the
  argument holds it — by value in a struct, behind a pointer (`spawn w(&o)` with a
  funcptr field in `o`), or in a slice of function pointers: when the compiler
  cannot tell which function it is, every function of that type must be race-free
  ("this spawn argument carries a function pointer whose target the compiler cannot
  resolve").
- A callback the spawn target invokes is scanned too — if it touches a
  non-shared global that is a data race, no matter how the target reaches it:
  a function name passed as an argument (`spawn worker(bump)`), a local bound
  to a function name (`*() fp = bump; fp();`), a funcptr struct field
  (`o.cb = bump; o.cb();`), a funcptr array element, or a funcptr obtained from
  a factory (`*() fp = get_fp(); fp();`, including a factory that returns
  another factory's result). A callback that touches nothing, touches only
  `threadlocal`, or synchronizes with `@atomic_*` compiles as usual
- Spawn target body scanned for non-shared global access:
  - No atomic/barrier in function → compile **error**
  - Has atomic/barrier → compile **warning** (lock-free pattern possible) —
    EXCEPT when two thread instances touch the same plain global, at least one
    writing, and neither ONE common lock nor a release/acquire hand-off orders
    them: that is an **error** (BUG-1562/1563). The instances are two spawns,
    one target spawned in a loop or by a function that can run twice, and the
    spawning code between the spawn and its `join()`. An access is under a lock
    when it sits between a spin acquire of a lock word and its release in one
    statement list (callees included); a hand-off is a write followed by
    `@atomic_store(&flag, ..)` in one thread and a read after a wait on
    `@atomic_load(&flag)` (a loop, or `if (@atomic_load(&flag) ...)`) in the
    other. A thread joined before the next one is spawned does not count —
    examples below. Also counted (BUG-1565): a fire-and-forget thread against
    the code its spawner's CALLERS run after the call returns; an access
    through a pointer the thread was handed (`spawn w(&g)` then `*p = 1`); a
    function no ZER code calls counts as running more than once (C may call
    it). A hand-off holds only when no other thread or interrupt handler — and
    no second copy of the publisher — stores the flag, except after waiting
    on it itself (a reader resetting the flag after its wait is fine)
  - A read-modify-write may be split across CALLS — `u32 t = rd(); wr(t + 1);`
    with `rd` returning `g` and `wr` storing its parameter into `g` — and is the
    same non-atomic RMW as `g += 1` at every sink (BUG-1561). A value carries
    EVERY global it was read from (`u32 t = d + g; g = t + 1;`), a helper may
    store through a pointer PARAMETER (`wr(&g, t + 1)` with `*p = v`), and a
    recursive helper is summarised to a fixpoint (BUG-1564)
  - Transitive: follows callees 8 levels deep
- Escape hatches: `shared struct`, `threadlocal`, `@atomic_*`, `const`, and a
  **single-word** `volatile` global. Two of these cover the VALUE, never what it
  points at: a `const` pointer, slice or pointer-carrying struct is not exempt
  (the data behind it is mutable), and a `volatile` pointer is exempt only when
  its pointee is itself `volatile` or a `shared struct`
- A `shared struct` is never copied by value — as a declaration, an assignment, a
  call or spawn argument, a return of a global, a field of another struct, an array
  element or inside an optional (the copy would clone the mutex). Assigning a WHOLE
  shared struct (`g = { .v = 5 };`) is refused too — assign its fields
- The same single-word restriction applies to a global shared between an
  **interrupt handler** and main code: `volatile` is required there, but a
  `volatile u64` on a 32-bit target, a `volatile u128`, or a volatile struct is
  rejected — the access lowers to several loads/stores, so main can read half of
  one ISR update and half of another. "One word" is the widest access the target
  does in ONE instruction: on AVR (16-bit pointers, 8-bit data path) that is 8 bits,
  so a `volatile u16` or a 16-bit pointer shared with an ISR is rejected there
- A `volatile` POINTER global that some code writes (`volatile ?volatile *u32 g =
  null;` set by a handler, polled by main) is a volatile WORD in the emitted C
  (`uint32_t volatile* volatile g`), so a `while (g == null) { }` loop re-reads it.
  A `volatile *T` that is never written or address-taken (the `@inttoptr` MMIO base)
  keeps a plain word: it holds one value
- `volatile` is the narrowest of these and is **not synchronization** — it gives no
  atomicity and no ordering. It is accepted only for the single-word flag idiom
  (a plain store/load of a scalar no wider than the target word). Rejected:
  a compound `g += 1` (non-atomic read-modify-write), a global wider than the
  target word such as `volatile u64` on a 32-bit target (the store lowers to two
  stores and can tear), and a volatile aggregate. For anything beyond a one-way
  flag, use `shared struct` or `@atomic_*`
- spawn inside `@critical` → compile error (direct + transitive via function summaries)
- spawn inside `async` function → compile error (thread may outlive coroutine)
- spawn inside interrupt handler → compile error (direct + transitive)
- A statement that touches two instances of ONE shared type (`g1.v = g2.v + 1;`)
  holds both locks at once; they are taken in ADDRESS order, so another thread
  writing `g2.v = g1.v + 1;` cannot deadlock with it
- A scoped-spawn argument that is an address INTO a pool slot (`&pool.get(h).v`)
  lends `h` exactly as `&h.v` does: freeing or using `h` before `.join()` is refused

**What counts as a spin lock (BUG-1663).** The statements between
`while (!@atomic_cas(&L, 0, 1)) { }` and `@atomic_store(&L, 0);` in ONE statement list
are a critical section only if `L` really is a lock, program-wide:
- `L` is ONE word every thread shares: a whole global scalar — not a struct field or an
  array element, not `threadlocal`, and not a name the function also declares locally;
- every acquire of `L` tests the same "free" value (`0` above; `@atomic_cas(&L, 1, 0)`
  everywhere is as good);
- every atomic write of `L` anywhere is either an acquire test or the ONE release that
  closes that acquire's region — a direct statement of the same block, or
  `defer @atomic_store(&L, 0);` there (released at the block's exit). A release nested
  in an `if`, in a callee, in another thread, or a second release, means `L` is not a
  lock anywhere, and the compiler says so at the acquire;
- `&L` is not taken anywhere else, and no label sits inside the region.
Two things written inside a region do not run inside it: the body of the spin loop (the
test has just failed) and a `defer` body registered before the release was deferred
(defers fire last-in first-out at the block's exit). Write `LOCK; defer UNLOCK;` first.
A plain `L = 0;` before the first `spawn` is fine. Under such a lock, an update of a
`volatile` flag is exact when it is ONE statement (`g += 1;`, `g = g + 1;`) or goes
through a local that is DECLARED inside the critical section with the read as its
initializer (`u32 t = g; ... g = t + 1;`), under a name the function uses once. A read
in one critical section and a write-back in the next is refused: another thread's store
lands between them.

Two writers under ONE lock, and a flag hand-off — warnings, not errors (BUG-1562/1563):
```zer
u32 lock;
u32 counter;
void inc() { while (!@atomic_cas(&lock, 0, 1)) { } counter += 1; @atomic_store(&lock, 0); }
u32 main() {
    ThreadHandle a = spawn inc();     // warning (verify ordering) — not an error
    ThreadHandle b = spawn inc();
    a.join(); b.join();
    return counter - 2;
}
```
```zer
u32 data;
u32 ready;
u32 got;
void producer() { data = 42; @atomic_store(&ready, 1); }       // write, then release
void consumer() { while (@atomic_load(&ready) == 0) { } got = data; }  // wait, then read
u32 main() {
    ThreadHandle p = spawn producer();
    ThreadHandle q = spawn consumer();
    p.join(); q.join();
    return got - 42;
}
```

**What counts as a flag hand-off (BUG-1664).** The flag is a TOKEN: its value says which
thread may touch the data. A thread HOLDS a value from the moment it has seen the flag
hold it until its own next store of the flag, and two plain accesses are ordered when they
are made under two DIFFERENT held values of one flag.
- *Taking a turn:* `while (@atomic_load(&F) != V) { }` (afterwards the thread holds `V`), or
  the branch of `if (@atomic_load(&F) == V) { … } else { … }` that proves a value. For a
  flag with exactly two values, `while (@atomic_load(&F) == 0) { }` proves the other one.
  The loop must have no `break` and the comparison must be the whole condition.
- *Ending it:* `@atomic_store(&F, W);` — after it the thread holds nothing: touching the
  data again needs a new wait. A loop or a call that may store the flag ends the hold too.
- *Starting:* the one thread that holds the flag's INITIAL value may skip the wait — up to
  its first store, which must run once: in the thread's entry function (or in the spawning
  function, between the spawn and the join), outside every loop, in a function with no label.
- *The flag:* one global word every thread shares; only `@atomic_load` and `@atomic_store`
  of a literal touch it; its address is not taken; a plain `F = <initial value>;` is allowed
  where no thread runs. Each value that is stored FROM is handed on by one thread, started
  once.
A reader that waits for the value the flag STARTS with (`while (@atomic_load(&ready) != 0)
{ }`) has seen nothing; a writer that publishes in a loop writes the data while the reader
reads it — both are compile errors, and a warning at the store says which rule broke. A
ping-pong (each side waits for its own value and stores the other's) may loop for ever.

**What a thread touches when it goes through a reference (BUG-1666..1668).** In a thread
that uses an `@atomic_*` / `@barrier`, every plain access is judged against the other
threads' — two accesses of one object, one of them a write, need a common lock or a
hand-off. An access by name is an access of that global. An access through a reference is
an access of whatever the reference may point at:
- *known:* `&g`, a view of `g`, a local bound to one and never re-aimed elsewhere — the
  global itself; `&x` of the thread's own local — nothing another thread can reach;
- *unknown:* a pointer returned by a call, loaded out of a struct or another pointer,
  captured by `|v|`, or held in a local that anything else writes (a later assignment, a
  callee through `&p`) — "some object of the pointee type". It meets every unordered
  access through another unknown reference to that type, and every unordered access of a
  global that contains one.
- *a fresh allocation is the thread's own* — `[*]u32 buf = alloc(u32, n) orelse return;`,
  `*T n = alloc(T) orelse return;` — for as long as the reference stays in that one name:
  `buf[i]`, `n.field`, `buf.len` and `free(buf)` are all the name may be used for. Copy
  it, pass it to a function, return it, take `&buf[i]` or a sub-slice, and it is unknown.
- *a container method runs inside the container:* `pool.alloc()`, `slab.free(h)`,
  `ring.push(x)`, `arena.alloc(T)`, `T.alloc()`, and `alloc(T)` / `free(p)` (the
  allocator behind a struct type takes no lock) are writes of it; `get` is a read. Two
  threads may call them under one lock. `alloc(T, n)` and `free(slice)` are the C heap's,
  and need none.
- *a `static` local is one object for every thread* that runs its function, exactly like
  a global.
- *a thread runs inside the thread that started it.* What is beside the starter — the code
  between its spawn and its join — is beside the thread it starts; and a join ends the
  thread it joins, not a thread THAT one detached (`spawn f();` with no handle), which may
  still be running afterwards.
- *a `@once` body* runs once program-wide, so it never meets itself; against everything
  else it is ordinary code.
- *an async task holds its function's locals:* `_zer_async_NAME_poll(&t)` and `_init`
  write `t`. Two threads may poll one task under one lock; a task on the thread's own
  stack is its own.
- *an asm output operand is a write* of the place it names.
- *an atomic cell is atomic everywhere:* once a thread touches `g` (or a field or element
  of it) with an `@atomic_*`, a plain read or write of the same cell by anyone running
  beside it is a race — by name, through a pointer, or by copying the whole struct; in
  another thread, in the code that spawned it, or in a function that code calls. This
  holds for a thread whose ONLY shared accesses are atomic, too.
- *two sub-objects of one global are apart.* Spelled on the global's own name, `st.a`
  and `st.b`, `tab[0]` and `tab[1]`, `st.in.x` and `st.in.y` share no byte: two threads
  may each work in one with no lock. They are NOT apart once the place is lost: a
  variable index (`tab[i]` is any element), the whole struct or array, a union's
  variants, a slice view, or a pointer to the field handed to a callee — each is the
  enclosing object, and meets everything in it.
- *an intrinsic that fills or reads a buffer touches it:* `@cstr(dst, src)` writes `dst`
  and reads `src`; `@nt_store(&x, v)` writes `x`; `@cpu_fxsave`, `@cpu_xsave`,
  `@cpu_save_context`, `@cpu_save_fpu` and `@cache_zero_line` write the buffer they are
  handed, the restore forms read it; `@wait_on_address(&w, v)` is an atomic load of `w`
  — pair it with `@atomic_store`, never a plain store.
- *a Barrier synchronises its waiters, not its set-up:* `@barrier_init(b, n)` is a write
  of `b`. Do it before the first spawn, or after the join — not in a thread, and not in
  code that runs beside one that may be waiting.
<!-- audit: expect-error: reached through a reference the compiler cannot name -->
```zer
u32 flag;
u32 total;
*u32 current() { return &total; }
void worker() {
    @atomic_store(&flag, 1);
    for (u32 i = 0; i < 100; i += 1) {
        *u32 p = current();
        *p += 1;          // some u32 — the other worker's `*p` may be the same one
    }
}
u32 main() {
    ThreadHandle a = spawn worker();
    ThreadHandle b = spawn worker();
    a.join(); b.join();
    return 0;
}
```
Take one lock around the access (`while (!@atomic_cas(&lk, 0, 1)) { }` … `@atomic_store(&lk,
0);`), or reach the data by name. A function that lends one slice parameter to a scoped
spawn and uses another before the join must be given two objects: an array handed to a
slice parameter is a view of it, so `both(arr, arr)` is refused like `both(&x, &x)`
(BUG-1669).

### Condvar — Thread Synchronization
```zer
shared struct Queue { u32 count; }
Queue shared_var;

void demo() {
    @cond_wait(shared_var, shared_var.count > 0);  // wait for condition
    @cond_signal(shared_var);                       // wake one waiter
    @cond_broadcast(shared_var);                    // wake all waiters
    @cond_timedwait(shared_var, shared_var.count > 0, 1000);   // timeout in ms → ?void
}
```
- The predicate is re-checked under **only** the condition variable's own mutex, so
  it may read **only that same shared struct**. Reading a *different* shared struct
  in the predicate → compile error (it would be an unsynchronized cross-thread race):
  <!-- audit: expect-error: may only read the condition variable's own shared struct -->
  ```zer
  shared struct Queue { u32 count; bool shutdown; }
  shared struct Other { bool flag; }
  Queue gq;
  Other gother;
  void wait_ready() {
      @cond_wait(gq, gq.count > 0 && gother.flag);   // ERROR: gother is a different shared struct
      @cond_wait(gq, gq.count > 0 && gq.shutdown);   // OK: both fields are gq's own
  }
  ```
  Fold the extra state into the same `shared struct`, or signal on its change.
- The predicate may not CALL a function that touches any shared struct — it runs
  with the condition's mutex held, so the callee would take a second lock (two such
  predicates deadlock). Read into a local first.
- The condition variable must be a plain `shared struct`: a `shared(rw)` struct's
  reader-writer lock cannot back one.
- A statement that holds a shared-struct lock may not CALL a function that
  (directly or through its callees) does `@cond_wait` / `@cond_timedwait`: the wait
  releases only its own level of the lock, so the signalling thread could never take
  it. `ga.w = waiter();` is a compile error; `u32 r = waiter(); ga.w = r;` is fine.

### threadlocal — Per-Thread Storage
```zer
threadlocal u32 counter;    // each thread has its own copy
```
- The ADDRESS of a threadlocal may not reach a non-threadlocal global, a pointer
  parameter's field, or a shared struct — directly (`g = &counter;`), through a pointer
  bound to it (`*u32 q = &counter; g = q;`), or inside a struct (`g = { .p = &counter };`).
  Each thread has its own copy, so another thread would read a slot that dies with this
  thread. Storing it in ANOTHER threadlocal is fine (same thread).
- `threadlocal shared struct X g;` is rejected. The two
  annotations are mutually exclusive — `threadlocal` gives each thread
  its own copy + own mutex, so cross-thread synchronization is
  impossible. Use either `threadlocal` (per-thread isolation) OR
  `shared` (cross-thread synchronization), not both.

### @once — Thread-Safe Init
```zer
struct Settings { u32 baud; }
Settings global_config;
Settings load_defaults() { return { .baud = 9600 }; }

void init() {
    @once {
        global_config = load_defaults();
    }
}
```
- Runs the body **exactly once** across all threads. Threads that lose the race
  **block until the winner finishes the body**, then proceed — so a loser never
  observes half-initialized state (e.g. a published pointer before its target is
  built). (Bare-metal/freestanding builds without atomics are single-core only and
  do not wait.)
- Control flow that exits the body — `return`, `break`, `continue`, `goto` — is a
  **compile error** (it would skip the one-time completion signal and hang the
  waiting threads). Put such logic in a helper function called from `@once`.
- **Globals written inside `@once` from a spawned thread.** A global touched ONLY
  inside ONE `@once` block of a SCOPED spawn target (`ThreadHandle t = spawn w();`)
  is the publish-once idiom and is allowed. Until the LAST `join()`, the spawning
  function may touch that global only inside the same `@once` block (directly or
  by calling the function that contains it) — any other access, a call to a helper
  that reads it, or a call through a function pointer is a compile error. A second,
  different `@once` block on the same global is a data race and is refused, and a
  fire-and-forget `spawn` gets no exemption (nothing ends its window).

### Barrier — Thread Sync Point
```zer
Barrier bar;                // keyword type (like Arena, Pool)

void setup()  { @barrier_init(bar, 3); }   // 3 threads must arrive
void worker() { @barrier_wait(bar); }      // blocks until all 3 call wait
```
- `Barrier` is a builtin type — checker validates `@barrier_init`/`@barrier_wait` args are `Barrier` type.
- Using wrong type (e.g., `u32`) → compile error.
- **`@barrier_init` is mandatory.** A `Barrier` zero-initializes to a target of 0,
  and a wait on that returns on the FIRST arrival — every thread sails through and
  it reports success while synchronizing nothing. Waiting on a barrier that no
  `@barrier_init` ever names is a compile error; a barrier reached through a
  pointer parameter (which no per-file analysis can see) traps at runtime instead.

### Semaphore — Counting Semaphore
```zer
Semaphore(3) dma_channels;    // 3 resources available

void transfer() {
    @sem_acquire(dma_channels);   // blocks until count > 0, decrements
    @sem_release(dma_channels);   // increments, wakes one waiter
}

// Pointer param support:
void use_resource(*Semaphore s) {
    @sem_acquire(s);
    @sem_release(s);
}
```
- `Semaphore(0)` valid — producer-consumer pattern (start empty, producer releases).
- Thread-safe: has own mutex + condvar internally.
- Type-checked: `@sem_acquire` only accepts `Semaphore` or `*Semaphore`.

### Atomics
```zer
u32 flag;
u32 counter;
u32 lock;

void demo() {
    @atomic_store(&flag, 1);
    u32 val = @atomic_load(&flag);
    @atomic_add(&counter, 1);
    bool swapped = @atomic_cas(&lock, 0, 1);
}
```

### async/await — Stackless Coroutines
```zer
u32 g_led;
void led_on()  { g_led = 1; }
void led_off() { g_led = 0; }

async void blink() {
    while (true) {
        led_on();
        yield;              // pause, resume on next poll
        led_off();
        yield;
    }
}

u32 main() {
    _zer_async_blink task;
    _zer_async_blink_init(&task);
    for (u32 i = 0; i < 4; i += 1) {    // a real scheduler loops forever
        _zer_async_blink_poll(&task);   // advance one step: on, off, on, off
    }
    return g_led;                       // 0 — the fourth step turned it off
}
```
Zero heap, zero runtime. Each task is a stack-allocated struct (~4-50 bytes).

**`yield` / `await` outside `async` is a compile error** — they only
make sense inside async functions. Using them in a regular function
emits nothing useful (no state machine exists), so the compiler rejects
at the use site rather than silently stripping.

<!-- audit: expect-error: 'yield' only allowed inside async function -->
```zer
void regular() {
    yield;   // COMPILE ERROR — 'yield' only allowed inside async function
}
```

**An async function must have a body** (BUG-1483). Its state struct, `_init` and
`_poll` are generated from the body, so a bodyless `async void f();` is only legal as a
forward declaration completed by a definition later in the program; with no definition it
is a compile error ("async function 'f' is declared but never defined").

**`await <condition>;`** suspends the coroutine until the boolean condition is
true; the condition is re-evaluated on every poll. `poll` returns 0 while the
task is suspended and 1 once the function has finished.

```zer
volatile u32 g_ready;
u32 g_seen;

async void waiter() {
    await g_ready == 1;          // suspend until the condition holds; re-tested on every poll
    g_seen = g_ready;
}

u32 main() {
    _zer_async_waiter task;
    _zer_async_waiter_init(&task);
    if (_zer_async_waiter_poll(&task) != 0) { return 1; }   // still waiting
    g_ready = 1;
    if (_zer_async_waiter_poll(&task) != 1) { return 2; }   // condition met -> done
    if (g_seen != 1) { return 3; }
    return 0;
}
```

**A TASK CANNOT BE POLLED WHILE IT IS RUNNING**

A poll runs the body from the last `yield` to the next one. If a function the body
calls polls the SAME task again (or `_init`s it), the task is already running:
the program traps ("async task 'NAME' polled while it is already running") instead
of re-running the current step on the same frame. One task polling ANOTHER task
from its body is fine, and so is polling or re-initialising a task after its poll
has returned.

<!-- audit: expect-trap: polled while it is already running -->
```zer
async void step();
_zer_async_step task;
u32 depth;
void again() { depth += 1; if (depth == 1) { _zer_async_step_poll(&task); } }   // re-enters
async void step() {
    yield;
    again();          // TRAP — this poll of `task` is still on the stack
    yield;
}
u32 main() {
    _zer_async_step_init(&task);
    _zer_async_step_poll(&task);
    _zer_async_step_poll(&task);
    return 0;
}
```

**A TASK IS NOT COPYABLE — pass it by pointer**

Every local of an async function lives in the task struct, so a pointer local may point at
ANOTHER field of the same task (`*u32 p = &x;` across a `yield`). A copy of a polled task
would keep that pointer aimed at the original. The task type is therefore a unique
resource, like `Arena`: it cannot be copied by initialization, assignment, argument,
return, struct literal or `Ring.push`. `_init`, `_poll` and `_result` all take a pointer, so
hand the task around as `*_zer_async_NAME`:

```zer
async u32 count_up(u32 start) {
    u32 x = start;
    *u32 p = &x;              // points at the task's own field
    yield;
    *p += 1;
    return x;
}

u32 drive(*_zer_async_count_up t) {   // a pointer to the task, never a copy
    u32 polls = 0;
    while (_zer_async_count_up_poll(t) == 0) { polls += 1; }
    return polls;
}

u32 main() {
    _zer_async_count_up t;
    _zer_async_count_up_init(&t, 5);
    if (drive(&t) != 1) { return 1; }
    if (_zer_async_count_up_result(&t) != 6) { return 2; }
    return 0;
}
```

<!-- audit: expect-error: cannot initialize an async task by value -->
```zer
async u32 count_up(u32 start) { u32 x = start; *u32 p = &x; yield; *p += 1; return x; }
u32 main() {
    _zer_async_count_up t;
    _zer_async_count_up_init(&t, 5);
    _zer_async_count_up_poll(&t);
    _zer_async_count_up t2 = t;   // COMPILE ERROR — t2.p would still point into t
    return 0;
}
```

**PARAMETERS ARE STORED IN THE TASK — AND AN ARRAY PARAMETER IS REFUSED**

`_init` stores every argument in the task, because the body runs later, from `_poll`. A
pointer or slice argument therefore has to outlive the task (the checker treats it like a
`keep` parameter). A bare ARRAY parameter is a compile error (BUG-1447): in a plain function
`u32[4] a` is the caller's array, while a task could only hold a COPY, so the same spelling
would silently mean two different things. Say which one you mean — a slice to share the
caller's array, a struct wrapping the array to copy it:

```zer
struct Four { u32[4] v; }

async void fill([*]u32 a) {       // shares the caller's array
    a[0] = 5;
    yield;
    a[1] = 6;
}

async u32 second(Four f) {        // a private copy, taken at _init
    yield;
    return f.v[1];
}

u32 main() {
    u32[4] y;
    _zer_async_fill t;
    _zer_async_fill_init(&t, y);
    while (_zer_async_fill_poll(&t) == 0) { }
    if (y[0] != 5 || y[1] != 6) { return 1; }

    Four w;
    w.v[1] = 7;
    _zer_async_second s;
    _zer_async_second_init(&s, w);
    w.v[1] = 9;                   // the task already holds its own copy
    while (_zer_async_second_poll(&s) == 0) { }
    if (_zer_async_second_result(&s) != 7) { return 2; }
    return 0;
}
```

<!-- audit: expect-error: cannot take an array parameter -->
```zer
async void fill(u32[4] a) { a[0] = 5; yield; }
u32 main() { return 0; }
```

**RETURNING A VALUE FROM AN ASYNC FUNCTION**

An `async` function may return a value. The poll protocol stays an `int`
done-flag — "is it finished" and "what did it produce" are separate questions —
and the value is read with a third generated function,
`_zer_async_NAME_result(&task)`:

| generated | for | signature |
|---|---|---|
| `_zer_async_NAME_init`   | every async fn   | `void(*task, <original params>)` |
| `_zer_async_NAME_poll`   | every async fn   | `i32(*task)` — 0 = pending, 1 = done |
| `_zer_async_NAME_result` | NON-void only    | `<return type>(*task)` |

```zer
async ?u32 lookup(u32 k) {
    yield;                       // one step of work
    if (k > 10) { return null; }
    return k * 2;
}

u32 main() {
    _zer_async_lookup t;
    _zer_async_lookup_init(&t, 4);
    while (_zer_async_lookup_poll(&t) == 0) { }   // drive to completion

    ?u32 r = _zer_async_lookup_result(&t);
    if (r) |v| { if (v != 8) { return 1; } } else { return 2; }
    return 0;
}
```

Any return type works — scalar, struct, `?T`, `?*T`, `?void`. Reading the result
before the poll reports done gives the zeroed initial value (for a type that has
one — see below), exactly like any
other field of a freshly `_init`ed task; the value is stable across further
polls of a finished task. A value-returning async function compiles with no
warning. A VOID async has no accessor at all, so
`_zer_async_blink_result` on one is an undefined identifier rather than a call
that yields nothing.

A value whose type has NO zero value — a non-null `*T`, or an enum with no `0`
variant — cannot be read early: the zeroed field would be a NULL non-null
pointer or a value outside the enum. `_result` on such a task traps until the
task is done:

<!-- audit: expect-trap: async result read before the task finished -->
```zer
enum Mode { slow = 5, fast = 6 }
async Mode pick() { yield; return Mode.fast; }
u32 main() {
    _zer_async_pick t;
    _zer_async_pick_init(&t);
    Mode m = _zer_async_pick_result(&t);   // TRAP: not done yet
    if (m == Mode.fast) { return 0; }
    return 1;
}
```

**WHAT A TASK HOLDS — AND WHERE IT MAY LIVE**

A task STORES every argument its `_init` receives and runs its body at later
polls, so the compiler treats it like any other object that keeps a pointer:

- **Pointer arguments must outlive the task.** A task declared in this frame
  may hold pointers into this frame. A task reached through a pointer (a
  `*_zer_async_NAME` parameter, a global) may outlive the frame, so every
  pointer argument to its `_init` is a `keep` argument — `&local` is rejected.
- **An allocation handed to `_init` is carried by the task.** Freeing it
  while the task can still be polled, then polling, is rejected. A body that
  frees its parameter takes ownership: after polling, the caller may neither
  use nor free it.
- **A suspend runs unknown code.** At `yield` / `await` the poller runs, so an
  allocation reachable from outside the frame (stored to a global, escaped, or
  from an arena some function resets) may be freed before the task resumes. Using
  it after the suspend is rejected. `yield` / `await` are also rejected inside a
  `|*v|` union capture (the poller may change the variant — unless the union
  is a local of the async function whose address is never taken, which only
  the task itself can reach) and inside `@once`
  (a second task would wait on this one forever).
- **Every whole-program check follows a poll into the body**: the spawn race
  scan, the atomic-cell rule, the interrupt volatile rule and the interrupt
  allocation ban see the body of any async function a thread or an interrupt
  polls.
- **Where a task lives:** a local, a static local, an array of tasks, or a
  GLOBAL (declared below its async function, whose declaration introduces
  the type). Not a struct or union field, a slice element, or a heap allocation
  (`alloc(_zer_async_NAME, n)`) — hold a `*_zer_async_NAME` instead. A task is
  never copied (`b = a`, `b = *pa`), because its promoted locals may point into
  itself. An async function may hold ANOTHER task in a local, but not its own
  task type (`_zer_async_a t;` inside `a`), and two tasks may not hold each
  other — a task's state holds its locals, so either would contain itself
  (BUG-1559).

```zer
async void tick_task(*u32 n) { *n += 1; yield; *n += 1; }
_zer_async_tick_task gtask;            // a GLOBAL task (declared after its async fn)
u32 counter;
u32 main() {
    u32 local = 0;
    _zer_async_tick_task t;
    _zer_async_tick_task_init(&t, &local);      // this-frame task, this-frame pointer
    while (_zer_async_tick_task_poll(&t) == 0) { }
    _zer_async_tick_task_init(&gtask, &counter); // a global task holds a global
    while (_zer_async_tick_task_poll(&gtask) == 0) { }
    if (local != 2 || counter != 2) { return 1; }
    return 0;
}
```

### Deadlock Detection (Compile-Time)

ZER detects when a single statement accesses TWO different shared types — the emitter can only lock one per statement, leaving the other unprotected.

<!-- audit: expect-error: single statement accesses both 'A' -->
```zer
shared struct A { u32 x; }
shared struct B { u32 y; }
A a; B b;
void f() {
    a.x = 1; b.y = 2;          // OK — separate statements, independent locks
    b.y = 2; a.x = 1;          // OK — each statement locks/unlocks independently
    a.x = b.y;                 // COMPILE ERROR — one statement accesses both A and B
}
```

Cross-statement ordering is safe because the emitter does lock→op→unlock per statement group — no two different shared types are ever locked simultaneously.

A statement that holds a shared lock may CALL a function that takes the same instance
again — the mutex is recursive. A call that may lock ANOTHER instance of the same type
while the statement holds one is a compile error: two threads doing it in opposite order
deadlock. The compiler follows the instance through a named global and through pointer
parameters (`&a`, or the statement's own pointer); anything it cannot name counts as
"another". Make such a call in its own statement.

<!-- audit: expect-error: may lock ANOTHER -->
```zer
shared struct Acc { u32 v; }
Acc a; Acc b;
u32 bump(*Acc p) { p.v += 1; return p.v; }
u32 main() {
    a.v = bump(&a);            // OK — the same instance, re-taken
    u32 t = bump(&b);          // OK — its own statement
    a.v = t;
    a.v = bump(&b);            // COMPILE ERROR — holds a, locks b
    return 0;
}
```

---

## WHAT ZER DOES NOT HAVE

- No classes, inheritance, templates, generics
- No exceptions, try/catch
- No garbage collector
- No implicit narrowing or sign conversion
- No undefined behavior
- No `++` / `--`, no comma operator
- No C-style cast between two DIFFERENT pointer types (`@pun` is the explicit
  route); value casts `(T)x` exist and are explicit, checked conversions
- No header files (use `import`)
- No preprocessor (use `comptime`)
- No pointer arithmetic

---

*ZER(C) — Zero Error Risk C Extension. Same syntax, same mental model. The compiler does the safety work.*
