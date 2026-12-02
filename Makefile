CC = gcc
# -Werror=switch: a switch over an enum (NodeKind/TYPE_/IROpKind/TypeNodeKind/...)
# that omits a value with NO default: clause is a HARD build failure, not a
# warning. This is the structural defense against the "form->state coverage gap"
# bug class (BH-18 #7 et al.): the ~42 no-default kind-switches in the safety
# walkers can no longer silently skip a newly-added node/type kind — adding one
# forces a handling decision in every exhaustive switch at compile time. Switches
# that legitimately want a catch-all keep an explicit default: (unaffected).
CFLAGS = -Wall -Wextra -Werror=switch -std=c99 -O2 -I.

# Core source files for the compiler
# zercheck_ir.c is the CFG-based replacement for zercheck.c (per docs/cfg_migration_plan.md).
# During migration both coexist: zercheck.c is primary, zercheck_ir.c grows to feature
# parity, verified via dual-run in Phase E, then zercheck.c deleted at Phase F (v0.5.0).
CORE_SRCS = lexer.c parser.c ast.c types.c checker.c emitter.c zercheck.c zercheck_ir.c ir.c ir_lower.c zerc_main.c src/safety/handle_state.c src/safety/range_checks.c src/safety/type_kind.c src/safety/coerce_rules.c src/safety/context_bans.c src/safety/escape_rules.c src/safety/provenance_rules.c src/safety/mmio_rules.c src/safety/optional_rules.c src/safety/move_rules.c src/safety/atomic_rules.c src/safety/container_rules.c src/safety/misc_rules.c src/safety/isr_rules.c src/safety/arith_rules.c src/safety/variant_rules.c src/safety/stack_rules.c src/safety/comptime_rules.c src/safety/cast_rules.c src/safety/concurrency_rules.c src/safety/asm_categories.c src/safety/asm_register_lookup.c src/safety/asm_register_tables_x86_64.c src/safety/asm_register_tables_x86_64_avx512f.c src/safety/asm_register_tables_aarch64.c src/safety/asm_register_tables_riscv64.c src/safety/asm_instruction_table_x86_64.c src/safety/asm_instruction_table_aarch64.c src/safety/asm_instruction_table_riscv64.c
CORE_OBJS = $(CORE_SRCS:.c=.o)

# Library sources (everything except zerc_main)
# src/safety/*.c files are VST-verified predicates also linked into zerc.
# See docs/formal_verification_plan.md Level 3 — same .c verified by
# `make check-vst` and built into zerc. Any divergence breaks CI.
LIB_SRCS = lexer.c parser.c ast.c types.c checker.c emitter.c zercheck.c zercheck_ir.c ir.c ir_lower.c src/safety/handle_state.c src/safety/range_checks.c src/safety/type_kind.c src/safety/coerce_rules.c src/safety/context_bans.c src/safety/escape_rules.c src/safety/provenance_rules.c src/safety/mmio_rules.c src/safety/optional_rules.c src/safety/move_rules.c src/safety/atomic_rules.c src/safety/container_rules.c src/safety/misc_rules.c src/safety/isr_rules.c src/safety/arith_rules.c src/safety/variant_rules.c src/safety/stack_rules.c src/safety/comptime_rules.c src/safety/cast_rules.c src/safety/concurrency_rules.c src/safety/asm_categories.c src/safety/asm_register_lookup.c src/safety/asm_register_tables_x86_64.c src/safety/asm_register_tables_x86_64_avx512f.c src/safety/asm_register_tables_aarch64.c src/safety/asm_register_tables_riscv64.c src/safety/asm_instruction_table_x86_64.c src/safety/asm_instruction_table_aarch64.c src/safety/asm_instruction_table_riscv64.c
LIB_OBJS = $(LIB_SRCS:.c=.o)

# ---- Compiler binary ----
zerc: $(CORE_OBJS)
	$(CC) $(CFLAGS) -o zerc $^

# ---- Call-graph tracer build (`zerc-trace --trace-calls`) ----
# Every TU built with -finstrument-functions + -no-pie so ELF symbol values
# equal runtime addresses; zer_trace.c resolves names from .symtab. Separate
# binary — normal `zerc` stays un-instrumented and fast. Usage:
#   ./zerc-trace prog.zer -o /dev/null --trace-calls
#   ZER_TRACE_FILTER=parse,lower,ir_,zercheck,emit,check ./zerc-trace prog.zer -o /dev/null --trace-calls
zerc-trace: $(CORE_SRCS) zer_trace.c
	$(CC) $(CFLAGS) -finstrument-functions -g -no-pie -o zerc-trace $(CORE_SRCS) zer_trace.c

# ---- Code index (for LLM context — query with grep, don't load fully) ----
tags: $(CORE_SRCS) $(LIB_SRCS) *.h
	ctags --fields=+nS --extras=+q -R $(CORE_SRCS) *.h

# ---- Test binaries ----
test_lexer: test_lexer.c lexer.c
	$(CC) $(CFLAGS) -o $@ $^

test_parser: test_parser.c parser.c ast.c lexer.c
	$(CC) $(CFLAGS) -o $@ $^

test_parser_edge: test_parser_edge.c parser.c ast.c lexer.c
	$(CC) $(CFLAGS) -o $@ $^

test_checker: test_checker.c $(LIB_SRCS)
	$(CC) $(CFLAGS) -o $@ $^

test_checker_full: test_checker_full.c $(LIB_SRCS)
	$(CC) $(CFLAGS) -o $@ $^

test_extra: test_extra.c $(LIB_SRCS)
	$(CC) $(CFLAGS) -o $@ $^

test_gaps: test_gaps.c $(LIB_SRCS)
	$(CC) $(CFLAGS) -o $@ $^

test_emit: test_emit.c $(LIB_SRCS)
	$(CC) $(CFLAGS) -o $@ $^

# Phase F3 (2026-05-03): test_zercheck.c was deleted along with the
# original 3128-line zercheck.c. It tested narrow patterns specific to
# the AST analyzer. Production safety analysis runs through
# zercheck_ir; zercheck.c is now a thin compat shim (~150 lines)
# delegating to zercheck_ir for the few remaining callers (LSP,
# firmware tests, production test).
#
# Production parity verified across ~2,089 tests. Narrow-pattern
# coverage that test_zercheck.c provided was either redundant with
# integration tests (50 of 54) or tested zercheck.c-specific behavior
# IR doesn't replicate (4 of 54).

test_firmware: test_firmware_patterns.c $(LIB_SRCS)
	$(CC) $(CFLAGS) -o $@ $^

test_firmware2: test_firmware_patterns2.c $(LIB_SRCS)
	$(CC) $(CFLAGS) -o $@ $^

test_firmware3: test_firmware_patterns3.c $(LIB_SRCS)
	$(CC) $(CFLAGS) -o $@ $^

test_production: test_production.c $(LIB_SRCS)
	$(CC) $(CFLAGS) -o $@ $^

test_fuzz: test_fuzz.c $(LIB_SRCS)
	$(CC) $(CFLAGS) -o $@ $^

test_semantic_fuzz: tests/test_semantic_fuzz.c
	$(CC) $(CFLAGS) -o $@ $^

# Systematic exhaustive shape×violation matrix (drives the zerc binary, like
# test_semantic_fuzz but deterministic + full-grid). -Wswitch enforces that
# the grid can't silently shrink.
test_shape_matrix: tests/test_shape_matrix.c
	$(CC) $(CFLAGS) -o $@ $^

# Exhaustive escape/lifetime (the `keep` axis) soundness guard. NEGATIVE-ONLY:
# every cell is an unsafe local-escape that MUST be rejected for the escape
# reason. -Wswitch enforces the {dest x launder x src} grid can't shrink.
test_escape_matrix: tests/test_escape_matrix.c
	$(CC) $(CFLAGS) -o $@ $^

# Exhaustive keep-axis soundness guard. NEG: a non-keep pointer param persisted
# (direct/alias/@ptrcast/call-result) into a global/param/nested sink MUST be
# rejected for the keep reason. POS: the `keep` valve must compile. -Wswitch
# enforces the {sink x launder x kind} grid can't shrink.
test_keep_matrix: tests/test_keep_matrix.c
	$(CC) $(CFLAGS) -o $@ $^

# Control-flow / path-sensitivity soundness guard. NEG: an unsafe op wrapped in
# if/loop/switch/defer/break/continue (MAYBE_FREED use, double-free, leak) MUST
# be rejected. POS: a safe CFG-merge pattern (free+return then use; balanced
# alloc/free in a loop; defer-free alone) MUST compile. -Wswitch enforces the
# {type x scenario} grid can't shrink.
test_cflow_matrix: tests/test_cflow_matrix.c
	$(CC) $(CFLAGS) -o $@ $^

# Data-race / spawn / deadlock soundness guard (first non-memory frontier
# oracle). NEG: spawn non-shared ptr/global (incl. transitive), deadlock
# same-statement, spawn-in-@critical, ThreadHandle not joined (incl. one-branch).
# POS: shared auto-lock, scoped spawn+join, value args, separate-stmt, threadlocal.
test_conc_matrix: tests/test_conc_matrix.c
	$(CC) $(CFLAGS) -o $@ $^

test_view_alias_matrix: tests/test_view_alias_matrix.c
	$(CC) $(CFLAGS) -o $@ $^

# ISR / atomics / MMIO soundness guard (frontier Domain 2). PROGRAM-CONSEQUENCE
# only (not the hardware floor): MMIO range/alignment/decl, volatile-strip,
# slab/spawn-in-ISR, ISR non-volatile shared global, ISR volatile compound-RMW.
# EMIT-ONLY harness (interrupt attrs may not compile on hosted gcc).
test_hw_matrix: tests/test_hw_matrix.c
	$(CC) $(CFLAGS) -o $@ $^

# async (yield/await) soundness guard (frontier Domain 3, final). NEG: yield/
# await in defer, yield/await in @critical, spawn in async. POS: yield, await,
# defer-without-suspend, local across yield, await-on-shared (safe — lock
# released between polls). EMIT-ONLY harness.
test_async_matrix: tests/test_async_matrix.c
	$(CC) $(CFLAGS) -o $@ $^

# asm-safety soundness guard — DURABLE surface that survives the planned Level C
# cleanup (S-rules naked-only/max-16/no-label/safety>=30, empty-insn, Z8
# const-output, Z11 non-keep-ptr+mem-clobber). Regression net for the ~7000-line
# Level C deletion. EMIT-ONLY harness. Does NOT test F4-F7 register tables
# (Level C deletes them, delegating to GCC).
test_asm_matrix: tests/test_asm_matrix.c
	$(CC) $(CFLAGS) -o $@ $^

# defer x goto ARMING oracle (2026-08-02). Unlike every other matrix this one
# checks a RUNTIME VALUE (acquire/release balance), because the class it guards
# is a silent miscompile — a defer firing on a path whose registration never ran
# — not a missing diagnostic. It is also the acceptance test for the durable
# §F2 fix: when the per-defer armed flag lands, drop cell_currently_rejected()
# and all cells must assert values.
test_defer_goto_matrix: tests/test_defer_goto_matrix.c
	$(CC) $(CFLAGS) -o $@ $<

# VRP control-flow POSITION oracle (2026-09-15, BUG-1017). ZER's value-range
# analysis runs on the AST, so every construct must hand-manage the range
# environment at every POSITION it evaluates an expression — a class CLAUDE.md
# listed with "NO auto-gate, checklist it". The checklist leaked twice
# (BUG-1015 the condition, BUG-1017 the step), so this is the gate. Oracle: a
# proven fixed-array index emits NOTHING, so "compiled in silence" is the exact
# signature of both correct elision and the hole. Verified to FIRE: 4 silent
# holes against the pre-BUG-1017 build, 0 after.
test_vrp_position_matrix: tests/test_vrp_position_matrix.c
	$(CC) $(CFLAGS) -o $@ $<

# BUG-1090..1100: the VRP FACT-VALIDITY grid — the other half of the position
# matrix. Not "is the index checked under the range that holds where it is
# evaluated?" but "is the recorded range still a TRUE fact about this variable?"
# (identity / constant / invalidation / hoist / summary). RUNTIME oracle: each
# cell's access is out of bounds at run time and returns 42 right after it, so
# exit 42 is an unchecked access. Verified to FIRE: 28 silent holes against the
# pre-fix build, 0 after.
test_vrp_fact_matrix: tests/test_vrp_fact_matrix.c
	$(CC) $(CFLAGS) -o $@ $<

# BUG-1682/1683/1686: VALUE FLOW — every value TYPE (scalar, uN, float, enum,
# struct, distinct, *T, ?*T, *opaque, ?*opaque, ?T, slice, funcptr, ...) crossed
# with every SITE it flows through (init, assign, call arg, return, field, global,
# array, T->?T wraps, orelse, Ring push/pop, funcptr arg, spawn, defer, capture).
# RUNTIME oracle: each value must ARRIVE intact. Verified to FIRE: 54 cells
# against the pre-fix build, 0 after.
test_flow_matrix: tests/test_flow_matrix.c tests/zer_tmp.h
	$(CC) $(CFLAGS) -o $@ $<

# COVERAGE of the data-race judgement: every FORM in which a program touches an
# object (node kind x operand position, value shape, route, capture, intrinsic
# argument) x every way two threads meet over it. The verdict of a cell follows
# from the definition of a data race; kind_role() ties the rows to NodeKind with
# a no-default switch. Verified to FIRE: BUG-1676's cells are red on the
# compiler before it (ZER_MATRIX_ZERC=<path> ./test_access_matrix).
test_access_matrix: tests/test_access_matrix.c ast.h
	$(CC) $(CFLAGS) -Itests -o $@ $<

test_ir_validate: test_ir_validate.c $(LIB_SRCS)
	$(CC) $(CFLAGS) -o $@ $^

# ---- Run all tests ----
check: zerc test_lexer test_parser test_parser_edge test_checker test_checker_full test_extra test_gaps test_emit test_firmware test_firmware2 test_firmware3 test_production test_fuzz test_semantic_fuzz test_shape_matrix test_escape_matrix test_keep_matrix test_cflow_matrix test_conc_matrix test_access_matrix test_view_alias_matrix test_hw_matrix test_async_matrix test_asm_matrix test_defer_goto_matrix test_vrp_position_matrix test_vrp_fact_matrix test_flow_matrix test_ir_validate
	./test_lexer
	./test_parser
	./test_parser_edge
	./test_checker
	./test_checker_full
	./test_extra
	./test_gaps
	./test_emit
	./test_firmware
	./test_firmware2
	./test_firmware3
	./test_production
	./test_fuzz
	./test_semantic_fuzz
	./test_shape_matrix
	./test_escape_matrix
	./test_keep_matrix
	./test_cflow_matrix
	./test_conc_matrix
	./test_access_matrix
	./test_view_alias_matrix
	./test_hw_matrix
	./test_async_matrix
	./test_asm_matrix
	./test_defer_goto_matrix
	./test_vrp_position_matrix
	./test_vrp_fact_matrix
	./test_flow_matrix
	./test_ir_validate
	@echo "=== Module import tests ==="
	@cd test_modules && ./run_tests.sh
	@echo "=== Standard library self-test ==="
	@bash tests/test_lib.sh
	@echo "=== ZER integration tests ==="
	@bash tests/test_zer.sh
	@echo "=== Rust-equivalent safety tests ==="
	@bash rust_tests/run_tests.sh ./zerc
	@echo "=== Rust MMIO tests (QEMU Cortex-M3) ==="
	@bash rust_tests/qemu/run_tests.sh ./zerc
	@echo "=== Zig-translated tests ==="
	@bash zig_tests/run_tests.sh ./zerc
	@echo "=== Conversion tool tests ==="
	@bash tests/test_convert.sh
	@echo "=== Cross-arch end-to-end (F2/F5/F6-minimum) ==="
	@bash tests/test_cross_arch.sh
	@echo "=== Walker audit (IR vs AST emitter parity) ==="
	@bash tools/walker_audit.sh
	@echo "=== Walker default-clause audit (Stage 2 Part B discipline) ==="
	@bash tools/walker_default_audit.sh
	@echo "=== Walker field-coverage audit (arm names the kind but skips a child) ==="
	@bash tools/audit_walker_fields.sh
	@echo "=== Fixed-buffer audit (Stage 3 — Rule #7 enforcement) ==="
	@bash tools/audit_fixed_buffers.sh
	@echo "=== Type-dispatch audit (distinct-unwrap class kill) ==="
	@bash tools/audit_type_dispatch.sh
	@echo "=== Carrier-dispatch audit (wrapper-hides-inner-kind class kill) ==="
	@bash tools/audit_carrier_dispatch.sh
	@echo "=== Float-literal audit (inf/nan must not reach emitted C as bare tokens) ==="
	@bash tools/audit_float_literal.sh
	@echo "=== Escape-fixpoint restore audit (every realloc'd Checker buffer kept, BUG-1402) ==="
	@bash tools/audit_esc_restore.sh
	@bash tools/audit_limitations.sh
	@bash tools/audit_docs_budget.sh
	@echo "=== Emit audit (dead-stub fingerprints) ==="
	@bash tools/emit_audit.sh ./zerc
	@echo "=== Flag-handler matrix (construct x context verdicts) ==="
	@bash tools/audit_matrix.sh ./zerc
	@echo "=== Per-sink escape/UAF matrix (must stay CLEAN — 0 holes / 0 over-rejects) ==="
	@bash tools/sink_matrix.sh ./zerc
	@echo ""
	@echo "=== reference.md examples must compile ==="
	@bash tools/audit_reference_examples.sh ./zerc

# Stage 3 standalone target — run just the fixed-buffer linter.
check-fixed-buffers:
	@bash tools/audit_fixed_buffers.sh

# Standalone — run just the per-sink escape/UAF matrix against a built zerc.
# Standalone — the FIELD half of the walker discipline
# (walker_default_audit.sh is the KIND half).
check-walker-fields:
	@bash tools/audit_walker_fields.sh

check-sink-matrix: zerc
	@bash tools/sink_matrix.sh ./zerc

# Standalone — every emitted double must go through emit_double_lit.
check-float-literal:
	@bash tools/audit_float_literal.sh

# Standalone — every ```zer block in docs/reference.md must compile.
check-reference: zerc
	@bash tools/audit_reference_examples.sh ./zerc

# ---- LSP server ----
zer-lsp: zer_lsp.c $(LIB_SRCS)
	$(CC) $(CFLAGS) -o $@ $^

# ---- Release build (clean binaries in release/) ----
release: zerc zer-lsp
	mkdir -p release
	cp -f zerc release/ 2>/dev/null; cp -f zerc.exe release/ 2>/dev/null; \
	cp -f zer-lsp release/ 2>/dev/null; cp -f zer-lsp.exe release/ 2>/dev/null; \
	echo "Release binaries in release/" && echo "Add to PATH: $(CURDIR)/release"

# ---- Old demo (lexer only) ----
demo_lexer: main.c lexer.c
	$(CC) $(CFLAGS) -o $@ $^

# ---- Clean ----
clean:
	rm -f zerc zerc.exe zer-lsp zer-lsp.exe *.o src/safety/*.o \
	      test_lexer test_lexer.exe \
	      test_parser test_parser.exe \
	      test_parser_edge test_parser_edge.exe \
	      test_checker test_checker.exe \
	      test_checker_full test_checker_full.exe \
	      test_extra test_extra.exe \
	      test_gaps test_gaps.exe \
	      test_emit test_emit.exe \
	      test_firmware test_firmware.exe \
	      test_firmware2 test_firmware2.exe \
	      test_firmware3 test_firmware3.exe \
	      test_production test_production.exe \
	      test_fuzz test_fuzz.exe \
	      test_semantic_fuzz test_semantic_fuzz.exe \
	      demo_lexer demo_lexer.exe \
	      _zer_test_out.c _zer_test_out.exe _zer_test_out.o _zer_gcc_err.txt
	rm -rf release

# ---- D-Alpha-7.5 Session F2: build-time-gen for asm tables ----
# Regenerates per-arch register tables by probing GCC. Output is
# vendored as src/safety/asm_register_tables_<arch>.c and committed
# to git. Rerun when ISA extends (rare, ~once per 2-5 years per arch).
#
# Runs inside Docker so cross-compilers (aarch64-linux-gnu-gcc,
# riscv64-linux-gnu-gcc) need only be available in the container.
gen-asm-tables:
	docker build -t zer-lang-dev .
	docker run --rm -v $$(pwd):/src zer-lang-dev bash -c '\
	    cp -r /src/scripts /tmp/scripts && \
	    cp -r /src/src /tmp/src && \
	    cd /tmp && \
	    bash scripts/gen_register_tables.sh x86_64 && \
	    cp /tmp/src/safety/asm_register_tables_x86_64.c src/safety/asm_register_tables_x86_64_avx512f.c src/safety/asm_register_tables_aarch64.c src/safety/asm_register_tables_riscv64.c src/safety/asm_instruction_table_x86_64.c src/safety/asm_instruction_table_aarch64.c src/safety/asm_instruction_table_riscv64.c /src/src/safety/'
	@echo ""
	@echo "Tables regenerated. Review the diff and commit:"
	@echo "  git diff src/safety/asm_register_tables_*.c"

# ---- Docker build + test (avoids AV false positives) ----
docker-check:
	docker build -t zer-lang-dev .
	docker run --rm zer-lang-dev make check

docker-build:
	docker build -t zer-lang-dev .
	docker run --rm zer-lang-dev make zerc

docker-test-convert:
	docker build -t zer-lang-dev .
	docker run --rm zer-lang-dev bash tests/test_convert.sh

docker-shell:
	docker build -t zer-lang-dev .
	docker run --rm -it zer-lang-dev bash

# ---- Docker release: build Linux binaries (extracted to release/) ----
docker-release:
	docker build -t zer-lang-dev .
	@mkdir -p release
	docker rm -f zer-release 2>/dev/null; true
	docker run --name zer-release zer-lang-dev make zerc zer-lsp
	docker cp zer-release:/zer/zerc release/zerc
	docker cp zer-release:/zer/zer-lsp release/zer-lsp
	docker rm zer-release
	@echo "Linux binaries in release/ (zerc, zer-lsp)"

# ---- Docker release Windows: cross-compile with mingw (pre-installed in image) ----
docker-release-win:
	docker build -t zer-lang-win -f Dockerfile.win .
	@mkdir -p release
	docker rm -f zer-release-win 2>/dev/null; true
	docker run --name zer-release-win zer-lang-win
	docker cp zer-release-win:/zer/zerc.exe release/zerc.exe
	docker cp zer-release-win:/zer/zer-lsp.exe release/zer-lsp.exe
	docker rm zer-release-win
	@echo "Windows binaries in release/ (zerc.exe, zer-lsp.exe)"

# ---- Docker release all: both Linux + Windows ----
docker-release-all: docker-release docker-release-win
	@echo "All binaries in release/"

# ---- Docker install: build Windows binaries in Docker, copy to MinGW bin (on PATH) ----
docker-install: docker-release-win
	cp release/zerc.exe /c/msys64/mingw64/bin/zerc.exe
	mv -f /c/msys64/mingw64/bin/zer-lsp.exe /c/msys64/mingw64/bin/zer-lsp.old.exe 2>/dev/null; true
	cp release/zer-lsp.exe /c/msys64/mingw64/bin/zer-lsp.exe
	rm -f /c/msys64/mingw64/bin/zer-lsp.old.exe 2>/dev/null; true
	@echo "Installed zerc.exe + zer-lsp.exe to C:\\msys64\\mingw64\\bin\\"
	@echo "Restart VS Code to pick up the new LSP"

# ---- Install: build natively, copy to MinGW bin (on PATH) — may trigger AV ----
install: zerc
	cp zerc.exe /c/msys64/mingw64/bin/zerc.exe 2>/dev/null || cp zerc /c/msys64/mingw64/bin/zerc 2>/dev/null
	@echo "Installed zerc to C:\\msys64\\mingw64\\bin\\"

# ---- Docker VSIX: build VS Code extension with bundled compiler + GCC ----
docker-vsix:
	docker build -t zer-lang-vsix -f Dockerfile.vsix .
	@mkdir -p release
	docker rm -f zer-vsix-out 2>/dev/null; true
	docker run --name zer-vsix-out zer-lang-vsix true
	docker cp zer-vsix-out:/out/zer-lang.vsix release/zer-lang.vsix
	docker rm zer-vsix-out
	@echo "VS Code extension: release/zer-lang.vsix"
	@echo "Install: code --install-extension release/zer-lang.vsix"

# ---- Docker VSIX (WASI): fully-WASM run pipeline (wasi-sdk clang, no native exe) ----
docker-vsix-wasi:
	docker build -t zer-lang-vsix-wasi -f Dockerfile.vsix-WASI .
	@mkdir -p release
	docker rm -f zer-vsix-wasi-out 2>/dev/null; true
	docker run --name zer-vsix-wasi-out zer-lang-vsix-wasi true
	docker cp zer-vsix-wasi-out:/out/zer-lang-wasi.vsix release/zer-lang-wasi.vsix
	docker rm zer-vsix-wasi-out
	@echo "VS Code extension (WASI): release/zer-lang-wasi.vsix"
	@echo "Install: code --install-extension release/zer-lang-wasi.vsix"

# ---- Formal-verification proofs (Coq + Iris) ----
# Requires Docker image `zer-proofs` (build once: `make check-proofs-image`).
# The proofs are the "tests" — compilation IS the correctness check.
# A broken proof means a compiler invariant was violated.

# ---- Full correctness-oracle pipeline ----
# Runs ALL verification layers: tests, Level 1 (Iris/Coq), Level 3 (VST on
# extracted predicates), and safety-coverage audit. Use this in CI.
#
# Individual targets:
#   check                    -> tests only (~5 min)
#   check-proofs             -> Iris/Coq proofs, ~330 theorems, 0 admits (~10 min)
#   check-vst                -> VST on extracted predicates (~3 min)
#   check-safety-coverage    -> safety_list.md coverage audit (<1 min)
check-all: check check-proofs check-vst check-safety-coverage
	@echo "=== ALL VERIFICATION LAYERS GREEN ==="

check-proofs-image:
	docker build -t zer-proofs -f proofs/operational/Dockerfile proofs/operational

check-proofs:
	@cd proofs/operational && rm -f CoqMakefile CoqMakefile.conf
	cd proofs/operational && MSYS_NO_PATHCONV=1 docker run --rm \
	    -v "$$(pwd -W 2>/dev/null || pwd):/work" -w /work zer-proofs \
	    bash -c 'eval $$(opam env) && make'
	@echo "=== All proofs compile green ==="
	@echo "Verify zero admits across Iris subsets:"
	@# Exclude pre-Iris files (adequacy.v, handle_safety.v, syntax.v,
	@# semantics.v, typing.v in lambda_zer_handle) — preserved as insurance.
	@# Iris files always start with iris_*. Per-subset foundation files
	@# (syntax.v, semantics.v) are included when in non-handle subsets.
	@FILES=""; \
	 for f in proofs/operational/lambda_zer_handle/iris_*.v \
	          proofs/operational/lambda_zer_handle/handle_flow_lattice.v \
	          proofs/operational/lambda_zer_move/*.v \
	          proofs/operational/lambda_zer_opaque/*.v \
	          proofs/operational/lambda_zer_escape/*.v \
	          proofs/operational/lambda_zer_mmio/*.v \
	          proofs/operational/lambda_zer_typing/*.v \
	          proofs/operational/lambda_zer_bounds/*.v \
	          proofs/operational/lambda_zer_qualifier/*.v \
	          proofs/operational/lambda_zer_capture/*.v \
	          proofs/operational/lambda_zer_volatile/*.v \
	          proofs/operational/lambda_zer_disjoint/*.v \
	          proofs/operational/lambda_zer_concurrency/*.v; do \
	    FILES="$$FILES $$f"; \
	 done; \
	 if grep -l 'Admitted\|admit\.' $$FILES 2>/dev/null | grep -q .; then \
	    echo "FAIL: admits found in:"; \
	    grep -l 'Admitted\|admit\.' $$FILES; \
	    exit 1; \
	 else \
	    file_count=$$(echo $$FILES | wc -w); \
	    echo "OK: zero admits across $$file_count Iris/subset .v files"; \
	 fi

# ---- Level 3 VST: verify C source against Coq specs ----
# proofs/vst/ with coq-vst + CompCert clightgen.

check-vst-image:
	docker build -t zer-vst -f proofs/vst/Dockerfile proofs/vst

check-vst:
	# Mount the WHOLE repo so VST sees both src/safety/ (the real
	# predicates linked into zerc) and proofs/vst/ (the VST specs).
	# Extracted predicates are clightgen'd from the SAME .c file that
	# `make zerc` compiles — single source of truth. If someone edits
	# src/safety/*.c in a way that breaks the Coq spec, this target
	# fails and blocks the PR. That's the correctness-oracle loop.
	MSYS_NO_PATHCONV=1 docker run --rm \
	    -v "$$(pwd -W 2>/dev/null || pwd):/repo" -w /repo zer-vst \
	    bash -c 'eval $$(opam env) && \
	        clightgen -normalize src/safety/handle_state.c src/safety/range_checks.c src/safety/type_kind.c src/safety/coerce_rules.c src/safety/context_bans.c src/safety/escape_rules.c src/safety/provenance_rules.c src/safety/mmio_rules.c src/safety/optional_rules.c src/safety/move_rules.c src/safety/atomic_rules.c src/safety/container_rules.c src/safety/misc_rules.c src/safety/isr_rules.c src/safety/arith_rules.c src/safety/variant_rules.c src/safety/stack_rules.c src/safety/comptime_rules.c src/safety/cast_rules.c src/safety/concurrency_rules.c src/safety/asm_categories.c src/safety/asm_register_lookup.c src/safety/asm_register_tables_x86_64.c src/safety/asm_register_tables_x86_64_avx512f.c src/safety/asm_register_tables_aarch64.c src/safety/asm_register_tables_riscv64.c src/safety/asm_instruction_table_x86_64.c src/safety/asm_instruction_table_aarch64.c src/safety/asm_instruction_table_riscv64.c && \
	        cd proofs/vst && \
	        clightgen -normalize simple_check.c zer_checks.c zer_checks2.c && \
	        coqc -Q . zer_vst simple_check.v && \
	        coqc -Q . zer_vst verif_simple_check.v && \
	        coqc -Q . zer_vst zer_checks.v && \
	        coqc -Q . zer_vst verif_zer_checks.v && \
	        coqc -Q . zer_vst zer_checks2.v && \
	        coqc -Q . zer_vst verif_zer_checks2.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/handle_state.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_handle_state.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/range_checks.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_range_checks.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/type_kind.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_type_kind.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/coerce_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_coerce_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/context_bans.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_context_bans.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/escape_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_escape_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/provenance_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_provenance_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/mmio_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_mmio_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/optional_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_optional_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/move_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_move_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/atomic_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_atomic_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/container_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_container_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/misc_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_misc_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/isr_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_isr_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/arith_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_arith_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/variant_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_variant_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/stack_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_stack_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/comptime_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_comptime_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/cast_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_cast_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety ../../src/safety/concurrency_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety verif_concurrency_rules.v && \
	        coqc -Q ../operational/lambda_zer_concurrency zer_conc ../operational/lambda_zer_concurrency/concurrency_decisions.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety -Q ../operational/lambda_zer_concurrency zer_conc verif_window_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety -Q ../operational/lambda_zer_concurrency zer_conc verif_lock_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety -Q ../operational/lambda_zer_concurrency zer_conc verif_handoff_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety -Q ../operational/lambda_zer_concurrency zer_conc verif_alias_rules.v && \
	        coqc -Q . zer_vst -Q ../../src/safety zer_safety -Q ../operational/lambda_zer_concurrency zer_conc verif_race_rules.v'
	@echo "=== VST proofs compile green ==="
	@if grep -l 'Admitted\|admit\.' proofs/vst/verif_*.v 2>/dev/null | grep -q .; then \
	    echo "FAIL: admits found in VST proofs"; exit 1; \
	else \
	    count=$$(ls proofs/vst/verif_*.v 2>/dev/null | wc -l); \
	    echo "OK: zero admits across $$count VST verification files"; \
	fi

# ---- Safety-coverage audit: verify every compiler check has a curation entry ----
# Regenerates docs/safety_coverage_raw.md and warns if any unique predicate
# is missing from docs/safety_list.md (the curated coverage matrix).

check-safety-coverage:
	bash tools/safety_coverage.sh > docs/safety_coverage_raw.md.new
	@if ! diff -q docs/safety_coverage_raw.md docs/safety_coverage_raw.md.new > /dev/null; then \
	    echo "WARNING: safety_coverage_raw.md out of date. Review diff:"; \
	    diff docs/safety_coverage_raw.md docs/safety_coverage_raw.md.new || true; \
	    mv docs/safety_coverage_raw.md.new docs/safety_coverage_raw.md; \
	else \
	    rm docs/safety_coverage_raw.md.new; \
	    echo "OK: safety_coverage_raw.md up to date"; \
	fi

.PHONY: check check-all clean release install docker-check docker-build docker-test-convert docker-shell docker-release docker-release-win docker-release-all docker-install docker-vsix docker-vsix-wasi check-proofs-image check-proofs check-safety-coverage check-vst-image check-vst
